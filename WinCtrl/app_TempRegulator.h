#pragma once
#include <stdint.h>
#include "Types.h"
#include "app_TempEstimator.h"   // TmParams (위치)만 쓴다

// ============================================================
//  3층: 온도제어 "반응 보고 다시" (2026-12-20 사용자 결정, 스펙 9절)
//  판단에는 잰 온도와 그 변화량, 제어기가 한 동작만 쓴다. 창 효과의 크기와 늦음, 바람, 해, 구름은
//  알아내거나 학습하지 않는다 (매번 다르다). 01.07까지의 하우스 모형(칼만필터, Q*)은 쓰지 않는다.
//  속도 계산만 float를 쓴다. 창 위치와 시간은 정수 그대로.
//
//  - 측정: 짧은 가운데값(3개) → 10초 값. 지금 온도 T = 최근 10초 값 3개 평균,
//    속도 v = 최근 6분(36개) 가중 직선 기울기(반감기 2분), 예측 P = T + v × 3분, L = 설정 − 0.5, H = 설정 + 0.5
//  - 10초마다 판단, 처음 맞는 것 하나: ① 열림이고 T < L → home까지 ② 열림이고 P < L → 10초 닫기
//    ③ T ≥ 설정, P > H, v ≥ 0 → 5초 × v/0.1(5~15초) 열기 ④ 모두 home 이하이고 T < L → CLOSE
//  - 다시 열기(닫기)는 반응(v가 0.08도/분 넘게 꺾임), 나빠짐(P가 0.2도 넘게 더), 상한(6분, 넘쳤으면 열기 3분) 중 하나일 때
//  - 긴급 닫기: 30초에 0.5도 넘게 떨어지면 ②를 닫은 뒤 기다림 없이. 해 지기 2시간 전부터 최대 개도를 낮추고 밤에는 닫는다
//  - 10초마다 기록 한 건(TempRec). 그 입력만으로 PC에서 같은 판단을 다시 돌릴 수 있다 (step10, test/sim/replay_raw.cpp)
// ============================================================

// 10초 단계 한 건, 30초 기록도 같은 모양 (64바이트, 플래시). 앞쪽은 판단의 입력 그대로, 뒤쪽은 판단 결과.
// 기록 모양 4(2026-12-20)부터 뒤쪽 칸의 뜻이 바뀌었다 (이름은 옛 것 그대로, 아래 주석이 지금 뜻)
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
    uint8_t  win[2];         // 비트 0 제어 대상, 1~2 PosState, 3 이번에 MOVE, 4 이번에 CLOSE
    int16_t  alpha;          // 속도 v × 1000 (℃/분)
    uint16_t b;              // 아래 8비트: 이번 동작 이유(TrWhy), 위 8비트: 1 연 뒤 기다림, 2 닫은 뒤 기다림
    uint16_t sigmaB;         // 마지막 동작에서 지난 초 (65535에서 멈춤, 아직 없으면 65535)
    int16_t  beta;           // 예측 P × 100 (℃)
    int16_t  d;              // 지금 온도 T(30초 평균) × 100 (℃)
    int16_t  innov;          // 마지막 동작 때의 v × 1000 (℃/분)
    int16_t  q;              // 마지막 동작 때의 P × 100 (℃)
    uint16_t uCmd;           // 마지막 동작의 크기 × 10 (초, 여닫은 시간. home·CLOSE·밤은 0)
    uint8_t  flags;          // 1 돌아감(10초 값 6분 모임), 8 밤, 16 긴급 닫기, 32 RTC, 64 이번에 움직임, 128 멈춤
    uint8_t  mode;           // 비트 0 수동, 1 메뉴, 2 변온관리, 3 환기 중 (Dispatcher가 채움), 4~7 기록 모양 번호
};
#pragma pack(pop)
// 기록 모양 번호. 2: 일출·일몰 보정, 3: 30초 기록 (2026-12-12), 4: "반응 보고 다시" (2026-12-20, 뒤쪽 칸의 뜻이 바뀜)
const uint8_t TEMP_STEP_VERSION = 4;
const uint8_t TEMP_REC_VERSION = 4;
const uint32_t TEMP_REC_UPTIME = 0x80000000u;

// 동작 이유 (TempRec.b 아래 8비트, 동작 로그 DECIDE의 a)
enum class TrWhy : uint8_t {
    NONE = 0,
    HOME,            // ① T < L: home까지
    CLOSE,           // ② 첫 닫기
    CLOSE_REACT,     // ② 다시 닫기: 반응
    CLOSE_WORSE,     // ② 다시 닫기: 나빠짐
    CLOSE_CAP,       // ② 다시 닫기: 상한
    OPEN,            // ③ 첫 열기
    OPEN_REACT,
    OPEN_WORSE,
    OPEN_CAP,
    FULL_CLOSE,      // ④ CLOSE
    NIGHT,           // 밤: 닫음
    SUNSET,          // 해 지기 전 최대 개도로 낮춤
    EMERGENCY,       // 긴급 닫기 (②, 기다림 없이)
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
    float band = 0.5f;               // 불감대: 설정 ± (2026-12-20)
    uint32_t estMs = 10000;          // 10초 값
    float predMin = 3.0f;            // 예측 = T + v × 이 분
    uint8_t slopeN = 36;             // 속도 구간: 10초 값 36개 = 6분 (HIST_N 이하)
    float halfLifeS = 120;           // 속도 가중 반감기
    float openMinS = 5, openMaxS = 15;   // 열기 크기 = openMinS × v / openRefV, 이 범위
    float openRefV = 0.1f;           // ℃/분
    float closeS = 10;               // 닫기 크기
    float bend = 0.08f;              // 반응: v가 동작 때보다 이만큼(℃/분) 꺾임
    float worsen = 0.2f;             // 나빠짐: P가 동작 때보다 이만큼(℃) 더
    uint32_t capMs = 360000;         // 기다림 상한
    uint32_t capOverMs = 180000;     // 지금 T > H면 열기 상한
    uint32_t resendMs = 120000;      // 같은 목표를 이 안에 다시 넣지 않는다 (home·CLOSE로 가는 중)
    float emgDrop = 0.5f;            // 긴급 닫기: 30초 동안 이만큼 떨어지면
    uint8_t emgSteps = 3;            // 30초 = 10초 × 3
    uint32_t sunsetLeadS = 7200;     // 해 지기 2시간 전부터 최대 개도를 낮춘다
    // 일출·일몰 보정 (변온관리 설정, 2026-12-06). 0이면 보정 없음
    uint16_t riseShiftMin = 0;
    uint16_t setShiftMin = 0;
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

    void begin(const TmParams& ep, const TrParams& rp);
    void setSetpoint(int16_t setT10) { _set = setT10 / 10.0f; _setT10 = setT10; }
    void setSunShift(uint16_t riseMin, uint16_t setMin) { _r.riseShiftMin = riseMin; _r.setShiftMin = setMin; }
    // 매 주기 (펌웨어 10ms, 시뮬레이터 1초). clockS = RTC 초 (0 = 시계 없음)
    uint8_t tick(uint32_t now, uint32_t clockS, bool valid, int16_t temp, bool paused,
                 const WinView v[2], Job jobs[2]);
    // 10초 단계 하나 (tick이 부른다). 기록을 다시 돌릴 때는 TempRec의 값으로 바로 부른다
    // dtMs: 지난 단계부터 지난 시간. 센서가 끊겼다 돌아오면 끊긴 동안도 들어가 길다 → 처음부터 모은다
    uint8_t step10(uint32_t now, uint32_t dtMs, uint32_t clockS, float Tm, float uAvg, bool paused,
                   const WinView v[2], Job jobs[2]);
    // 이번 10초 단계의 기록. 새 것이 있으면 true (한 번만)
    bool  takeRec(TempRec& r) { if (!_recNew) return false; r = _rec; _recNew = false; return true; }
    // 화면용: 기다리는 중이면 상한까지 남은 초, 아니면 다음 10초 판단까지
    uint16_t nextDecisionS(uint32_t now) const;
    const TempRec& lastRec() const { return _rec; }
    bool  ready() const { return _histN >= _r.slopeN; }
    float T() const { return _tNow; }
    float v() const { return _vel; }
    float P() const { return _pred; }

private:
    float openingOf(const WinView& w) const;
    void  dayRefresh(uint32_t clockS);
    float sunNow(uint32_t clockS);          // 보정한 해 (S). clockS != 0
    uint32_t setC() const;                  // 보정한 일몰 (그날 0시부터 초). 해가 지지 않으면 86400
    float slope() const;                    // ℃/분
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
    float _tNow = 0, _vel = 0, _pred = 0;
    // 기다림
    bool  _wOpen = false, _wClose = false;
    uint32_t _actMs = 0;             // 마지막 동작 때
    bool  _acted = false;
    float _vAct = 0, _pAct = 0, _stepAct = 0;
    TrWhy _why = TrWhy::NONE;        // 이번 단계의 동작 이유
    // 같은 목표 다시 넣지 않기
    cs_t  _sentTgt[2] = { -2, -2 };
    uint32_t _sentMs[2] = { 0, 0 };
    // 해
    uint32_t _sunsetS = 0, _sunriseS = 0, _sunsetDay = 0xFFFFFFFF;
    bool  _night = false;
};
