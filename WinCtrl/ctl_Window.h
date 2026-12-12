#pragma once
#include <stdint.h>
#include "Types.h"
#include "ctl_Safety.h"
#include "ctl_Act.h"

// ============================================================
//  2층: 창 하나의 상태 흐름, 위치 계산, 구동 중 판정
//
//  하드웨어를 직접 부르지 않는다. 제어 태스크가 매 주기 잰 값을
//  WindowInputs로 넘기고, 돌려받은 WindowOutputs를 모터에 건다.
//  그래서 PC에서 가짜 값으로 시험할 수 있다.
//
//  상태는 enum 하나와 switch 하나로 처리한다 (스펙 4절 "상태 흐름 구현").
// ============================================================

struct WindowInputs {
    uint32_t    now;            // ms
    int32_t     currentMa;      // 이 창 모터 전류
    bool        driverFault;    // 전류 감지 전압이 클램프 수준
    SensorState sensor;         // 원점 센서 ON = PRESENT, OFF = ABSENT (0.1초 유지, 처음 판정 전 UNKNOWN)
    bool        relayReady;     // 주 차단 MC가 붙고 0.1초 지남
};

struct WindowOutputs {
    int8_t   dir;        // +1 상승, -1 하강, 0 끊음
    uint16_t duty;       // 0~1000
    bool     wantRelay;  // 주 차단 MC가 필요함 (방향 전환 정지 중 포함)
};

class Window {
public:
    void begin(uint8_t index, Model model, uint32_t now);
    void setActs(ActRing* r) { _acts = r; }    // 동작 이벤트를 넣을 곳 (없으면 남기지 않는다)

    // 설정
    void setSettings(const WindowSettings& s) { useSettings(s); }
    void settingsChanged(const WindowSettings& s, bool timesChanged, bool calSaved);
    void setSensorHistory() { _sensorHistory = true; }   // 이 창의 원점 센서 에러 기록이 있음 (전원 켤 때)

    // 잡과 얼럿
    bool submit(const Job& job);               // "다음 목표" 칸에 넣음. 받지 않으면 false
    void stop(uint32_t now);                   // 전체 정지 얼럿
    void clearFault(uint32_t now);
    void restoreFault(Cause c);                // 전원 켤 때 미확인 고장으로 시작
    void recheckSensor();                      // 원점 센서 에러 확인: 센서 판단을 처음으로 돌림
    void setEstop(bool on, uint32_t now);
    void stopTemp(uint32_t now);               // 온도 센서 끊김: 온도제어가 움직이던 것만 그 자리에 세움

    // 위치 찾기 (2026-12-12 사용자 결정). 허락된 동안, 저장된 모터 시간이 있는 창이 위치를 모르면
    // 스스로 내려가며 잰 시간으로 있던 위치를 알아내고, home보다 위였으면 그 위치로, 아니면 home으로 간다
    void allowFind(bool on) { _findAllowed = on; }
    bool finding() const { return _finding && isMovingState(_state); }

    WindowOutputs tick(const WindowInputs& in);

    void fillStatus(WindowStatus& st) const;
    bool popEvent(Cause& c);                   // 에러 저장으로 넘길 일

    // 조정 층(온도제어)에서 쓰는 조회
    WinState state() const       { return _state; }
    PosState posState() const    { return _posState; }
    cs_t     pos() const         { return _pos; }      // bottom = 0 (스펙 3절)
    cs_t     home() const        { return _s.homeTime; }
    cs_t     limitPos() const;
    cs_t     maxPos() const;                           // top
    bool     configured() const;
    // 센서로 원점을 잡는지. 설정이 "자동"이고 아직 정해지지 않았으면 있는 것처럼 잡는다 (스펙 10절)
    bool     sensorActive() const { return _s.homeSensAuto && _known != Known::ABSENT && !_sensorErrMode; }

private:
    enum class Known : uint8_t { UNDECIDED, PRESENT, ABSENT };
    void decideAbsentAtBottom(uint32_t now);
    void calAtBottom(SensorState sensor, uint32_t now);
    void calFinish(cs_t lastRun);              // 끊고 쉬며 내린 하강이 bottom에 닿음: 흘러내림 계산, 끝

    enum class Goal : uint8_t { NONE, TARGET, CLOSE };
    enum class HomePhase : uint8_t { DOWN_TO_SENSOR, EXTRA_DOWN, UP, NOSENSOR_DOWN };
    enum class FaultPhase : uint8_t { HOLD, BACKOFF_WAIT, BACKOFF_RUN };

    // 목표와 움직임 시작
    void beginGoal(uint32_t now);
    void startState(WinState st, int8_t dir, uint32_t now);
    bool needWait(int8_t dir, uint32_t now) const;
    void goReverseWait(WinState resume, int8_t dir, uint32_t now);
    void startHoming(uint32_t now);
    bool needHoming() const;
    void tickFind(uint32_t now);
    void findAt(cs_t base, cs_t run);          // base까지 내려오는 데 run이 걸렸음: 있던 위치를 계산해 목표로
    void forgetFind() { _finding = false; _findResume = false; _findHold = false; _findWait = false; }
    bool hasMotorTimes() const { return _raw.upTime > 0 && _raw.downTime > 0; }
    void applyPending(uint32_t now);
    void settleIdle();

    // 구동
    void startDrive(int8_t dir, uint32_t now);
    void cut(uint32_t now, Cut why);
    void note(Act act, uint8_t a = 0, uint8_t b = 0, uint8_t c = 0, int32_t v0 = 0, int32_t v1 = 0,
              int32_t v2 = 0, int32_t v3 = 0, int32_t v4 = 0, int32_t v5 = 0) {
        if (_acts) _acts->add(act, _index, a, b, c, v0, v1, v2, v3, v4, v5);
    }
    int32_t pctOf(cs_t pos) const;             // 로그용 백분율
    int32_t pctNow() const { return _posState == PosState::UNKNOWN ? -1 : (_posState == PosState::CLOSED ? 0 : pctOf(_pos)); }
    void noteJob(const Job& j, Goal g, cs_t t, bool moving, uint32_t now);
    void noteJudge(Cause c, int32_t limitMa, uint32_t now);
    void noteEnd(uint32_t now);
    void accumulate(uint32_t dt);

    // 판정
    void checkRunning(const WindowInputs& in);
    void onCurrentStopped(uint32_t now, SensorState sensor);
    void onNoCurrent(uint32_t now, SensorState sensor);
    void raiseFault(Cause c, uint32_t now);
    void warnStop(Cause c, uint32_t now, bool forgetPos);   // 경고만 내고 그 구동을 끝냄
    void overload(uint32_t now);
    void sensorFailure(uint32_t now);
    void handleSensor(const WindowInputs& in);
    void calFail(Cause c, uint32_t now);

    // 상태별 일
    void tickHoming(const WindowInputs& in);
    void tickMoving(const WindowInputs& in);
    void tickReverseWait(const WindowInputs& in);
    void tickCalibrating(const WindowInputs& in);
    void tickFault(const WindowInputs& in);

    void     useSettings(const WindowSettings& s);   // 저장값을 받고 빈 항목은 모델 기본값으로 채운다
    void     pushEvent(Cause c);
    cs_t     sensorPoint() const;
    uint32_t maxRunMs() const;
    int32_t  overloadMa(int8_t dir) const;
    int32_t  fixedLimitMa() const { return _model == Model::W300 ? FIXED_LIMIT_MA_300W : FIXED_LIMIT_MA_50W; }
    void     startUpPass(cs_t base) { _upPassActive = true; _upPassStart = runCs(); _upPassBase = base; }
    bool     limitEnabled() const { return _s.limitPct < PCT_MAX && limitPos() < maxPos(); }
    cs_t     runCs() const        { return (cs_t)(_runRaw / 1000); }
    cs_t     driftPos() const;    // 하강 흘러내림을 위치 단위(상승 기준)로 (2026-12-10)

    uint8_t        _index = 0;
    Model          _model = Model::W50;
    WindowSettings _raw = {};       // 받은 설정 (빈 항목 그대로)
    WindowSettings _s = {};         // 실제로 쓰는 설정 (빈 항목은 모델 기본값)
    bool           _defaults = false; // 기본값을 하나라도 쓰는 중

    WinState  _state = WinState::IDLE;
    PosState  _posState = PosState::UNKNOWN;
    cs_t      _pos = 0;
    int32_t   _acc = 0;

    // 목표
    Goal      _goal = Goal::NONE;
    cs_t      _target = 0;
    JobSource _goalSource = JobSource::ENCODER;
    bool      _pendingValid = false;
    Job       _pending = {};

    // 구동
    int8_t    _dir = 0;
    uint16_t  _duty = 0;
    bool      _waitRelay = false;
    uint32_t  _driveStartMs = 0;
    cs_t      _driveStartPos = 0;
    bool      _bottomGuess = false;  // 내리려는데 처음부터 전류가 없어 하한으로 본 것 (전류가 흐르면 지움)   // 구동을 시작한 위치 (전류가 한 번도 흐르지 않으면 여기로 되돌린다)
    int64_t   _runRaw = 0;          // 이번 구동에서 쌓인 100% 출력 환산 시간 (1000 = 1cs, 환산 없음)
    int8_t    _lastCutDir = 0;
    int8_t    _atLimit = 0;             // 내장 리밋에 닿아 선 쪽 (-1 하한, +1 상한, 0 아님)
    bool      _releasing = false;       // 이번 구동이 리밋에서 반대로 떠나는 구동인지
    bool      _resync = false;          // 올라가다 일찍 리밋에 닿아 끝점에서 다시 맞추고 목표로 가는 중 (2026-11-26)
    uint32_t  _lastCutMs = 0;
    uint32_t  _bootGuardMs = 0;
    uint32_t  _lastTickMs = 0;
    bool      _ticked = false;
    CurrentMonitor _mon;
    int32_t   _moveMax = 0;
    int32_t   _currentMa = 0;
    bool      _upPassActive = false;    // bottom이나 센서 지점에서 연속으로 올리는 중 (리밋 세 번째 겹)
    cs_t      _upPassStart = 0;
    cs_t      _upPassBase = 0;

    // 방향 전환 정지
    WinState  _resume = WinState::IDLE;
    int8_t    _resumeDir = 0;

    // 원점 잡기와 닫기
    HomePhase _hPhase = HomePhase::DOWN_TO_SENSOR;
    uint32_t  _phaseMs = 0;
    bool      _passedThisTick = false;

    // 위치 찾기
    bool      _findAllowed = false;
    bool      _finding = false;         // 지금 구동이 위치 찾기(내려가기와 되돌아가기)
    bool      _findDone = false;        // 있던 위치를 계산했음 (_findTarget)
    bool      _findResume = false;      // 비상정지 등으로 끊김: 이어서 할 것 (_findRun, _findTarget을 그대로 씀)
    bool      _findHold = false;        // 사용자가 찾는 중에 세움: 다음 이동 잡이나 비상정지 해제까지 스스로 하지 않음
    bool      _findWait = false;        // 안 돼서 _findNextMs까지 기다림
    uint32_t  _findNextMs = 0;
    cs_t      _findRun = 0;             // 끊기기 전까지 내려온 시간 (하강 시간 기준)
    cs_t      _findTarget = 0;

    // 고장
    Cause      _fault = Cause::NONE;
    FaultPhase _fPhase = FaultPhase::HOLD;
    int8_t     _backoffDir = 0;
    uint32_t   _clearMs = 0;
    bool       _everCleared = false;

    // 원점 센서
    // 입력이 on/off 하나라 ON이 들어오면 "있음", OFF인 채로 처음 하한에 닿으면 "없음"으로 정한다
    Known       _known = Known::UNDECIDED;
    bool        _sensorErrMode = false;   // 센서 이상으로 센서 없는 것처럼 동작 중
    bool        _sensorHistory = false;   // 이 창의 원점 센서 에러 기록이 있음
    SensorState _lastSensor = SensorState::UNKNOWN;

    // 이동 시간 측정
    CalStatus _cal = {};
    bool      _calSensor = false;
    bool      _calMark = false;           // 이번 단계에서 센서 전환을 봤는지
    cs_t      _calMarkRun = 0;
    cs_t      _calSum = 0;                // DOWN2: 앞 구간들에서 모터를 돌린 시간의 합
    cs_t      _calSeg = 0;                // DOWN2: 한 구간 길이 (하강 시간 ÷ (CAL_PAUSE_COUNT + 1))

    // 동작 로그 (2026-12-12)
    ActRing*  _acts = nullptr;
    Cut       _lastCut = Cut::NONE;
    bool      _jobOpen = false;           // 시도를 남겼고 아직 끝을 남기지 않음
    bool      _jobCal = false;
    uint32_t  _jobMs = 0;
    bool      _runNoted = false;          // 이번 구동의 중간 줄을 남김

    // 에러 이벤트
    Cause     _events[4] = {};
    uint8_t   _evCount = 0;
};
