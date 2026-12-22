#pragma once
#include <stdint.h>
#include "config.h"

// ============================================================
//  공통 열거형
// ============================================================
enum class Model : uint8_t { W50, W300 };

// 원점 센서 입력: 있음(ON, 원점 높이 아래), 없음(OFF), 모름(전원 켠 직후 첫 판정 전)
enum class SensorState : uint8_t { UNKNOWN, PRESENT, ABSENT };

enum class WinState : uint8_t {
    IDLE, HOMING, MOVING, CLOSING, REVERSE_WAIT, CALIBRATING, LIMIT, FAULT, ESTOP
};

// 위치의 유효 여부는 숫자와 따로 둔다
enum class PosState : uint8_t { UNKNOWN, CLOSED, VALID };

// 고장과 에러 원인. 에러 저장(11절)의 원인 값으로도 쓴다.
enum class Cause : uint8_t {
    NONE = 0,
    OVERLOAD, NO_CURRENT, LIMIT_HIT, DRIVER, TIMEOUT, SENSOR, RELAY,  // 하드웨어 이상 (멈추는 것은 isStopCause만)
    HOME_SENSOR,                                                     // 원점 센서 에러 (센서 없이 계속)
    TEMP_LOST, TEMP_BAD                                              // 온도 센서 끊김, 이상
};

inline bool isFaultCause(Cause c) { return c >= Cause::OVERLOAD && c <= Cause::RELAY; }
// 동작을 멈추는 고장은 과전류뿐이다: 과부하, 드라이버 고장 신호. 나머지는 경고만 (스펙 6절, 2026-11-28)
inline bool isStopCause(Cause c) { return c == Cause::OVERLOAD || c == Cause::DRIVER; }

// ============================================================
//  잡 (화면/온도제어 → 제어)
// ============================================================
enum class JobType : uint8_t { MOVE, CLOSE, HOME, CALIBRATE, SETTINGS_CHANGED };
enum class JobSource : uint8_t { ENCODER, TEMP_CONTROL };

// 위치 동기(1+2)의 잡은 창 칸이 "양쪽"이다. 두 창 모두에 같은 주기에 넣는다 (스펙 2절)
const uint8_t JOB_BOTH = 2;

struct Job {
    JobType   type;
    JobSource source;
    uint8_t   window;      // 0, 1, JOB_BOTH. SETTINGS_CHANGED는 아래 마스크를 씀
    cs_t      target;      // MOVE의 목표. JOB_BOTH면 창1의 목표 (-1 = CLOSE)
    cs_t      target2;     // JOB_BOTH: 창2의 목표 (-1 = CLOSE)
    uint8_t   bothMask;    // JOB_BOTH: 움직일 창 (비트 0, 1)
    uint8_t   timesMask;   // SETTINGS_CHANGED: 시간 값이 바뀐 창 (비트 0, 1)
    uint8_t   calMask;     // SETTINGS_CHANGED: 측정 결과를 저장한 창
};

// ============================================================
//  얼럿 (화면 → 제어). 잡보다 먼저 처리한다.
// ============================================================
enum class AlertType : uint8_t {
    STOP_ALL,         // 전체 정지
    CLEAR_FAULT,      // 고장 해제 (window, 공통이면 0xFF)
    RECHECK_SENSOR,   // 원점 센서 에러 확인: 센서 판단을 처음으로
    RESTORE_FAULT,    // 전원 켤 때 미확인 고장으로 시작
    SENSOR_HISTORY,   // 이 창의 원점 센서 에러 기록이 있음
    MENU_ENTER,       // 설정 메뉴 들어감 (온도제어 멈춤)
    MENU_EXIT,
    MODE_MANUAL,      // 위치 항목을 고름: 수동, 온도제어 멈춤 (스펙 7절)
    MODE_AUTO,        // 자동: 설정 온도 하나
    MODE_VAR          // 변온관리: 해 기준 단계와 환기 (2026-12-06)
};

struct Alert {
    AlertType type;
    uint8_t   window;
    Cause     cause;
};

// ============================================================
//  설정 (플래시에 저장)
// ============================================================
// 위치는 bottom(내장 하한 리밋)에서 올라간 초로 센다 (스펙 3절, 2026-11-22).
// 모터 정보(상승/하강/원점 시간, 최대 운전 전류)가 비어 있으면 모델 기본값으로 움직인다 (스펙 8절).
struct WindowSettings {
    cs_t     upTime;       // 상승 시간 bottom → top (CS_EMPTY = 모델 기본값)
    cs_t     downTime;     // 하강 시간 top → bottom (CS_EMPTY = 모델 기본값)
    cs_t     homeTime;     // 원점 시간 bottom → home (CS_EMPTY = 모델 기본값)
    cs_t     backoff;      // 되내림 시간 (원점 센서를 켠 창)
    cs_t     sensorRun;    // 측정으로 잰 bottom → 센서 지점 (메뉴에 보이지 않음, 원점 시간 계산)
    int16_t  limitPct;     // 상한 리밋, 위치 백분율 0.1 단위 (PCT_MAX = 리밋 없음)
    int32_t  iMaxUp;       // 최대 운전 전류 mA, 넘으면 과부하 (-1 = 모델 기본값)
    int32_t  iMaxDn;
    int16_t  maxRunS;      // 최대 구동 시간 초 (-1 = 자동: 상승 시간의 1.2배)
    bool     homeSensAuto; // 원점 센서 사용: 자동(true) / 끔(false, 기본)
    bool     link;         // 위치 동기와 온도제어에 참여 (LINK)
    cs_t     driftDn;      // 하강 흘러내림: 내려가다 끊으면 더 내려가는 양, 하강 시간 기준 (저장 모양 6, 2026-12-10)
};

struct TempSettings {
    bool     sensorAuto;   // 온도 센서 사용: 자동 / 끔
    int16_t  setT;         // 설정 온도 (0.1도)
    // 아래 7개는 옛 온도제어(app_TempControl, 2026-12-04에 지움)의 값. 저장 모양을 지키려고 남겨 두고 쓰지 않는다.
    // 하우스 모형 제어의 불감대는 TrParams::band(0.3도 고정, 2026-12-06)이고 이 칸은 쓰지 않는다
    int16_t  deadband;     // (안 씀) 불감대 (0.1도)
    uint16_t periodS;      // (안 씀) 판단 주기 (초)
    cs_t     step;         // (안 씀) 한 단계
    cs_t     stepAdd;      // (안 씀) 단계 증가량
    cs_t     stepMax;      // (안 씀) 최대 단계
    uint8_t  slopeMin;     // (안 씀) 기울기 구간 (분)
    uint8_t  aheadMin;     // (안 씀) 내다보는 시간 (분)
    int16_t  t4;           // 4mA 온도 (0.1도)
    int16_t  t20;          // 20mA 온도
    int16_t  offset;       // 온도 보정값
};

// 변온관리 (2026-12-06 사용자 결정, 딸기 습도). 시각은 일출·일몰 기준의 분.
// 하루: 아침(닫고 데움) → 오전 환기 → 낮(dayT) → 오후 환기 → 저녁(eveT) → 밤(닫음)
struct VarTempSettings {
    uint8_t  riseMin;      // 일출 보정: 계산한 일출 + 분. 이 하우스에 해가 드는 시각 (하우스 모형도 씀)
    uint8_t  setMin;       // 일몰 보정: 계산한 일몰 − 분. 밤 시작 (하우스 모형도 씀)
    uint8_t  amMin;        // 오전 환기: 보정 일출 + 분 (그 전에 amEarly에 닿으면 앞당김)
    uint8_t  pmMin;        // 오후 환기: 보정 일몰 − 분
    uint8_t  amOpenS;      // 환기 때 home에서 여는 초 (두 창 모두)
    uint8_t  pmOpenS;
    uint8_t  amHoldMin;    // 다 연 뒤 이 분이 지나면 닫음
    uint8_t  pmHoldMin;
    int16_t  amDrop;       // 열 때 온도에서 이만큼 떨어지면 닫음 (0.1도)
    int16_t  pmDrop;
    int16_t  amEarly;      // 아침에 이 온도에 닿으면 오전 환기 (0.1도)
    int16_t  dayT;         // 낮 목표 (오전 환기 뒤)
    int16_t  eveT;         // 저녁 목표 (오후 환기 뒤)
    int16_t  minT;         // 환기 하한: 시작할 때 이 아래면 환기하지 않음
};

struct Settings {
    uint16_t       version;
    WindowSettings win[2];
    TempSettings   temp;
    bool           clickSound;
    bool           alarmSound;
    // 제품 구성 (스펙 8절, 2026-11-28). 기본 구성은 MC 없음, 원점 센서 없음, 온도 센서 없음
    bool           relayUse;     // 주 차단 MC 있음. 끄면 MC 자가 점검과 감시를 하지 않는다
    bool           basicAcked;   // 처음 켤 때의 구성 경고를 확인함 (한 번만 보인다)
    VarTempSettings vt;          // 변온관리 (저장 모양 5, 2026-12-06)
    int16_t        ventExp;      // 환기량 모양 VENT EXP −100~100, 0 = 개도 그대로 (저장 모양 7, 2026-12-22)
};

// ============================================================
//  상태 복사본 (제어 → 화면, 나중에 통신 쪽도 읽음)
// ============================================================
// WAIT_3 ~ PAUSE: 하강 흘러내림 재기 (2026-12-10). 다시 top까지 올리고(UP2),
// 하강 시간을 CAL_PAUSE_COUNT + 1 등분한 자리마다 끊고 쉬며(PAUSE) 내린다(DOWN2)
enum class CalPhase : uint8_t { NONE, DOWN_FIRST, WAIT_1, UP, WAIT_2, DOWN, WAIT_3, UP2, WAIT_4, DOWN2, PAUSE, DONE, FAILED };

struct CalStatus {
    CalPhase phase;
    bool     sensorMode;   // 센서로 잰 측정인지
    cs_t     elapsed;      // 현재 단계의 경과 시간
    int32_t  currentMa;
    Cause    failCause;    // 실패 원인 (정지/비상정지로 중단되면 NONE)
    bool     outOfRange;   // 끝까지 갔지만 값이 허용 범위 밖
    // 결과 (phase == DONE). 최대 운전 전류는 잰 값 × 1.3 (저장할 값)
    cs_t     upTime, downTime;
    cs_t     sensorRun;    // bottom → 센서 지점 (센서로 잰 측정만, 아니면 CS_EMPTY)
    int32_t  iMaxUp, iMaxDn, iAvgUp, iAvgDn;
    // 하강 흘러내림 (2026-12-10). 저장하지 않고 보여주기만 한다
    cs_t     upTime2;      // 두 번째 bottom → top (확인용)
    cs_t     downStopRun;  // 끊고 쉬며 내린 하강에서 모터를 돌린 시간의 합 (T2)
    uint8_t  pauses;       // 실제로 끊고 쉰 횟수 (지금 몇 번째인지도 이것으로 보인다)
    cs_t     drift;        // 한 번 설 때 흘러내림 = (downTime − T2) ÷ pauses. 음수일 수 있다
};

struct WindowStatus {
    WinState    state;
    PosState    posState;
    cs_t        pos;
    cs_t        target;         // 이동 중의 목표 (CLOSE면 -1)
    int8_t      dir;            // 구동 중 방향 (+1 상승, -1 하강, 0 정지)
    int8_t      nextDir;        // REVERSE_WAIT 뒤 방향
    Cause       fault;          // FAULT 원인
    bool        configured;     // 이동을 받을 수 있는 설정인지
    bool        defaults;       // 비어 있는 모터 정보를 모델 기본값으로 채워 쓰는 중
    bool        sensorFound;    // 원점 센서 "있음"으로 정해짐 (입력이 ON이 됨)
    bool        sensorAbsent;   // "없음"으로 정해짐 (OFF인 채로 하한). 둘 다 false면 아직 모름
    bool        sensorActive;   // 지금 센서로 원점을 잡는지
    bool        sensorError;    // 원점 센서 에러 표시 중
    bool        resync;         // 일찍 리밋에 닿아 끝점에서 위치를 다시 맞추는 중 (2026-11-26)
    SensorState sensor;
    cs_t        home;           // home 위치 (bottom = 0)
    cs_t        maxPos;         // top 위치
    cs_t        limit;          // 실제로 쓰는 상한 위치 (리밋 OFF면 top)
    int32_t     currentMa;
    int32_t     moveMaxMa;      // 마지막(또는 지금) 이동의 최대 전류 (0.3초 평균)
    int32_t     overloadUpMa;   // 과부하 기준
    int32_t     overloadDnMa;
    CalStatus   cal;
};

struct TempStatus {
    bool     found;        // 전원 켤 때 감지 (설정 끔이면 false)
    bool     valid;        // 지금 값이 유효한지
    int16_t  temp;         // 현재 온도 (0.1도)
    uint16_t nextS;        // 다음 판단까지 남은 초 (화면 표시용)
    bool     paused;       // 설정 메뉴나 수동 때문에 멈춤
    bool     manual;       // 수동 (위치 항목을 고름)
    // 온도제어 "모형 예측" (2026-12-22): 마지막 10초 단계 (TempRec과 같은 단위)
    int16_t  vel;          // 속도 v × 1000 (℃/분)
    int16_t  pred;         // 그대로 두면 12분 뒤 예측 × 100 (℃)
    uint16_t why;          // TempRec.b: 아래 8비트 마지막 단계의 동작 이유(TrWhy), 위 8비트 1 선 뒤 기다림, 2 움직이는 중
    uint16_t step;         // 마지막 동작의 목표 환기량 × 1000
    uint8_t  flags;        // TempRec.flags
    // 변온관리 (2026-12-06)
    uint8_t  mode;         // TEMP_MODE_*
    uint8_t  vtStage;      // VtStage (변온관리가 아니거나 시계가 없으면 NONE)
    int16_t  target;       // 지금 목표 (0.1도). TARGET_NONE = 없음 (밤)
    uint16_t ventLeftS;    // 환기로 열어 둔 동안 닫을 때까지 남은 초. VENT_LEFT_NONE = 아님
    uint8_t  vtAm, vtPm;   // 오늘 오전/오후 환기: VENT_WAIT, VENT_RUN, VENT_DONE, VENT_SKIP
};
const uint8_t  TEMP_MODE_AUTO = 0, TEMP_MODE_MANUAL = 1, TEMP_MODE_VAR = 2;
const int16_t  TARGET_NONE = -32768;
const uint16_t VENT_LEFT_NONE = 0xFFFF;
const uint8_t  VENT_WAIT = 0, VENT_RUN = 1, VENT_DONE = 2, VENT_SKIP = 3;
// 환기를 건너뛰었거나 닫은 이유 (동작 로그, 2026-12-12)
enum class VentWhy : uint8_t { NONE, COLD, OPEN_ALREADY, PASSED, DROPPED, HELD };
// 변온관리 단계. 화면에는 세 글자 [MOR] [AMV] [DAY] [PMV] [EVE] [NGT]
enum class VtStage : uint8_t { NONE, MOR, AMV, DAY, PMV, EVE, NGT };

// 제어 쪽에서 생긴 에러를 화면 태스크가 에러 저장에 넣도록 넘기는 고리
const uint8_t EVENT_RING_SIZE = 8;
struct ErrorEvent {
    uint8_t window;        // 1, 2, 0 = 공통
    Cause   cause;
};

struct Status {
    WindowStatus win[2];
    TempStatus   temp;
    Model        model;
    bool         bootDone;     // 자가 점검과 센서 판단이 끝났는지
    bool         estop;
    bool         relayUse;     // MC 있음 설정
    bool         relayFault;   // MC 경고가 한 번이라도 남 (운전은 막지 않음)
    bool         relayOn;      // MC FET A, B가 모두 켜짐 (디버그 표시용)
    int32_t      relayMv;      // MC 뒤 전압 (디버그 표시용)
    int32_t      estopMv;      // 비상 버튼 뒤 전압 (디버그 표시용)
    int32_t      tempUa;       // 온도 센서 전류 (디버그 표시용)
    uint32_t     eventCount;   // 지금까지 넣은 이벤트 수
    ErrorEvent   events[EVENT_RING_SIZE];
};

inline bool isMovingState(WinState s) {
    return s == WinState::HOMING || s == WinState::MOVING || s == WinState::CLOSING
        || s == WinState::REVERSE_WAIT || s == WinState::CALIBRATING;
}
