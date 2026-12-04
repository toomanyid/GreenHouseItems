#pragma once
#include <stdint.h>
#include "Types.h"
#include "app_TempEstimator.h"

// ============================================================
//  3층: 하우스 모형 온도제어의 제어기 (2026-12-03, 새 온도제어 사양 3, 5절)
//  1차: 시뮬레이터(test/sim/house_model.cpp)로 검증하는 단계. 아직 펌웨어에서 부르지 않는다.
//  온도제어 모형 쪽만 float를 쓴다 (2026-12-03 사용자 결정).
//
//  - 측정: 짧은 가운데값(3개) → 10초 평균 → 추정기
//  - 1분마다: 필요 냉각량 Q* = Q_ff + Kp·e + Ki·∫e  (추우면 Kp, Ki × asym)
//            개도 u = Q* / ((b̂ + kσ·σb) · max(T − T̂out, ΔTmin))  → 바람을 크게 보아 덜 연다
//  - 열기는 천천히, 닫기는 빠르게. 해 지기 전에는 최대 개도를 미리 낮추고, 밤에는 닫고 멈춘다
//  - 10초마다 긴급 닫기: 30초에 0.5℃ 넘게 떨어지면 1분을 기다리지 않고 닫는 쪽만 한다
//  - 창 두 대: u = 두 창 평균 개도. b̂가 크면(센 바람) 한 창부터 연다 (2026-12-03 사용자 결정)
//  - 저온 경보는 두지 않는다 (2026-12-03 사용자 결정: 아침에 데워지는 동안 매일 뜸). 열 부족량 누적만 남긴다
//  - 추정기가 이상하거나 시계가 없으면 단순 규칙(설정+2℃에서 열고 설정에서 닫기)
// ============================================================

struct TrParams {
    float setMargin = 1.0f;          // 실제 목표 = 설정 + 이만큼 (낮은 것이 더 나빠서, 구름에 대비)
    float Kp = 0.2f;                 // /분
    float Ki = 0.02f;                // /분²
    float asym = 2.5f;               // 추울 때 Kp, Ki 배수
    float iMax = 1.0f;               // 적분값 상·하한 (℃/분)
    float kSigma = 1.5f;
    float dTMin = 1.0f;
    float openRate = 0.10f;          // 열기 한 번에 최대 (개도/분)
    float closeRate = 0.50f;         // 닫기 한 번에 최대
    float duMin = 0.015f;            // 이보다 작은 변화는 움직이지 않는다
    uint32_t ctlMs = 60000;          // 제어 명령 주기
    uint32_t estMs = 10000;          // 측정 평균 + 추정기 주기
    float emgDrop = 0.5f;            // 긴급 닫기: 30초 동안 이만큼 떨어지면
    uint8_t emgSteps = 3;            // 30초 = 10초 × 3
    uint32_t sunsetLeadS = 7200;     // 해 지기 2시간 전부터 최대 개도를 낮춘다
    float closeBelow = 0.5f;         // 개도 0에서도 설정 − 이만큼 아래면 완전히 닫는다(CLOSE)
    float bOneOn = 0.1f, bOneOff = 0.07f;  // b̂가 이 위면 한 창, 이 아래로 오면 두 창 (바람 없는 b 0.02의 5배. 2026-12-04 기록에서 b̂가 0.07까지 흔들림)
    uint8_t oneWin = 0;              // 한 창일 때 먼저 여는 창
    float fbStep = 0.1f;             // 단순 규칙: 한 번에 여는 양 (닫기는 2배)
    float fbHigh = 2.0f;
    uint32_t fbHoldMs = 1800000;     // 추정기가 이상하면 이 시간 단순 규칙으로
};

class TempRegulator {
public:
    struct WinView {
        bool     eligible;
        PosState posState;
        cs_t     pos;
        cs_t     home;
        cs_t     limit;
    };
    // 판단마다의 기록 (로그와 화면용)
    struct Log {
        uint32_t ms;
        float T, Tset, alpha, b, sigmaB, beta, d, tout, S, uMax, Q, uCmd, uNow;
        bool  oneWin, fallback, emergency, night;
    };

    // 정수로 바꾼 지금 값 (30초 원본 기록용). float를 이 파일 밖으로 내보내지 않는다
    struct Snap {
        int16_t  alpha;      // × 1000
        uint16_t b, sigmaB;  // × 10000 (2026-12-04, b가 0.02 근처라)
        int16_t  beta;       // × 100
        int16_t  d;          // × 10000
        int16_t  q;          // × 1000
        uint16_t uCmd;       // 0.1%
        uint8_t  flags;      // 비트 0 돌아감, 1 단순 규칙, 2 한 창, 3 밤, 4 긴급 닫기
    };

    void begin(const TmParams& ep, const TrParams& rp, float beta0, float gamma);
    void setSetpoint(int16_t setT10) { _set = setT10 / 10.0f; }
    void setGamma(float g) { _est.setGamma(g); }
    // 매 주기 (펌웨어 10ms, 시뮬레이터 1초). clockS = RTC 초 (0 = 시계 없음)
    uint8_t tick(uint32_t now, uint32_t clockS, bool valid, int16_t temp, bool paused,
                 const WinView v[2], Job jobs[2]);

    const TempEstimator& est() const { return _est; }
    const Log& last() const { return _log; }
    bool  newLog() { bool n = _logged; _logged = false; return n; }
    float uNow() const { return _uNow; }
    Snap  snap() const;
    float Q() const { return _log.Q; }
    float deficitToday() const { return _deficit; }     // 그날 열 부족량 누적 (℃/분 × 분)

private:
    float openingOf(const WinView& w) const;
    uint8_t decide(uint32_t now, uint32_t clockS, const WinView v[2], Job jobs[2], bool closeOnly);
    uint8_t makeJobs(float uT, bool closeHard, const WinView v[2], Job jobs[2]);

    TrParams _r;
    TmParams _ep;
    TempEstimator _est;
    bool  _started = false;
    float _set = 25;
    // 측정
    int16_t _raw[3] = {};
    uint8_t _rawN = 0;
    float _sumT = 0, _sumU = 0;
    uint32_t _n = 0;
    uint32_t _lastEstMs = 0, _lastCtlMs = 0;
    float _hist[8] = {};             // 10초 평균 온도 (긴급 닫기)
    uint8_t _histN = 0;
    float _Tm = 0;
    // 제어
    float _integ = 0;
    float _uNow = 0;
    bool  _one = false;
    uint32_t _sunsetS = 0, _sunsetDay = 0xFFFFFFFF;
    float _sRef = 0;
    bool  _fallback = false;
    uint32_t _fbUntil = 0;
    float _deficit = 0;
    Log   _log = {};
    bool  _logged = false;
};
