#pragma once
#include <stdint.h>

// ============================================================
//  3층: 하우스 모형 온도제어의 추정기 (2026-12-03, 새 온도제어 사양 4절)
//  1차: 시뮬레이터(test/sim/house_model.cpp)로 검증하는 단계. 아직 펌웨어에서 부르지 않는다.
//  온도제어 모형 쪽만 float를 쓴다 (2026-12-03 사용자 결정, 칼만필터 때문).
//
//  모형 (C = 1로 정규화, 단위 ℃/분):
//    dT/dt = ( α·S(t) − (UA + b·u)·(T − Tout) + d ) / C
//    Tout  = β + γ·cos(2π(h − 15)/24)
//  확장 칼만필터 상태 [T, α, b, β, d]. 10초마다 한 번.
//  하루 한 번(날이 바뀔 때) C와 UA를 보정한다.
// ============================================================

struct TmParams {
    // 위치 (설정 값이 될 것. 기본: 한국 중부)
    float latDeg = 36.5f, lonDeg = 127.5f, tzH = 9.0f;
    // 모형 처음 값
    float C = 1.0f, UA = 0.05f, b0 = 0.9f, alpha0 = 0.5f, d0 = 0.0f;
    // 상·하한
    float bMin = 0.2f, bMax = 4.0f, alphaMax = 1.5f, dMax = 0.3f, betaMin = -25.0f, betaMax = 40.0f;
    float CMin = 0.4f, CMax = 2.5f, UAMin = 0.02f, UAMax = 0.15f;
    // 프로세스 노이즈 (분당 분산)
    float qT = 0.002f, qAlpha = 0.02f, qB = 0.03f, qBeta = 0.001f, qD = 0.00005f;
    float betaVar0 = 9.0f;          // β 처음 불확실성 (℃²)
    float rMeas = 0.0025f;          // 10초 평균 온도의 측정 분산 (0.05℃²)
    float uMinB = 0.02f;            // 이 개도 아래면 b를 고치지 않는다
    // 하루 보정
    float evMinDu = 0.1f;           // 창이 이만큼 움직이고
    uint16_t evHoldS = 300;         // 그 뒤 이 시간 다시 안 움직인 경우만
    float evMinS = 0.25f;           // 해가 낮을 때(일출·일몰 근처)는 빼기
    float evMinAmp = 0.15f;         // 응답 크기가 이보다 작으면 버림
    uint8_t evMinCount = 3;
    float blendOld = 0.7f;
    // 건강 검사: 예측 오차가 이만큼 넘는 것이 이 횟수 이어지면 이상
    float badInnov = 1.0f;
    uint8_t badCount = 18;          // 10초 × 18 = 3분
};

class TempEstimator {
public:
    void begin(const TmParams& p, float T0, float beta0, float gamma);
    // 10초마다. dtMin: 분, Tm: 10초 평균 온도, u: 그동안 평균 개도(0~1), S: 일사 패턴, hour: 시각(시, 소수),
    // day: 날짜 번호 (바뀌면 하루 보정)
    void step(float dtMin, float Tm, float u, float S, float hour, uint32_t day);
    void setGamma(float g) { _gamma = g; }
    float gamma() const { return _gamma; }

    float T() const     { return _x[0]; }
    float alpha() const { return _x[1]; }
    float b() const     { return _x[2]; }
    float beta() const  { return _x[3]; }
    float d() const     { return _x[4]; }
    float sigmaB() const;
    float tout(float hour) const;
    float C() const     { return _C; }
    float UA() const    { return _UA; }
    float innov() const { return _innov; }
    bool  healthy() const { return _healthy; }
    // 하루 보정 결과 (마지막 날)
    uint8_t lastEvents() const { return _lastEv; }
    float   lastCDay() const   { return _lastCDay; }   // 0 = 보정 안 함
    float   lastUADay() const  { return _lastUADay; }

private:
    void endOfDay();
    void trackEvent(float Tm, float u, float S, float dtMin);
    void trackNight(float Tm, float u, float S, float hour, float dtMin);

    TmParams _p;
    float _x[5] = {};
    float _P[5][5] = {};
    float _C = 1, _UA = 0.05f, _gamma = 5;
    float _innov = 0;
    bool  _healthy = true;
    uint8_t _bad = 0;
    bool  _night = false;
    uint32_t _day = 0xFFFFFFFF;

    // C 보정 이벤트
    float _uPrev = 0, _uBefore = 0;
    bool  _moving = false;
    bool  _inEv = false;
    float _evU = 0;
    static const uint8_t EV_N = 30;      // 5분 / 10초
    float _evT[EV_N] = {};
    uint8_t _evK = 0;
    float _evDt = 1.0f / 6;
    float _cToday[16] = {};
    uint8_t _cN = 0;
    uint8_t _lastEv = 0;
    float _lastCDay = 0, _lastUADay = 0;

    // UA 보정 (밤 + 창 닫힘): y = −dT/dt, x = T − γ·cos 항. 1분 차분
    float _nightT[6] = {};
    uint8_t _nightK = 0;
    float _sx = 0, _sy = 0, _sxx = 0, _sxy = 0;
    uint32_t _sn = 0;
};
