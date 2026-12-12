#pragma once
#include <stdint.h>
#include "Types.h"
#include "ctl_Window.h"
#include "ctl_Safety.h"
#include "app_TempRegulator.h"
#include "app_VarTemp.h"

// ============================================================
//  3층: 조정. 얼럿과 잡을 받아 창에 넘기고, 창 2개와 MC,
//  비상정지, 온도제어(하우스 모형, app_TempRegulator)와 변온관리(app_VarTemp)를 한 주기씩 진행한다.
//  모드: 자동(설정 온도 하나), 변온관리(해 기준 단계와 환기, 시계가 있어야 함), 수동 (2026-12-06)
//  하드웨어를 부르지 않는다. app_ControlTask가 잰 값을 넘기고 출력을 건다.
// ============================================================

struct ControlInputs {
    uint32_t    now;
    int32_t     currentMa[2];
    bool        driverFault[2];
    SensorState sensor[2];
    int32_t     relayMv;        // MC 뒤 24V 쪽 전압
    int32_t     estopMv;        // 비상 버튼 뒤 24V 쪽 전압
    int32_t     tempUa;         // 온도 센서 전류 (µA)
    uint32_t    clockS;         // RTC 초 (화면 태스크가 알려 줌, 0 = 시계 없음)
};

struct ControlOutputs {
    int8_t   dir[2];
    uint16_t duty[2];
    bool     fetA;
    bool     fetB;
};

class Dispatcher {
public:
    void begin(Model model, const Settings& s, uint32_t now);

    void alert(const Alert& a, uint32_t now);
    bool job(const Job& j, uint32_t now);
    void settingsChanged(const Settings& s, uint8_t timesMask, uint8_t calMask);

    ControlOutputs step(const ControlInputs& in);
    void fillStatus(Status& st) const;

    bool bootDone() const { return _bootDone; }

    // 상태 LED를 켤지 (스펙 7절). 부팅 중 계속 켜짐, 고장, 미확인 에러, 비상정지는 빠르게, 그 밖은 1초에 한 번 짧게
    bool statusLedOn(uint32_t now) const;
    // 미확인 에러 여부는 에러 기록을 가진 화면 태스크가 알려 준다
    void setUnackedError(bool on) { _unacked = on; }
    // MC 경고가 전원을 켠 뒤 한 번이라도 났는지. MC 없음 설정이면 늘 거짓.
    // 경고일 뿐 운전은 막지 않는다 (스펙 6절, 2026-11-28)
    bool relayFault() const { return _s.relayUse && _relay.warned(); }
    const Window& window(uint8_t i) const { return _w[i]; }
    // 온도제어의 10초 단계 (새 것이 있으면 true, 한 번만). 화면 태스크가 30초로 모아 플래시에 남긴다
    bool takeTempRec(TempRec& r);
    // 동작 이벤트 (2026-12-12). 제어 태스크가 화면 태스크로 넘긴다
    ActRing& acts() { return _acts; }

private:
    void bootStep(const ControlInputs& in);
    void pushEvent(uint8_t window, Cause c);
    void note(Act act, uint8_t a = 0, uint8_t b = 0, uint8_t c = 0, int32_t v0 = 0, int32_t v1 = 0, int32_t v2 = 0) {
        _acts.add(act, ACT_NO_WIN, a, b, c, v0, v1, v2);
    }
    bool submit(const Job& j);           // 창에 넣고, 받지 않으면 남긴다
    void noteVar();                      // 변온관리 단계와 환기가 바뀌었으면 남긴다
    void noteDecide(const Job* jobs, uint8_t n);

    Model       _model = Model::W50;
    Settings    _s = {};
    Window      _w[2];
    RelayControl _relay;
    TempRegulator _temp;
    uint8_t     _month = 0;
    uint32_t    _nowMs = 0;          // 온도제어에 평년값을 넣은 달 (0 = 아직 시계 모름)
    HoldFilter  _estop;

    uint32_t    _startMs = 0;
    bool        _bootDone = false;
    int64_t     _tempSum = 0;
    uint32_t    _tempN = 0;

    bool        _tempFound = false;
    bool        _tempValid = false;
    int16_t     _tempValue = 0;
    uint32_t    _tempBadSince = 0;
    bool        _tempBadPending = false;
    bool        _menu = false;
    bool        _modeKnown = false;  // 화면 태스크가 모드를 알려 줌 (그 전에 미확인 고장을 넘긴다): 위치 찾기를 시작해도 됨
    bool        _wasFinding = false; // 온도제어를 하는 창이 위치를 찾는 중이었음
    bool        _manual = false;     // 위치 항목을 고름 (온도제어 멈춤)
    bool        _var = false;        // 변온관리 모드 (시계가 없으면 자동처럼 설정 온도로)
    VarTemp     _vt;
    VarTemp::Out _vo = {};           // 마지막 변온관리 결과 (시계가 있는 변온관리일 때만)
    bool        _varOn = false;      // 지난 주기에 변온관리가 돌았음
    int16_t     _regSet = 0;         // 하우스 모형 제어에 넣은 목표
    bool        _relayRestart = false;   // MC 없음 → 있음으로 바뀜: 다음 주기에 자가 점검부터
    int32_t     _lastTempUa = 0;         // 마지막으로 읽은 온도 센서 전류 (설정에서 켤 때 판단)
    int32_t     _lastRelayMv = 0;        // 디버그 표시용으로 마지막 입력과 출력을 둔다
    int32_t     _lastEstopMv = 0;
    bool        _lastRelayOn = false;
    bool        _unacked = false;

    // 동작 로그: 지난 값과 비교해 바뀐 때만 남긴다
    ActRing     _acts;
    bool        _logEstop = false;
    uint8_t     _logMc = 0;              // 0 뗌, 1 붙임, 2 전압 확인
    uint8_t     _logFlags = 0;
    VtStage     _logStage = VtStage::NONE;
    uint8_t     _logAm = VENT_WAIT, _logPm = VENT_WAIT;
    bool        _logHold = false;

    uint32_t    _eventCount = 0;
    ErrorEvent  _events[EVENT_RING_SIZE] = {};
};
