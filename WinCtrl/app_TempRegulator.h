#pragma once
#include <stdint.h>
#include "Types.h"
#include "app_TempEstimator.h"

// ============================================================
//  3층: 하우스 모형 온도제어의 제어기 (2026-12-03, 새 온도제어 사양 3, 5절)
//  2026-12-04부터 펌웨어의 온도제어다 (Dispatcher, 제어 태스크). 옛 app_TempControl은 지웠다 (사용자 결정).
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
//  - 10초마다(추정기가 도는 때) 기록 한 건(TempRec)을 만든다. 그 입력만으로 PC에서 같은 판단을
//    다시 돌릴 수 있다 (step10, test/sim/replay_raw.cpp). 플래시에는 30초로 모아 3일치를 둔다 (2026-12-12 사용자 결정, 전에는 10초 3일)
// ============================================================

// 10초 단계 한 건, 30초 기록도 같은 모양 (64바이트, 플래시). 앞쪽은 판단의 입력 그대로, 뒤쪽은 판단 결과.
// Tm, uAvg는 추정기에 들어간 값 그대로 남기려고 float로 둔다 (온도제어 모형 쪽 float 예외)
#pragma pack(push, 1)
struct TempRec {
    uint32_t time;           // RTC 초 (2000-01-01부터). 시계가 없으면 켠 뒤 초 | 0x80000000
    uint32_t ms;             // millis()
    float    Tm;             // 10초 평균 온도 (가운데값 거른 뒤, ℃) = 추정기 입력
    float    uAvg;           // 10초 평균 두 창 개도 (0~1) = 추정기 입력
    uint16_t dtMs;           // 지난 10초 단계부터 지난 ms (추정기의 dt, 65535에서 멈춤)
    int16_t  setT;           // 설정 (0.1℃)
    int32_t  pos[2];         // 창 위치 (cs)
    int32_t  home[2];        // home (cs)
    int32_t  limit[2];       // 상한 (cs)
    uint8_t  win[2];         // 비트 0 제어 대상, 1~2 PosState, 3 이번에 MOVE, 4 이번에 CLOSE
    int16_t  alpha;          // α̂ × 1000 (이번 추정 뒤)
    uint16_t b;              // b̂ × 10000
    uint16_t sigmaB;         // σb × 10000
    int16_t  beta;           // β̂ × 100 (℃)
    int16_t  d;              // d̂ × 10000 (℃/분)
    int16_t  innov;          // 이번 추정의 예측 오차 (측정 − 예측) × 1000 (℃). 모형이 맞으면 0 근처
    int16_t  q;              // 마지막 판단의 Q* × 1000 (℃/분)
    uint16_t uCmd;           // 마지막 판단의 개도 × 1000
    uint8_t  flags;          // 1 돌아감, 2 단순 규칙, 4 한 창, 8 밤, 16 긴급 닫기, 32 RTC, 64 이번에 판단, 128 멈춤
    uint8_t  mode;           // 비트 0 수동, 1 메뉴, 2 변온관리, 3 환기 중 (Dispatcher가 채움), 4~7 기록 모양 번호
};
#pragma pack(pop)
// 기록 모양 번호. 2: 일출·일몰 보정이 해에 들어감, mode 비트 2 변온관리, 3 환기 중 (2026-12-06).
// 보정 분은 기록에 없으므로 다시 돌릴 때 따로 넣는다 (replay_raw rise= set=)
// 3: 30초 기록 (2026-12-12 사용자 결정, TempRecPack이 10초 단계 3개를 모음). 10초 단계 자체는 2로 남긴다
const uint8_t TEMP_STEP_VERSION = 2;
const uint8_t TEMP_REC_VERSION = 3;
const uint32_t TEMP_REC_UPTIME = 0x80000000u;

// 10초 단계를 모아 플래시에 남길 30초 기록으로 만든다 (2026-12-12). 추정기와 판단은 그대로 10초, 1분으로 돈다.
// 온도, 개도, 예측 오차는 평균, dtMs는 합(65535에서 멈춤), 판단·긴급 닫기와 MOVE·CLOSE는 그 30초에 있었으면 1,
// 나머지는 마지막 값
class TempRecPack {
public:
    bool add(const TempRec& r, TempRec& out);   // 30초가 차면 out을 채우고 true
    bool flush(TempRec& out);                   // 덜 찬 것도 꺼낸다 (다시 켜기 전)
private:
    TempRec  _last = {};
    float    _T = 0, _u = 0;
    int32_t  _innov = 0;
    uint32_t _dt = 0;
    uint8_t  _n = 0, _flags = 0, _win[2] = { 0, 0 };
};

struct TrParams {
    float setMargin = 0.0f;          // 실제 목표 = 설정 + 이만큼 (사양 1.0, 2026-12-04 사용자 결정으로 0: 설정 그대로)
    float Kp = 0.2f;                 // /분
    float Ki = 0.02f;                // /분²
    float asym = 2.5f;               // 추울 때 Kp, Ki 배수
    float iMax = 1.0f;               // 적분값 상·하한 (℃/분)
    float kSigma = 1.5f;
    float dTMin = 1.0f;
    float openRate = 0.10f;          // 열기 한 번에 최대 (개도/분)
    float closeRate = 0.50f;         // 닫기 한 번에 최대
    float duMin = 0.015f;            // 이보다 작은 변화는 움직이지 않는다
    float band = 0.3f;               // 불감대: 목표와의 차이가 이 안이면 창을 그대로 두고 적분도 멈춘다 (2026-12-06 사용자 결정 0.3도, 고정. 모형에서 0.5는 열린 채 추운 시간이 2배)
    uint32_t ctlMs = 60000;          // 제어 명령 주기
    uint32_t estMs = 10000;          // 측정 평균 + 추정기 주기
    float emgDrop = 0.5f;            // 긴급 닫기: 30초 동안 이만큼 떨어지면
    uint8_t emgSteps = 3;            // 30초 = 10초 × 3
    uint32_t sunsetLeadS = 7200;     // 해 지기 2시간 전부터 최대 개도를 낮춘다
    // 일출·일몰 보정 (변온관리 설정, 2026-12-06). 이 하우스에 해가 드는 때는 계산한 일출 + riseShiftMin,
    // 해가 가려지는 때(밤 시작)는 계산한 일몰 − setShiftMin. 그 밖은 해(S)를 0으로 본다. 0이면 보정 없음
    uint16_t riseShiftMin = 0;
    uint16_t setShiftMin = 0;
    float closeBelow = 0.5f;         // 개도 0에서도 설정 − 이만큼 아래면 완전히 닫는다(CLOSE)
    float bOneOn = 0.1f, bOneOff = 0.07f;  // b̂가 이 위면 한 창, 이 아래로 오면 두 창 (바람 없는 b 0.02의 5배. 2026-12-04 기록에서 b̂가 0.07까지 흔들림)
    uint8_t oneWin = 0;              // 한 창일 때 먼저 여는 창
    float fbStep = 0.1f;             // 단순 규칙: 한 번에 여는 양 (닫기는 2배)
    float fbHigh = 2.0f;
    uint32_t fbHoldMs = 1800000;     // 추정기가 이상하면 이 시간 단순 규칙으로
    // 크게 여는 문제 (2026-12-15 사용자 결정). 창을 연 효과는 1~2.5분 뒤에야 보여, 그동안 계속 열면 지나치게 연다
    uint32_t openHoldMs = 180000;    // 창을 더 연 뒤 이 시간은 더 열지 않는다 (닫기, 긴급 닫기는 그대로)
    float leadMin = 2.0f;            // 판단 온도 = 온도 + 최근 기울기 × 이 분 (앞으로 될 온도로 판단)
    uint8_t slopeSteps = 12;         // 기울기 구간: 10초 × 12 = 2분 (HIST_N보다 작게)
    float slopeMax = 0.5f;           // 기울기 상·하한 (℃/분)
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
        bool  oneWin, fallback, emergency, night, hold;
    };

    void begin(const TmParams& ep, const TrParams& rp, float beta0, float gamma);
    void setSetpoint(int16_t setT10) { _set = setT10 / 10.0f; _setT10 = setT10; }
    void setGamma(float g) { _est.setGamma(g); }
    void setSunShift(uint16_t riseMin, uint16_t setMin) { _r.riseShiftMin = riseMin; _r.setShiftMin = setMin; }
    // 다음 10초 단계에서 1분을 기다리지 않고 판단한다 (설정 온도를 바꿀 때)
    void decideNow() { _decideNow = true; }
    // 매 주기 (펌웨어 10ms, 시뮬레이터 1초). clockS = RTC 초 (0 = 시계 없음)
    uint8_t tick(uint32_t now, uint32_t clockS, bool valid, int16_t temp, bool paused,
                 const WinView v[2], Job jobs[2]);
    // 10초 단계 하나 (tick이 부른다). 기록을 다시 돌릴 때는 TempRec의 값으로 바로 부른다
    // dtMs: 지난 단계부터 지난 시간 (센서가 끊겼다 돌아오면 끊긴 동안은 빼고 잰다)
    uint8_t step10(uint32_t now, uint32_t dtMs, uint32_t clockS, float Tm, float uAvg, bool paused,
                   const WinView v[2], Job jobs[2]);
    // 그달의 평년값 (시계를 처음 알거나 달이 바뀔 때). 아직 돌기 전이면 β 처음 값도 바꾼다
    void  setClimate(float beta, float gamma);
    // 이번 10초 단계의 기록. 새 것이 있으면 true (한 번만)
    bool  takeRec(TempRec& r) { if (!_recNew) return false; r = _rec; _recNew = false; return true; }
    // 화면용
    uint16_t nextDecisionS(uint32_t now) const;
    const TempRec& lastRec() const { return _rec; }

    const TempEstimator& est() const { return _est; }
    const Log& last() const { return _log; }
    bool  newLog() { bool n = _logged; _logged = false; return n; }
    float uNow() const { return _uNow; }
    float Q() const { return _log.Q; }
    float deficitToday() const { return _deficit; }     // 그날 열 부족량 누적 (℃/분 × 분)

private:
    float openingOf(const WinView& w) const;
    void  dayRefresh(uint32_t clockS);
    float sunNow(uint32_t clockS);          // 보정한 해 (S). clockS != 0
    uint32_t setC() const;                  // 보정한 일몰 (그날 0시부터 초). 해가 지지 않으면 86400
    uint8_t decide(uint32_t now, uint32_t clockS, const WinView v[2], Job jobs[2], bool closeOnly);
    uint8_t makeJobs(float uT, bool closeHard, const WinView v[2], Job jobs[2]);
    void    fillRec(uint32_t now, uint32_t clockS, float Tm, float uAvg, bool paused, bool decided,
                    const WinView v[2], const Job* jobs, uint8_t n);

    TrParams _r;
    TmParams _ep;
    TempEstimator _est;
    bool  _started = false;
    float _set = 25;
    int16_t _setT10 = 250;
    bool  _decideNow = false;
    TempRec _rec = {};
    bool  _recNew = false;
    // 측정
    int16_t _raw[3] = {};
    uint8_t _rawN = 0;
    float _sumT = 0, _sumU = 0;
    uint32_t _n = 0;
    uint32_t _lastEstMs = 0, _lastCtlMs = 0;
    static const uint8_t HIST_N = 13;
    float _hist[HIST_N] = {};        // 10초 평균 온도 (긴급 닫기, 기울기)
    uint8_t _histN = 0;
    uint32_t _lastOpenMs = 0;        // 마지막으로 더 열라고 한 때
    bool  _opened = false;
    float _Tm = 0;
    // 제어
    float _integ = 0;
    float _uNow = 0;
    bool  _one = false;
    uint32_t _sunsetS = 0, _sunriseS = 0, _sunsetDay = 0xFFFFFFFF;
    float _sRef = 0;
    bool  _fallback = false;
    uint32_t _fbUntil = 0;
    float _deficit = 0;
    Log   _log = {};
    bool  _logged = false;
};
