#pragma once
#include <stdint.h>

// ============================================================
//  3층: 하우스 모형 온도제어의 추정기 (2026-12-03, 새 온도제어 사양 4절)
//  2026-12-04부터 펌웨어의 온도제어가 쓴다 (app_TempRegulator). 시뮬레이터: test/sim/house_model.cpp
//  온도제어 모형 쪽만 float를 쓴다 (2026-12-03 사용자 결정, 칼만필터 때문).
//
//  모형 (C = 1로 정규화, 단위 ℃/분):
//    dT/dt = ( α·S(t) − (UA + b·u)·(T − Tout) + d ) / C
//    Tout  = β + γ·cos(2π(h − 15)/24)
//  확장 칼만필터 상태 [T, α, b, β, d]. 10초마다 한 번.
//  C와 UA는 고정 값이다 (2026-12-03 사용자 결정). 온도 하나로는 C를 b, α와 구분할 수 없고,
//  하루 보정은 틀린 값을 넣을 위험만 컸다 (시뮬레이터: C 2.5면 밴드 안 80% → 70%).
// ============================================================

struct TmParams {
    // 위치 (설정 값이 될 것. 기본: 한국 중부)
    float latDeg = 36.5f, lonDeg = 127.5f, tzH = 9.0f;
    // 고정 값 (C = 1 정규화). UA, b, α는 2026-12-04 시험 하우스 기록(맑음, 바람 거의 없음)에 맞춘 값
    // (사양 처음 값: UA 0.05, b 0.9 / 0.2~4, α 0.5. 기록에 맞추면 UA 0.017~0.019, b 0.018~0.021, α 0.8~0.9)
    float C = 1.0f, UA = 0.018f;    // 창을 닫았을 때 τ ≈ 55분
    // 처음 값
    float b0 = 0.02f, alpha0 = 0.9f, d0 = 0.0f;
    // 상·하한 (b: 바람 없는 값의 1/4 ~ 10배)
    float bMin = 0.005f, bMax = 0.2f, alphaMax = 1.5f, dMax = 0.3f, betaMin = -25.0f, betaMax = 40.0f;
    // 프로세스 노이즈 (분당 분산). qB와 b 처음 분산은 b 크기(사양의 약 1/45)에 맞춰 줄였다.
    // qB는 2026-12-15에 10배로: 창 효과를 해(α) 변화로 잘못 보아 b̂가 실제(0.05~0.15)보다 작게 머물렀다
    float qT = 0.002f, qAlpha = 0.02f, qB = 0.00015f, qBeta = 0.001f, qD = 0.00005f;
    float bVar0 = 0.00012f;         // b 처음 불확실성 (σ ≈ 0.011)
    float betaVar0 = 9.0f;          // β 처음 불확실성 (℃²)
    float rMeas = 0.0025f;          // 10초 평균 온도의 측정 분산 (0.05℃²)
    float uMinB = 0.02f;            // 이 개도 아래면 b를 고치지 않는다
    // 건강 검사: 예측 오차가 이만큼 넘는 것이 이 횟수 이어지면 이상
    float badInnov = 1.0f;
    uint8_t badCount = 18;          // 10초 × 18 = 3분
};

// 한국 중부 월별 평년값 (서울 근처, 대략): β = 월평균 기온, γ = 일교차의 절반. month 1~12
namespace TempClimate {
    void normal(uint8_t month, float& beta, float& gamma);
}

class TempEstimator {
public:
    void begin(const TmParams& p, float T0, float beta0, float gamma);
    // 10초마다. dtMin: 분, Tm: 10초 평균 온도, u: 그동안 평균 개도(0~1), S: 일사 패턴, hour: 시각(시, 소수)
    void step(float dtMin, float Tm, float u, float S, float hour);
    void setGamma(float g) { _gamma = g; }
    float gamma() const { return _gamma; }

    float T() const     { return _x[0]; }
    float alpha() const { return _x[1]; }
    float b() const     { return _x[2]; }
    float beta() const  { return _x[3]; }
    float d() const     { return _x[4]; }
    float sigmaB() const;
    float tout(float hour) const;
    float UA() const    { return _p.UA; }
    float innov() const { return _innov; }
    bool  healthy() const { return _healthy; }

private:
    TmParams _p;
    float _x[5] = {};
    float _cov[5][5] = {};
    float _gamma = 5;
    float _innov = 0;
    bool  _healthy = true;
    uint8_t _bad = 0;
    bool  _night = false;

};
