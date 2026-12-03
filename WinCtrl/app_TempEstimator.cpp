#include "app_TempEstimator.h"
#include <math.h>

static const float TWO_PI_F = 6.2831853f;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void TempEstimator::begin(const TmParams& p, float T0, float beta0, float gamma) {
    _p = p;
    _C = p.C; _UA = p.UA; _gamma = gamma;
    _x[0] = T0; _x[1] = p.alpha0; _x[2] = p.b0; _x[3] = beta0; _x[4] = p.d0;
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) _P[i][j] = 0;
    _P[0][0] = 0.25f; _P[1][1] = 0.1f; _P[2][2] = 0.25f; _P[3][3] = p.betaVar0; _P[4][4] = 0.004f;
    _innov = 0; _healthy = true; _bad = 0; _night = false; _day = 0xFFFFFFFF;
    _uPrev = 0; _moving = false; _inEv = false; _cN = 0;
    _nightK = 0; _sx = _sy = _sxx = _sxy = 0; _sn = 0;
}

float TempEstimator::sigmaB() const { return sqrtf(_P[2][2] > 0 ? _P[2][2] : 0); }

float TempEstimator::tout(float hour) const {
    return _x[3] + _gamma * cosf(TWO_PI_F * (hour - 15) / 24);
}

// 한 상태를 다른 상태와 떼어 놓는다 (밤의 α, 창이 닫힌 동안의 b: 정보가 없으니 고치지 않음)
static void decouple(float P[5][5], int k) {
    for (int j = 0; j < 5; j++) if (j != k) { P[k][j] = 0; P[j][k] = 0; }
}

void TempEstimator::step(float dt, float Tm, float u, float S, float hour, uint32_t day) {
    if (day != _day) { if (_day != 0xFFFFFFFF) endOfDay(); _day = day; }
    trackEvent(Tm, u, S, dt);
    trackNight(Tm, u, S, hour, dt);

    // 밤: α = 0 고정
    bool night = S <= 0;
    if (night) { _x[1] = 0; _P[1][1] = 0; decouple(_P, 1); }
    else if (_night) _P[1][1] = 0.1f;                    // 해가 뜨면 α를 다시 배운다
    _night = night;

    // --- 예측 ---
    float T = _x[0], a = _x[1], b = _x[2], d = _x[4];
    float To = tout(hour);
    float g = _UA + b * u;
    float k = dt / _C;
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
        for (int m = 0; m < 5; m++) s += F[i][m] * _P[m][j];
        FP[i][j] = s;
    }
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) {
        float s = 0;
        for (int m = 0; m < 5; m++) s += FP[i][m] * F[j][m];
        _P[i][j] = s;
    }
    bool bFrozen = u < _p.uMinB;
    _P[0][0] += _p.qT * dt;
    if (!night) _P[1][1] += _p.qAlpha * dt;
    if (!bFrozen) _P[2][2] += _p.qB * dt;
    _P[3][3] += _p.qBeta * dt;
    _P[4][4] += _p.qD * dt;
    if (night) { _P[1][1] = 0; decouple(_P, 1); }
    if (bFrozen) decouple(_P, 2);

    // --- 갱신 (측정은 T 하나) ---
    float r = Tm - _x[0];
    float sv = _P[0][0] + _p.rMeas;
    float K[5];
    for (int i = 0; i < 5; i++) K[i] = _P[i][0] / sv;
    for (int i = 0; i < 5; i++) _x[i] += K[i] * r;
    float P0[5];
    for (int j = 0; j < 5; j++) P0[j] = _P[0][j];
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) _P[i][j] -= K[i] * P0[j];
    for (int i = 0; i < 5; i++) for (int j = i + 1; j < 5; j++) {
        float m = 0.5f * (_P[i][j] + _P[j][i]);
        _P[i][j] = _P[j][i] = m;
    }

    _x[1] = clampf(_x[1], 0, _p.alphaMax);
    _x[2] = clampf(_x[2], _p.bMin, _p.bMax);
    _x[3] = clampf(_x[3], _p.betaMin, _p.betaMax);
    _x[4] = clampf(_x[4], -_p.dMax, _p.dMax);

    // --- 건강 검사 ---
    _innov = r;
    bool finite = true;
    for (int i = 0; i < 5; i++) if (!isfinite(_x[i]) || !isfinite(_P[i][i]) || _P[i][i] < 0) finite = false;
    if (fabsf(r) > _p.badInnov) { if (_bad < 255) _bad++; } else _bad = 0;
    _healthy = finite && _bad < _p.badCount;
}

// --- C 보정 이벤트: 창이 크게 움직인 뒤 5분 동안 다시 안 움직이면 1차 응답 곡선을 맞춘다 ---
void TempEstimator::trackEvent(float Tm, float u, float S, float dt) {
    bool movedNow = fabsf(u - _uPrev) > 0.002f;
    if (movedNow) {
        if (!_moving) _uBefore = _uPrev;
        _moving = true;
        _inEv = false;                                   // 모으던 중에 움직이면 버림
    } else if (_moving) {
        _moving = false;
        if (fabsf(u - _uBefore) >= _p.evMinDu && S >= _p.evMinS) {
            _inEv = true; _evK = 0; _evU = u; _evDt = dt;
        }
    }
    _uPrev = u;
    if (!_inEv || movedNow) return;
    if (S < _p.evMinS) { _inEv = false; return; }
    _evT[_evK++] = Tm;
    if (_evK < EV_N) return;
    _inEv = false;

    // T = A + B·exp(−t/τ), τ는 0.3~10분에서 고른다 (A, B는 최소제곱)
    float bestE = 1e30f, bestTau = 0, bestB = 0;
    for (int gI = 0; gI <= 40; gI++) {
        float tau = 0.3f * powf(10.0f / 0.3f, gI / 40.0f);
        float sz = 0, st = 0, szz = 0, szt = 0;
        for (uint8_t i = 0; i < EV_N; i++) {
            float z = expf(-(i * _evDt) / tau);
            sz += z; st += _evT[i]; szz += z * z; szt += z * _evT[i];
        }
        float n = EV_N, vz = szz - sz * sz / n;
        if (vz <= 1e-9f) continue;
        float B = (szt - sz * st / n) / vz, A = (st - B * sz) / n, e = 0;
        for (uint8_t i = 0; i < EV_N; i++) {
            float m = A + B * expf(-(i * _evDt) / tau) - _evT[i];
            e += m * m;
        }
        if (e < bestE) { bestE = e; bestTau = tau; bestB = B; }
    }
    if (fabsf(bestB) < _p.evMinAmp || bestTau <= 0.31f || bestTau >= 9.9f) return;
    if (_cN < 16) _cToday[_cN++] = bestTau * (_UA + _x[2] * _evU);
}

// --- UA 보정: 밤 + 창 닫힘의 냉각 속도. y = −dT/dt = UA·x − (UA·β + d), x = T − γ·cos 항 ---
void TempEstimator::trackNight(float Tm, float u, float S, float hour, float dt) {
    if (S > 0 || u > 0.001f) { _nightK = 0; return; }
    for (uint8_t i = 5; i > 0; i--) _nightT[i] = _nightT[i - 1];
    _nightT[0] = Tm;
    if (_nightK < 6) { _nightK++; return; }
    float y = -(_nightT[0] - _nightT[5]) / (5 * dt);
    float x = 0.5f * (_nightT[0] + _nightT[5]) - _gamma * cosf(TWO_PI_F * (hour - 15) / 24);
    _sx += x; _sy += y; _sxx += x * x; _sxy += x * y; _sn++;
}

void TempEstimator::endOfDay() {
    // C: 그날 값들의 가운데값, 3개 이상일 때만
    _lastEv = _cN; _lastCDay = 0;
    if (_cN >= _p.evMinCount) {
        for (uint8_t i = 1; i < _cN; i++)
            for (uint8_t j = i; j > 0 && _cToday[j] < _cToday[j - 1]; j--) {
                float t = _cToday[j]; _cToday[j] = _cToday[j - 1]; _cToday[j - 1] = t;
            }
        float med = (_cN & 1) ? _cToday[_cN / 2] : 0.5f * (_cToday[_cN / 2 - 1] + _cToday[_cN / 2]);
        _lastCDay = med;
        _C = clampf(_p.blendOld * _C + (1 - _p.blendOld) * med, _p.CMin, _p.CMax);
    }
    _cN = 0;
    // UA: 기울기. x가 충분히 넓게 퍼졌을 때만 (표준편차 1℃ 이상)
    _lastUADay = 0;
    if (_sn > 60) {
        float n = (float)_sn, vx = _sxx / n - (_sx / n) * (_sx / n);
        if (vx >= 1.0f) {
            float ua = (_sxy / n - (_sx / n) * (_sy / n)) / vx;
            _lastUADay = ua;
            _UA = clampf(_p.blendOld * _UA + (1 - _p.blendOld) * ua, _p.UAMin, _p.UAMax);
        }
    }
    _sx = _sy = _sxx = _sxy = 0; _sn = 0;
}
