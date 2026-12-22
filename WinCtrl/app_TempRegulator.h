#pragma once
#include <stdint.h>
#include "Types.h"
#include "app_TempEstimator.h"   // TmParams (위치)만 쓴다

// ============================================================
//  3층: 온도제어 "모형 예측" (2026-12-22 사용자 결정, 버전 01.09)
//  매 판단에 하우스 모형으로 "환기량을 그대로 두면 / 바꾸면 앞으로 몇 도인가"를 계산해,
//  목표(설정 ± 불감대)에 가장 가까워지는 환기량 변화를 고른다. 이미 한 동작 중 아직 오지 않은 효과도
//  모형이 안다(지난 환기량 기록). 알 수 없는 것은 고정값: 해는 맑은 날, 바깥 온도 4도, 바람 없음.
//  하우스 값(창 세기 b, 늦음 D, 퍼짐 tau, 덩어리 k, 해 세기 g)은 9일 기록에 맞춘 고정값 (test/sim/greenhouse.cpp).
//  모형 (분 단위): dT/dt = q − (UA + b·ue)(T − Tout) − k(T − Tm),  dTm/dt = (k/MASS)(T − Tm),
//                 due/dt = (u(t − D) − ue)/tau.  q는 지금 dT/dt가 잰 v와 같게 정하고 그 뒤는 해 모양만큼 바꾼다.
//  환기량 u: 창마다 home~상한 개도 p에서 VENT EXP 모양 (0 = p 그대로), 두 창 평균.
//  float는 모형 계산에만 쓴다. 창 위치와 시간은 정수 그대로.
//
//  - 측정: 짧은 가운데값(3개) → 10초 값. T = 최근 10초 값 3개 평균, v = 최근 6분 가중 기울기(반감기 2분)
//  - 10초마다, 처음 맞는 것 하나: 밤 → 닫기. 창이 움직이는 중 → 판단 안 함.
//    ① 열림이고 T < L → home ② 모두 home 이하이고 T < L → CLOSE (01.08 그대로)
//    해 지기 2시간 전부터 최대 개도를 낮춤 (01.08 그대로)
//    창이 선 뒤 60초 안 → 기다림 (긴급: 30초에 0.5도 넘게 떨어지면 기다리지 않음)
//    ③ 모형 예측: 환기량 ±5, 10, 20, 30%를 12분 예측해 벗어난 거리²(추운 쪽 ×2) 평균이 가장 작은 것.
//       그대로보다 0.003 넘게 줄어야 움직인다
//  - 10초마다 기록 한 건(TempRec). 그 입력과 VENT EXP로 PC에서 같은 판단을 다시 돌린다 (step10, test/sim/replay_raw.cpp)
// ============================================================

// 10초 단계 한 건, 30초 기록도 같은 모양 (64바이트, 플래시). 앞쪽은 판단의 입력 그대로, 뒤쪽은 판단 결과.
// 기록 모양 4(2026-12-20), 5(2026-12-22)에서 뒤쪽 칸의 뜻이 바뀌었다 (이름은 옛 것 그대로, 아래 주석이 지금(5) 뜻)
#pragma pack(push, 1)
struct TempRec {
    uint32_t time;           // RTC 초 (2000-01-01부터). 시계가 없으면 켠 뒤 초 | 0x80000000
    uint32_t ms;             // millis()
    float    Tm;             // 10초 평균 온도 (가운데값 거른 뒤, ℃) = 판단 입력
    float    uAvg;           // 10초 평균 두 창 개도 (0~1, 보기용)
    uint16_t dtMs;           // 지난 10초 단계부터 지난 ms (65535에서 멈춤). 15초를 넘으면 센서가 끊겼던 것: 처음부터 모은다
    int16_t  setT;           // 설정 (0.1℃)
    int32_t  pos[2];         // 창 위치 (cs)
    int32_t  home[2];        // home (cs)
    int32_t  limit[2];       // 상한 (cs)
    uint8_t  win[2];         // 비트 0 제어 대상, 1~2 PosState, 3 이번에 MOVE, 4 이번에 CLOSE, 5 움직이는 중 (모양 5부터)
    int16_t  alpha;          // 속도 v × 1000 (℃/분)
    uint16_t b;              // 아래 8비트: 이번 동작 이유(TrWhy), 위 8비트: 1 선 뒤 기다림, 2 창이 움직이는 중
    uint16_t sigmaB;         // 마지막 동작에서 지난 초 (65535에서 멈춤, 아직 없으면 65535)
    int16_t  beta;           // 그대로 두면 12분 뒤 예측 × 100 (℃). 판단하지 않은 단계는 0
    int16_t  d;              // 지금 온도 T(30초 평균) × 100 (℃)
    int16_t  innov;          // 지금 환기량 × 1000 (모형 입력, VENT EXP 모양)
    int16_t  q;              // 고른 환기량으로 12분 뒤 예측 × 100 (℃). 판단하지 않은 단계는 0
    uint16_t uCmd;           // 마지막 동작의 목표 환기량 × 1000 (home·CLOSE·밤은 0)
    uint8_t  flags;          // 1 돌아감(10초 값 6분 모임), 8 밤, 16 긴급 닫기, 32 RTC, 64 이번에 움직임, 128 멈춤
    uint8_t  mode;           // 비트 0 수동, 1 메뉴, 2 변온관리, 3 환기 중 (Dispatcher가 채움), 4~7 기록 모양 번호
};
#pragma pack(pop)
// 기록 모양 번호. 2: 일출·일몰 보정, 3: 30초 기록 (2026-12-12), 4: "반응 보고 다시" (2026-12-20, 뒤쪽 칸의 뜻이 바뀜),
// 5: "모형 예측" (2026-12-22, 뒤쪽 칸의 뜻이 바뀜)
const uint8_t TEMP_STEP_VERSION = 5;
const uint8_t TEMP_REC_VERSION = 5;
const uint32_t TEMP_REC_UPTIME = 0x80000000u;

// 동작 이유 (TempRec.b 아래 8비트, 동작 로그 DECIDE의 a). 2~9는 01.08의 이유 (옛 기록을 읽을 때)
enum class TrWhy : uint8_t {
    NONE = 0,
    HOME,            // ① T < L: home까지
    CLOSE,           // 01.08: 닫기
    CLOSE_REACT,
    CLOSE_WORSE,
    CLOSE_CAP,
    OPEN,            // 01.08: 열기
    OPEN_REACT,
    OPEN_WORSE,
    OPEN_CAP,
    FULL_CLOSE,      // ② CLOSE
    NIGHT,           // 밤: 닫음
    SUNSET,          // 해 지기 전 최대 개도로 낮춤
    EMERGENCY,       // 긴급: 기다리지 않고 모형 예측으로 닫음
    PRED_OPEN,       // ③ 모형 예측: 환기량을 늘림 (2026-12-22)
    PRED_CLOSE,      // ③ 모형 예측: 환기량을 줄임
};
const char* trWhyName(uint8_t w);

// 10초 단계를 모아 플래시에 남길 30초 기록으로 만든다 (2026-12-12). 판단은 그대로 10초마다.
// 온도, 개도는 평균, dtMs는 합(65535에서 멈춤), 긴급 닫기·움직임과 MOVE·CLOSE와 동작 이유는 그 30초에 있었으면 남기고,
// 나머지는 마지막 값
class TempRecPack {
public:
    bool add(const TempRec& r, TempRec& out);   // 30초가 차면 out을 채우고 true
    bool flush(TempRec& out);                   // 덜 찬 것도 꺼낸다 (다시 켜기 전)
private:
    TempRec  _last = {};
    float    _sumTm = 0, _u = 0;
    uint32_t _dt = 0;
    uint8_t  _n = 0, _flags = 0, _why = 0, _win[2] = { 0, 0 };
};

struct TrParams {
    float band = 0.5f;               // 불감대: 설정 ±
    uint32_t estMs = 10000;          // 10초 값
    uint8_t slopeN = 36;             // 속도 구간: 10초 값 36개 = 6분 (HIST_N 이하)
    float halfLifeS = 120;           // 속도 가중 반감기
    // 하우스 모형 고정값 (2026-12-22, 9일 기록에 맞춤. 분 단위, 공기 열용량 1)
    float mUA = 0.018f;              // 닫았을 때 틈
    float mB = 0.40f;                // 다 연 창의 세기
    float mDelayS = 120;             // 창 효과가 늦게 시작하는 시간
    float mTauS = 240;               // 창 효과가 퍼지는 시간
    float mK = 0.5f;                 // 흙·작물 덩어리와 주고받음
    float mMass = 4.0f;              // 덩어리 열용량 (공기의 배수)
    float mG = 1.5f;                 // 해 세기 (맑은 날 고도 sin 1당 도/분)
    float tout = 4.0f;               // 바깥 온도 (모를 때 고정값, 2026-12-22)
    // 판단
    float horizonMin = 12;           // 예측 길이
    float coldW = 2;                 // 설정보다 추운 쪽 무게
    float minGain = 0.003f;          // 비용(도², 예측 칸 평균)이 이만큼 넘게 줄어야 움직인다
    float minDu = 0.02f;             // 이보다 작은 환기량 변화는 후보에서 뺀다
    uint32_t gapMs = 60000;          // 창이 선 뒤 이만큼은 판단하지 않는다
    uint32_t resendMs = 120000;      // 같은 목표를 이 안에 다시 넣지 않는다 (home·CLOSE로 가는 중)
    float emgDrop = 0.5f;            // 긴급: 30초 동안 이만큼 떨어지면 기다리지 않는다
    uint8_t emgSteps = 3;            // 30초 = 10초 × 3
    uint32_t sunsetLeadS = 7200;     // 해 지기 2시간 전부터 최대 개도를 낮춘다
    // 일출·일몰 보정 (변온관리 설정, 2026-12-06). 0이면 보정 없음
    uint16_t riseShiftMin = 0;
    uint16_t setShiftMin = 0;
    int16_t ventExp = 0;             // 환기량 모양 VENT EXP (설정, −100~100, 0 = 개도 그대로)
};

// 환기량 (2026-12-22 사용자 결정): 개도 p(0~1)에서 (1 − e^(−k·p)) ÷ (1 − e^(−k)), k = VENT EXP ÷ 10. 0이면 p
namespace Vent {
    float of(float p, int16_t ventExp);
    float openingOf(float vent, int16_t ventExp);   // 거꾸로: 환기량 → 개도
}

class TempRegulator {
public:
    struct WinView {
        bool     eligible;
        PosState posState;
        cs_t     pos;
        cs_t     home;
        cs_t     limit;
        bool     moving;     // 움직이는 중 (2026-12-22)
    };

    void begin(const TmParams& ep, const TrParams& rp);
    void setSetpoint(int16_t setT10) { _set = setT10 / 10.0f; _setT10 = setT10; }
    void setSunShift(uint16_t riseMin, uint16_t setMin) { _r.riseShiftMin = riseMin; _r.setShiftMin = setMin; }
    void setVentExp(int16_t e) { _r.ventExp = e; }
    // 매 주기 (펌웨어 10ms, 시뮬레이터 1초). clockS = RTC 초 (0 = 시계 없음)
    uint8_t tick(uint32_t now, uint32_t clockS, bool valid, int16_t temp, bool paused,
                 const WinView v[2], Job jobs[2]);
    // 10초 단계 하나 (tick이 부른다). 기록을 다시 돌릴 때는 TempRec의 값으로 바로 부른다
    // dtMs: 지난 단계부터 지난 시간. 센서가 끊겼다 돌아오면 끊긴 동안도 들어가 길다 → 처음부터 모은다
    uint8_t step10(uint32_t now, uint32_t dtMs, uint32_t clockS, float Tm, float uAvg, bool paused,
                   const WinView v[2], Job jobs[2]);
    // 이번 10초 단계의 기록. 새 것이 있으면 true (한 번만)
    bool  takeRec(TempRec& r) { if (!_recNew) return false; r = _rec; _recNew = false; return true; }
    // 화면용: 창이 선 뒤 기다리는 중이면 남은 초, 아니면 다음 10초 판단까지
    uint16_t nextDecisionS(uint32_t now) const;
    const TempRec& lastRec() const { return _rec; }
    bool  ready() const { return _histN >= _r.slopeN; }
    float T() const { return _tNow; }
    float v() const { return _vel; }
    float P() const { return _pred; }
    float ventNow() const { return _uNow; }

private:
    float openingOf(const WinView& w) const;
    float ventOfWin(const WinView& w) const;
    void  dayRefresh(uint32_t clockS);
    float sunNow(uint32_t clockS);          // 보정한 해 (S). clockS != 0
    uint32_t setC() const;                  // 보정한 일몰 (그날 0시부터 초). 해가 지지 않으면 86400
    float slope() const;                    // ℃/분
    float cost(uint32_t clockS, float uNew, float* tEnd) const;   // 앞으로 uNew로 두면 예측 칸 평균 비용
    void  observe(float T, float u);        // 모형 상태(덩어리 온도, 창 효과)를 이어 간다
    uint8_t decide(uint32_t now, uint32_t clockS, bool emergency, const WinView v[2], Job jobs[2]);
    uint8_t put(uint32_t now, uint8_t i, JobType type, cs_t target, Job jobs[2], uint8_t n);
    void    fillRec(uint32_t now, uint32_t clockS, float Tm, float uAvg, bool paused, bool emergency,
                    const WinView v[2], const Job* jobs, uint8_t n);

    TrParams _r;
    TmParams _ep;
    float _set = 25;
    int16_t _setT10 = 250;
    TempRec _rec = {};
    bool  _recNew = false;
    // 측정
    int16_t _raw[3] = {};
    uint8_t _rawN = 0;
    float _sumT = 0, _sumU = 0;
    uint32_t _n = 0;
    uint32_t _lastEstMs = 0;
    bool  _estStarted = false;
    static const uint8_t HIST_N = 36;
    float _hist[HIST_N] = {};        // 10초 값, [0]이 최근
    uint8_t _histN = 0;
    float _tNow = 0, _vel = 0, _pred = 0, _predAct = 0;
    // 모형 상태
    static const uint8_t UH_N = 32;  // 지난 환기량 (10초마다, [0]이 최근). 늦음 D가 이 안이어야 한다 (최대 310초)
    float _uh[UH_N] = {};
    uint8_t _uhN = 0;
    float _uNow = 0, _mTm = 0, _mUe = 0;
    bool  _mInit = false;
    static const uint8_t SUN_N = 120;  // 예측 칸마다 맑은 날 해 (단계마다 한 번 계산해 후보들이 같이 쓴다)
    float _sunF[SUN_N] = {};
    uint8_t _sunFN = 0;
    void  fillSun(uint32_t clockS);
    // 움직임과 기다림
    bool  _wasMoving = false, _moving = false;
    uint32_t _idleMs = 0;            // 창이 선 때
    bool  _idleKnown = false;
    uint32_t _actMs = 0;             // 마지막 동작 때
    bool  _acted = false;
    float _uCmd = 0;                 // 마지막 동작의 목표 환기량
    bool  _gapWait = false;
    TrWhy _why = TrWhy::NONE;        // 이번 단계의 동작 이유
    // 같은 목표 다시 넣지 않기
    cs_t  _sentTgt[2] = { -2, -2 };
    uint32_t _sentMs[2] = { 0, 0 };
    // 해
    uint32_t _sunsetS = 0, _sunriseS = 0, _sunsetDay = 0xFFFFFFFF;
    bool  _night = false;
};
