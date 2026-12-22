#pragma once
#include <stdint.h>
#include "Types.h"

// ============================================================
//  2층: 동작 이벤트 (2026-12-12 사용자 결정, 동작 로그)
//  현장에서는 실시간으로 볼 수 없으므로 새 동작의 시도, 중간, 완료를 모두 플래시에 남긴다.
//  창(ctl_Window)과 조정(app_Dispatcher)은 여기에 짧은 이벤트만 넣고, 화면 태스크가 글로 바꿔(io_ActText)
//  플래시에 쓴다. 하드웨어를 부르지 않는다. 늘 되풀이되는 일(움직이지 않은 1분 판단 등)은 넣지 않는다.
// ============================================================
enum class Act : uint8_t {
    // 창 (win = 0, 1). 위치는 cs와 백분율(0.1 = 1, 모름 -1)을 같이 넣는다
    JOB,            // 새 목표: a JobType, b JobSource, c 1 = 움직이는 중에 바뀜. v 위치, %, 목표, %(CLOSE 0)
    JOB_NONE,       // 사용자의 목표인데 움직일 것이 없음: v 위치, %
    REJECT,         // 잡을 받지 않음: a JobType, b JobSource, c WinState
    DRIVE,          // 모터 출발: a WinState, b 원점 잡기 단계 또는 CalPhase, c 1 = 하강. v 위치, %, 끊은 횟수(측정)
    RUN,            // 출발 2초 뒤: c 1 = 하강. v 0.3초 평균 전류, 위치, %
    CUT,            // 모터 끊음: a Cut, b 1 = 출발 전(MC 기다림), c 1 = 하강. v 돌린 시간(cs), 위치, %, 최대 전류, 평균 전류
    END,            // 동작 끝: a WinState, b 마지막 Cut. v 위치, %, 걸린 시간(cs)
    JUDGE,          // 구동 중 이상: a Cause, c 1 = 하강. v 0.3초 평균 전류, 경계, 구동 시간(ms), 위치, %
    RESYNC,         // top 전에 상한 리밋에 닿음: a 1 = top으로 보고 이어감, 0 = 원점부터. v 계산 위치, top
    PASS,           // 올라가며 원점 센서 지점 통과: v 센서 지점
    FIND,           // 위치 찾기 시작: a 0 처음, 1 이어서 내려감, 2 이어서 되돌아감. v 이미 내려온 시간
    FIND_AT,        // 있던 위치를 알아냄: v 내려온 시간, 계산 위치, 돌아갈 곳, %
    FIND_WAIT,      // 못 찾음, 조금 뒤 다시
    FIND_HOLD,      // 사용자가 세움, 스스로 다시 찾지 않음
    SENSOR,         // 원점 센서 입력: a SensorState
    SENSOR_KNOWN,   // 원점 센서 유무를 정함: a 1 있음, 0 없음
    FAULT_CLEAR,    // 고장 해제: a Cause
    FAULT_RESTORE,  // 켤 때 미확인 고장으로 시작: a Cause
    CAL1,           // 측정 결과 1: a CalPhase, b Cause, c 1 = 범위 밖. v 상승, 하강, 상승 저장 전류, 하강 저장 전류, 상승 평균, 하강 평균
    CAL2,           // 측정 결과 2: b 끊은 횟수. v 두 번째 상승, 끊으며 하강, 흘러내림, 센서 지점
    // 조정 (win = ACT_NO_WIN)
    BOOT,           // 켤 때 점검 끝: a 온도 센서 있음. v 온도 센서 전류(µA), 비상 버튼 전압, MC 뒤 전압
    ESTOP,          // a 1 눌림, 0 풀림. v 전압
    MC,             // a 0 뗌, 1 붙임, 2 전압 확인. v 전압
    TEMP_SENS,      // a 0 끊김, 1 범위 넘음, 2 돌아옴. v 전류(µA), 마지막 온도
    DECIDE,         // 온도 판단으로 창을 움직임: a 이유(TrWhy), b 여닫을 창, c CLOSE할 창. v 지금 온도×100, 목표, 속도×1000, 그대로 둔 12분 뒤 예측×100, 지금 환기량×1000, 목표 환기량×1000 (2026-12-22)
    TFLAGS,         // 온도제어 상태가 바뀜: a 지금, b 전 (TempRec.flags의 8 밤)
    TARGET,         // 목표 온도 바뀜: v 전, 지금
    STAGE,          // 변온관리 단계: a 지금, b 전. v 온도, 목표
    VENT,           // 환기: a VENT_*, b VentWhy, c 1 = 오후. v 온도
    VENT_HOLD,      // 다 열림: c 1 = 오후. v 온도, 닫을 때까지 초
    LATE,           // 제어 주기가 밀림: v ms
    QUEUE_FULL      // 얼럿 큐가 넘쳐 전체 정지
};
const uint8_t ACT_NO_WIN = 0xFF;

// 모터를 끊은 이유
enum class Cut : uint8_t {
    NONE, ARRIVED, LIMIT, END_STOP, REVERSE, USER, ESTOP, TEMP_LOST, NO_CURRENT, TIMEOUT, OVERLOAD, DRIVER,
    SENSOR, CAL_PAUSE, BACKOFF, OTHER
};

struct ActEvent {
    uint32_t ms;
    Act      act;
    uint8_t  win;
    uint8_t  a, b, c;
    int32_t  v[6];
};

// 이벤트 고리. 넘치면 새 것을 버리고 수를 센다 (앞선 시도를 지키는 쪽이 원인을 찾기 쉽다)
class ActRing {
public:
    static const uint8_t SIZE = 48;
    void setNow(uint32_t now) { _now = now; }
    void add(Act act, uint8_t win, uint8_t a = 0, uint8_t b = 0, uint8_t c = 0, int32_t v0 = 0, int32_t v1 = 0,
             int32_t v2 = 0, int32_t v3 = 0, int32_t v4 = 0, int32_t v5 = 0) {
        ActEvent e = { _now, act, win, a, b, c, { v0, v1, v2, v3, v4, v5 } };
        push(e);
    }
    void push(const ActEvent& e) {
        if (_n == SIZE) { _dropped++; return; }
        _e[(_head + _n) % SIZE] = e;
        _n++;
    }
    bool pop(ActEvent& e) {
        if (_n == 0) return false;
        e = _e[_head];
        _head = (uint8_t)((_head + 1) % SIZE);
        _n--;
        return true;
    }
    uint8_t  room() const { return (uint8_t)(SIZE - _n); }
    uint32_t dropped() const { return _dropped; }
private:
    ActEvent _e[SIZE] = {};
    uint8_t  _head = 0, _n = 0;
    uint32_t _now = 0, _dropped = 0;
};
