#include "app_TempEstimator.h"
#include <math.h>

static const float TWO_PI_F = 6.2831853f;

namespace TempClimate {
void normal(uint8_t month, float& beta, float& gamma) {
    static const float B[12] = { -2.0f, 0.7f, 6.1f, 12.6f, 18.2f, 22.7f, 25.3f, 26.1f, 21.6f, 15.0f, 7.5f, 0.2f };
    static const float G[12] = { 4.0f, 4.3f, 4.8f, 5.3f, 5.3f, 4.5f, 3.5f, 3.8f, 4.3f, 5.0f, 4.5f, 4.0f };
    if (month < 1 || month > 12) month = 4;
    beta = B[month - 1];
    gamma = G[month - 1];
}
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void TempEstimator::begin(const TmParams& p, float T0, float beta0, float gamma) {
    _p = p;
    _gamma = gamma;
    _x[0] = T0; _x[1] = p.alpha0; _x[2] = p.b0; _x[3] = beta0; _x[4] = p.d0;
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) _cov[i][j] = 0;
    _cov[0][0] = 0.25f; _cov[1][1] = 0.1f; _cov[2][2] = p.bVar0; _cov[3][3] = p.betaVar0; _cov[4][4] = 0.004f;
    _innov = 0; _healthy = true; _bad = 0; _night = false;
}

float TempEstimator::sigmaB() const { return sqrtf(_cov[2][2] > 0 ? _cov[2][2] : 0); }

float TempEstimator::tout(float hour) const {
    return _x[3] + _gamma * cosf(TWO_PI_F * (hour - 15) / 24);
}

// 한 상태를 다른 상태와 떼어 놓는다 (밤의 α, 창이 닫힌 동안의 b: 정보가 없으니 고치지 않음)
static void decouple(float P[5][5], int k) {
    for (int j = 0; j < 5; j++) if (j != k) { P[k][j] = 0; P[j][k] = 0; }
}

void TempEstimator::step(float dt, float Tm, float u, float S, float hour) {
    // 밤: α = 0 고정
    bool night = S <= 0;
    if (night) { _x[1] = 0; _cov[1][1] = 0; decouple(_cov, 1); }
    else if (_night) _cov[1][1] = 0.1f;                    // 해가 뜨면 α를 다시 배운다
    _night = night;

    // --- 예측 ---
    float T = _x[0], a = _x[1], b = _x[2], d = _x[4];
    float To = tout(hour);
    float g = _p.UA + b * u;
    float k = dt / _p.C;
    float f = a * S - g * (T - To) + d;
    float F[5][5] = {};
    for (int i = 0; i < 5; i++) F[i][i] = 1;
    F[0][0] = 1 - k * g;
    F[0][1] = k * S;
    F[0][2] = -k * u * (T - To);
    F[0][3] = k * g;
    F[0][4] = k;
    _x[0] = T + k * f;

    float FP[5][5];
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) {
        float s = 0;
        for (int m = 0; m < 5; m++) s += F[i][m] * _cov[m][j];
        FP[i][j] = s;
    }
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) {
        float s = 0;
        for (int m = 0; m < 5; m++) s += FP[i][m] * F[j][m];
        _cov[i][j] = s;
    }
    bool bFrozen = u < _p.uMinB;
    _cov[0][0] += _p.qT * dt;
    if (!night) _cov[1][1] += _p.qAlpha * dt;
    if (!bFrozen) _cov[2][2] += _p.qB * dt;
    _cov[3][3] += _p.qBeta * dt;
    _cov[4][4] += _p.qD * dt;
    if (night) { _cov[1][1] = 0; decouple(_cov, 1); }
    if (bFrozen) decouple(_cov, 2);

    // --- 갱신 (측정은 T 하나) ---
    float r = Tm - _x[0];
    float sv = _cov[0][0] + _p.rMeas;
    float K[5];
    for (int i = 0; i < 5; i++) K[i] = _cov[i][0] / sv;
    for (int i = 0; i < 5; i++) _x[i] += K[i] * r;
    float P0[5];
    for (int j = 0; j < 5; j++) P0[j] = _cov[0][j];
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) _cov[i][j] -= K[i] * P0[j];
    for (int i = 0; i < 5; i++) for (int j = i + 1; j < 5; j++) {
        float m = 0.5f * (_cov[i][j] + _cov[j][i]);
        _cov[i][j] = _cov[j][i] = m;
    }

    _x[1] = clampf(_x[1], 0, _p.alphaMax);
    _x[2] = clampf(_x[2], _p.bMin, _p.bMax);
    _x[3] = clampf(_x[3], _p.betaMin, _p.betaMax);
    _x[4] = clampf(_x[4], -_p.dMax, _p.dMax);

    // --- 건강 검사 ---
    _innov = r;
    bool finite = true;
    for (int i = 0; i < 5; i++) if (!isfinite(_x[i]) || !isfinite(_cov[i][i]) || _cov[i][i] < 0) finite = false;
    if (fabsf(r) > _p.badInnov) { if (_bad < 255) _bad++; } else _bad = 0;
    _healthy = finite && _bad < _p.badCount;
}

