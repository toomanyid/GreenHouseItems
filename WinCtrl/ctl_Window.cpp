#include "ctl_Window.h"
#include "Settings.h"

// ============================================================
//  설정에서 나오는 값
// ============================================================
cs_t Window::sensorPoint() const { return SettingsRules::sensorPoint(_s); }
cs_t Window::maxPos() const      { return _s.upTime; }
cs_t Window::limitPos() const    { return SettingsRules::limitPos(_s, _s.homeTime, _s.upTime); }

uint32_t Window::maxRunMs() const {
    if (_s.maxRunS > 0) return (uint32_t)_s.maxRunS * 1000;
    if (_s.upTime > 0) return (uint32_t)_s.upTime * 12;        // 상승 시간(cs) × 10ms × 1.2
    return 0;
}

// 0.3초 평균이 최대 운전 전류를 넘으면 과부하 (배율 없음, 스펙 6절 2026-11-22)
int32_t Window::overloadMa(int8_t dir) const {
    int32_t base = dir > 0 ? _s.iMaxUp : _s.iMaxDn;
    return base > 0 ? base : fixedLimitMa();
}

void Window::useSettings(const WindowSettings& s) {
    _raw = s;
    _s = s;
    _defaults = SettingsRules::fillModelDefaults(_s, _model);
}

// 빈 모터 정보는 모델 기본값으로 채우므로(useSettings) 범위만 맞으면 이동을 받는다 (스펙 8절)
bool Window::configured() const {
    if (_s.upTime <= 0 || _s.downTime <= 0) return false;
    if (_s.homeTime < 0 || _s.homeTime >= _s.upTime) return false;
    return maxRunMs() > 0;
}

// ============================================================
//  시작과 설정
// ============================================================
void Window::begin(uint8_t index, Model model, uint32_t now) {
    _index = index;
    _model = model;
    useSettings(_raw);              // 모델이 정해졌으므로 기본값을 다시 채운다
    _state = WinState::IDLE;
    _posState = PosState::UNKNOWN;
    _jobOpen = false;
    _lastCut = Cut::NONE;
    _bootGuardMs = now + REVERSE_WAIT_MS;     // 전원을 켠 뒤 첫 구동 전에도 1초를 기다린다
    _lastTickMs = now;
}

void Window::settingsChanged(const WindowSettings& s, bool timesChanged, bool calSaved) {
    useSettings(s);
    if (calSaved) {
        // 측정 직후에는 하한에 있으므로 닫힘으로 둔다
        _posState = PosState::CLOSED;
        _pos = 0;
        _cal.phase = CalPhase::NONE;
    } else if (timesChanged) {
        _posState = PosState::UNKNOWN;
        forgetFind();
    }
    if (_state == WinState::IDLE || _state == WinState::LIMIT) settleIdle();
}

// OFF인 채로 처음 하한에 닿음: 센서 "없음"으로 정한다 (스펙 10절)
void Window::decideAbsentAtBottom(uint32_t now) {
    (void)now;
    _known = Known::ABSENT;
    note(Act::SENSOR_KNOWN, 0);
    // 에러 기록이 있고 설정이 "자동"인데 센서가 없으면 다시 에러를 내고 없는 것처럼 동작한다
    if (_sensorHistory) {
        _sensorErrMode = true;
        pushEvent(Cause::HOME_SENSOR);
    }
}

// ============================================================
//  잡과 얼럿
// ============================================================
bool Window::submit(const Job& job) {
    if (_state == WinState::FAULT || _state == WinState::ESTOP) return false;
    if (_state == WinState::CALIBRATING) return false;

    if (job.type == JobType::CALIBRATE) {
        if (_state != WinState::IDLE && _state != WinState::LIMIT) return false;
        if (_s.limitPct < PCT_MAX) return false;                 // 리밋을 먼저 풀어야 함
    } else if (job.type == JobType::MOVE || job.type == JobType::CLOSE || job.type == JobType::HOME) {
        if (!configured()) return false;
    } else {
        return false;
    }
    _pending = job;
    _pendingValid = true;
    return true;
}

void Window::stop(uint32_t now) {
    _pendingValid = false;
    bool held = _findHold;
    // 사용자가 세웠으면 위치 찾기를 바로 다시 시작하지 않는다 (지그재그가 유일한 정지인 50W에서 세울 수 있게)
    forgetFind();
    if (_posState == PosState::UNKNOWN && _state != WinState::CALIBRATING && _state != WinState::FAULT
        && !(_state == WinState::REVERSE_WAIT && _resume == WinState::CALIBRATING)) _findHold = true;
    if (_findHold && !held) note(Act::FIND_HOLD);
    switch (_state) {
    case WinState::FAULT:
        if (_fPhase != FaultPhase::HOLD) { cut(now, Cut::USER); _fPhase = FaultPhase::HOLD; }
        return;
    case WinState::ESTOP:
        return;
    case WinState::CALIBRATING:
        calFail(Cause::NONE, now);
        return;
    case WinState::IDLE:
    case WinState::LIMIT:
        _goal = Goal::NONE;
        return;
    default:
        if (_state == WinState::REVERSE_WAIT && _resume == WinState::CALIBRATING) {
            calFail(Cause::NONE, now);
            return;
        }
        cut(now, Cut::USER);
        _goal = Goal::NONE;
        settleIdle();
        return;
    }
}

void Window::clearFault(uint32_t now) {
    if (_state != WinState::FAULT) return;
    note(Act::FAULT_CLEAR, (uint8_t)_fault);
    cut(now, Cut::OTHER);
    _fault = Cause::NONE;
    _fPhase = FaultPhase::HOLD;
    _clearMs = now;
    _everCleared = true;
    _findWait = false;
    settleIdle();
}

void Window::restoreFault(Cause c) {
    if (!isStopCause(c)) return;          // 경고는 다시 켤 때 표시만 한다 (스펙 11절, 2026-11-28)
    _state = WinState::FAULT;
    _fault = c;
    _fPhase = FaultPhase::HOLD;
    note(Act::FAULT_RESTORE, (uint8_t)c);
}

void Window::recheckSensor() {
    // 센서 판단을 처음으로 돌린다. 여전히 하한에서 OFF거나 위치 확인에서 어긋나면 다시 에러가 난다
    _sensorErrMode = false;
    _known = Known::UNDECIDED;
    _sensorHistory = true;
}

void Window::setEstop(bool on, uint32_t now) {
    if (on) {
        if (_state == WinState::ESTOP) return;
        _resync = false;
        if (_state == WinState::FAULT) {
            if (_fPhase != FaultPhase::HOLD) { cut(now, Cut::ESTOP); _fPhase = FaultPhase::HOLD; }
            return;
        }
        bool cal = _state == WinState::CALIBRATING
                || (_state == WinState::REVERSE_WAIT && _resume == WinState::CALIBRATING);
        if (_finding) {
            // 위치를 찾다 끊김: 내려온 만큼을 적어 두고 풀리면 이어서 한다. 끊은 뒤 흘러내림도 더한다
            if (!_findDone && _state == WinState::HOMING && _dir < 0 && !_waitRelay && _duty > 0)
                _findRun += runCs() + _s.driftDn;
            _finding = false;
            _findResume = true;
        }
        cut(now, Cut::ESTOP);
        _goal = Goal::NONE;
        _pendingValid = false;
        if (cal) {
            _cal.phase = CalPhase::FAILED;
            _cal.failCause = Cause::NONE;
            _posState = PosState::UNKNOWN;
        }
        _state = WinState::ESTOP;
    } else if (_state == WinState::ESTOP) {
        // 풀면 바로 동작한다: 위치를 모르거나 찾던 중이면 tickFind가, 알면 온도제어가 이어간다 (2026-12-12 사용자 결정)
        _findHold = false;
        _findWait = false;
        settleIdle();
    }
}

void Window::stopTemp(uint32_t now) {
    if (_pendingValid && _pending.source == JobSource::TEMP_CONTROL) _pendingValid = false;
    if (_finding || _goal == Goal::NONE || _goalSource != JobSource::TEMP_CONTROL || !isMovingState(_state)) return;
    cut(now, Cut::TEMP_LOST);
    _goal = Goal::NONE;
    settleIdle();
}

// ============================================================
//  한 주기
// ============================================================
WindowOutputs Window::tick(const WindowInputs& in) {
    uint32_t now = in.now;
    uint32_t dt = _ticked ? now - _lastTickMs : 0;
    _ticked = true;
    _lastTickMs = now;
    _currentMa = in.currentMa;
    _passedThisTick = false;

    // 1. 지난 주기의 출력으로 위치를 쌓는다
    accumulate(dt);

    // 2. MC가 붙었으면 소프트 스타트를 시작한다
    if (_dir != 0 && _waitRelay && in.relayReady) {
        _waitRelay = false;
        _driveStartMs = now;
        _driveStartPos = _pos;
        _mon.start();
        _runNoted = false;
        note(Act::DRIVE, (uint8_t)_state, _state == WinState::CALIBRATING ? (uint8_t)_cal.phase : (uint8_t)_hPhase,
             _dir < 0, _pos, pctNow(), _cal.pauses);
    }

    // 3. 원점 센서
    handleSensor(in);

    // 4. 구동 중 판정
    if (_dir != 0 && !_waitRelay) checkRunning(in);
    if (_dir != 0 && !_waitRelay && !_runNoted && now - _driveStartMs >= ACT_RUN_NOTE_MS) {
        _runNoted = true;
        note(Act::RUN, 0, 0, _dir < 0, _mon.average(), _pos, pctNow());
    }

    // 5. 다음 목표
    applyPending(now);
    tickFind(now);

    // 6. 현재 상태의 일
    switch (_state) {
    case WinState::IDLE:         break;
    case WinState::LIMIT:        break;
    case WinState::ESTOP:        break;
    case WinState::HOMING:       tickHoming(in); break;
    case WinState::MOVING:       tickMoving(in); break;
    case WinState::CLOSING:      break;   // 전류가 끊길 때까지 내린다 (onCurrentStopped)
    case WinState::REVERSE_WAIT: tickReverseWait(in); break;
    case WinState::CALIBRATING:  tickCalibrating(in); break;
    case WinState::FAULT:        tickFault(in); break;
    }

    // 7. 출력 (소프트 스타트: 0에서 100%까지 일정하게)
    if (_dir != 0 && !_waitRelay) {
        uint32_t r = now - _driveStartMs;
        _duty = r >= SOFT_START_MS ? DUTY_FULL : (uint16_t)(r * DUTY_FULL / SOFT_START_MS);
    } else {
        _duty = 0;
    }

    WindowOutputs out;
    out.dir = _waitRelay ? 0 : _dir;
    out.duty = _duty;
    out.wantRelay = _dir != 0
        || _state == WinState::REVERSE_WAIT
        || (_state == WinState::CALIBRATING && (_cal.phase == CalPhase::WAIT_1 || _cal.phase == CalPhase::WAIT_2
                                                || _cal.phase == CalPhase::WAIT_3 || _cal.phase == CalPhase::WAIT_4
                                                || _cal.phase == CalPhase::PAUSE))
        || (_state == WinState::FAULT && _fPhase != FaultPhase::HOLD);

    if (_s.homeSensAuto && in.sensor != _lastSensor) note(Act::SENSOR, (uint8_t)in.sensor);
    if (_jobOpen && !isMovingState(_state)) noteEnd(now);
    _lastSensor = in.sensor;
    return out;
}

// ============================================================
//  동작 로그 (2026-12-12). 읽기만 하고 동작은 바꾸지 않는다
// ============================================================
int32_t Window::pctOf(cs_t pos) const {
    return pos <= 0 ? 0 : SettingsRules::pctFromPos(pos, _s.homeTime, maxPos());
}

void Window::noteJob(const Job& j, Goal g, cs_t t, bool moving, uint32_t now) {
    if (!moving) _jobMs = now;
    _jobOpen = true;
    _jobCal = j.type == JobType::CALIBRATE;
    _lastCut = Cut::NONE;
    note(Act::JOB, (uint8_t)j.type, (uint8_t)j.source, moving, _pos, pctNow(), g == Goal::TARGET ? t : 0,
         g == Goal::TARGET ? pctOf(t) : 0);
}

void Window::noteJudge(Cause c, int32_t limitMa, uint32_t now) {
    note(Act::JUDGE, (uint8_t)c, 0, _dir < 0, _mon.average(), limitMa, (int32_t)(now - _driveStartMs), _pos, pctNow());
}

void Window::noteEnd(uint32_t now) {
    _jobOpen = false;
    if (_jobCal) {
        note(Act::CAL1, (uint8_t)_cal.phase, (uint8_t)_cal.failCause, _cal.outOfRange, _cal.upTime, _cal.downTime,
             _cal.iMaxUp, _cal.iMaxDn, _cal.iAvgUp, _cal.iAvgDn);
        note(Act::CAL2, 0, _cal.pauses, 0, _cal.upTime2, _cal.downStopRun, _cal.drift, _cal.sensorRun);
    }
    note(Act::END, (uint8_t)_state, (uint8_t)_lastCut, 0, _pos, pctNow(), (int32_t)((now - _jobMs) / 10));
}

// ============================================================
//  구동과 위치 계산
// ============================================================
void Window::startDrive(int8_t dir, uint32_t now) {
    (void)now;
    _dir = dir;
    _waitRelay = true;
    _releasing = _atLimit != 0 && dir == -_atLimit;   // 리밋에서 반대로 떠남
    _atLimit = 0;
    _runRaw = 0;
    _acc = 0;
    _upPassActive = false;
    _moveMax = 0;
    _mon.reset();
}

void Window::cut(uint32_t now, Cut why) {
    _lastCut = why;
    if (_dir != 0 && !_waitRelay) {
        _lastCutDir = _dir;
        _lastCutMs = now;
    }
    // 내려가다 끊으면 조금 더 흘러내린다 (2026-12-10 사용자 관찰: 올라갈 때는 거의 바로 선다).
    // 잰 흘러내림만큼 위치를 더 내린다. 하한에 닿아 끊긴 때는 부르는 쪽이 bottom(0)으로 고쳐 쓴다
    if (_dir < 0 && !_waitRelay && _duty > 0 && _posState == PosState::VALID && _state != WinState::CALIBRATING) {
        _pos -= driftPos();
        if (_pos < 0) _pos = 0;
    }
    if (_dir != 0) note(Act::CUT, (uint8_t)why, _waitRelay, _dir < 0, _waitRelay ? 0 : runCs(), _pos, pctNow(), _moveMax,
                        _mon.settledAvg());
    _dir = 0;
    _duty = 0;
    _waitRelay = false;
    _acc = 0;                 // 정지하면 acc를 비운다
    _upPassActive = false;
    _mon.reset();
}

cs_t Window::driftPos() const {
    if (_s.driftDn <= 0) return 0;
    if (_s.upTime > 0 && _s.downTime > 0) return (cs_t)((int64_t)_s.driftDn * _s.upTime / _s.downTime);
    return _s.driftDn;
}

void Window::accumulate(uint32_t dt) {
    if (_dir == 0 || _waitRelay || _duty == 0 || dt == 0) return;
    int64_t add = (int64_t)_duty * dt / 10;           // 전속 10ms = 1000 = 1cs
    _runRaw += add;
    if (_dir < 0 && _s.upTime > 0 && _s.downTime > 0) {
        add = add * _s.upTime / _s.downTime;           // 내려갈 때는 상승 기준으로 환산
    }
    _acc += (int32_t)add;
    while (_acc >= 1000) { _pos += _dir; _acc -= 1000; }
}

// ============================================================
//  목표로 움직이기 시작
// ============================================================
bool Window::needWait(int8_t dir, uint32_t now) const {
    if ((int32_t)(now - _bootGuardMs) < 0) return true;
    return _lastCutDir != 0 && _lastCutDir != dir && now - _lastCutMs < REVERSE_WAIT_MS;
}

void Window::goReverseWait(WinState resume, int8_t dir, uint32_t now) {
    if (_dir != 0) cut(now, Cut::REVERSE);
    _state = WinState::REVERSE_WAIT;
    _resume = resume;
    _resumeDir = dir;
}

void Window::startState(WinState st, int8_t dir, uint32_t now) {
    if (needWait(dir, now)) {
        goReverseWait(st, dir, now);
        return;
    }
    _state = st;
    startDrive(dir, now);
}

bool Window::needHoming() const {
    return _posState == PosState::UNKNOWN;      // 재원점 기동 횟수 규칙은 없앴다 (2026-11-22)
}

void Window::startHoming(uint32_t now) {
    _posState = PosState::UNKNOWN;
    _phaseMs = now;
    if (sensorActive()) {
        _hPhase = (_lastSensor == SensorState::PRESENT) ? HomePhase::EXTRA_DOWN : HomePhase::DOWN_TO_SENSOR;
    } else {
        _hPhase = HomePhase::NOSENSOR_DOWN;
    }
    startState(WinState::HOMING, -1, now);
}

// ============================================================
//  위치 찾기 (2026-12-12)
//  멈추는 것은 비상정지와 과전류뿐이다. 그 밖에 위치를 모르게 되면(전원을 켬, 무전류, 시간 초과, 측정 실패,
//  모터 시간 변경) 스스로 다시 찾고, 안 되면 FIND_RETRY_MS마다 다시 해 본다.
// ============================================================
void Window::tickFind(uint32_t now) {
    if (!_findAllowed || _findHold || _pendingValid) return;
    if (_state != WinState::IDLE && _state != WinState::LIMIT) return;
    if (_posState != PosState::UNKNOWN) {
        if (!_findResume) return;
        // 내려와서 위치는 알았고 되돌아가다 끊긴 것: 가던 곳으로 마저 간다
        _findResume = false;
        if (!_findDone) return;
        _finding = true;
        _goalSource = JobSource::ENCODER;
        _goal = Goal::TARGET;
        _target = _findTarget;
        note(Act::FIND, 2);
        _jobOpen = true; _jobCal = false; _jobMs = now; _lastCut = Cut::NONE;
        beginGoal(now);
        return;
    }
    if (!hasMotorTimes() || !configured()) return;
    if (_findWait && (int32_t)(now - _findNextMs) < 0) return;
    _findWait = false;
    if (!_findResume) { _findRun = 0; _findDone = false; }
    note(Act::FIND, _findResume ? 1 : 0, 0, 0, _findRun);
    _jobOpen = true; _jobCal = false; _jobMs = now; _lastCut = Cut::NONE;
    _findResume = false;
    _finding = true;
    _goalSource = JobSource::ENCODER;
    _goal = Goal::TARGET;
    _target = _findDone ? _findTarget : _s.homeTime;
    startHoming(now);
    // 처음부터 센서가 ON이면 센서 지점 아래: 홈으로. 내려오다 끊긴 것이면 내려온 만큼이 있다
    if (!_findDone && _hPhase == HomePhase::EXTRA_DOWN) {
        if (_findRun > 0) findAt(sensorPoint(), 0);
        else { _findTarget = _s.homeTime; _findDone = true; }
    }
}

void Window::findAt(cs_t base, cs_t run) {
    cs_t pos = base + (cs_t)((int64_t)(_findRun + run) * _s.upTime / _s.downTime);   // 하강 시간을 상승 기준 위치로
    cs_t calc = pos;
    if (pos > limitPos()) pos = limitPos();
    if (pos < _s.homeTime) pos = _s.homeTime;
    _findTarget = pos;
    _target = pos;
    _findDone = true;
    note(Act::FIND_AT, 0, 0, 0, _findRun + run, calc, pos, pctOf(pos));
}

void Window::beginGoal(uint32_t now) {
    switch (_goal) {
    case Goal::NONE:
        settleIdle();
        return;
    case Goal::CLOSE:
        if (_posState == PosState::CLOSED) { _goal = Goal::NONE; settleIdle(); return; }
        startState(WinState::CLOSING, -1, now);
        return;
    case Goal::TARGET:
        if (!configured()) { _goal = Goal::NONE; settleIdle(); return; }
        if (needHoming()) { startHoming(now); return; }
        if (_posState == PosState::CLOSED) {
            if (sensorActive()) {
                // bottom에서 올라가며 센서 지점을 잡고 그대로 목표로 간다
                _hPhase = HomePhase::UP;
                _phaseMs = now;
                startState(WinState::HOMING, +1, now);
            } else {
                // 센서 없음: bottom(0.0초)에서 올라간다. 원점 시간만큼 올라간 자리가 home
                _pos = 0;
                _acc = 0;
                _posState = PosState::VALID;
                startState(WinState::MOVING, +1, now);
                if (_state == WinState::MOVING) startUpPass(0);
            }
            return;
        }
        if (_target == _pos) { _goal = Goal::NONE; settleIdle(); return; }
        // 내릴 거리가 흘러내림보다 짧으면 움직이지 않는다 (끊기만 해도 그만큼 내려가므로)
        if (_target < _pos && _pos - _target < driftPos()) { _goal = Goal::NONE; settleIdle(); return; }
        startState(WinState::MOVING, _target > _pos ? 1 : -1, now);
        return;
    }
}

void Window::applyPending(uint32_t now) {
    if (!_pendingValid) return;
    Job j = _pending;
    _pendingValid = false;

    if (_state == WinState::FAULT || _state == WinState::ESTOP || _state == WinState::CALIBRATING) return;

    if (j.type == JobType::CALIBRATE && _state != WinState::IDLE && _state != WinState::LIMIT) return;
    forgetFind();                 // 새 목표가 위치 찾기를 대신한다 (모르면 원점부터 잡고 그 목표로 간다)
    if (j.type == JobType::CALIBRATE) {
        _cal = CalStatus();
        _cal.phase = CalPhase::DOWN_FIRST;
        _calSensor = sensorActive();
        _cal.sensorMode = _calSensor;
        _calMark = false;
        _posState = PosState::UNKNOWN;
        _goal = Goal::NONE;
        noteJob(j, Goal::NONE, 0, false, now);
        startState(WinState::CALIBRATING, -1, now);
        return;
    }

    Goal g = (j.type == JobType::CLOSE) ? Goal::CLOSE : Goal::TARGET;
    cs_t t = j.target;
    if (j.type == JobType::HOME) {
        _posState = PosState::UNKNOWN;
        t = _s.homeTime;
    }
    if (g == Goal::TARGET) {
        // 목표는 home 아래로 내려가지 않고(그 아래는 CLOSE), 받을 때 상한 리밋으로 자른다
        if (t < _s.homeTime) t = _s.homeTime;
        if (t > limitPos()) t = limitPos();
    }
    _goalSource = j.source;

    // 로그: 움직이는 중에 목표가 바뀐 것은 먼저, 서 있다가 출발하는 것은 정말 움직일 때만 남긴다
    // (온도제어는 움직일 것이 없는 목표를 매 분 다시 넣을 수 있다)
    bool moving = isMovingState(_state);
    if (moving && (g != _goal || (g == Goal::TARGET && t != _target))) noteJob(j, g, t, true, now);

    switch (_state) {
    case WinState::IDLE:
    case WinState::LIMIT:
        _goal = g;
        _target = t;
        beginGoal(now);
        if (isMovingState(_state)) noteJob(j, g, t, false, now);
        else if (j.source == JobSource::ENCODER) note(Act::JOB_NONE, 0, 0, 0, _pos, pctNow());
        break;

    case WinState::REVERSE_WAIT:
        // 정지가 끝나면 목표를 다시 보고 방향을 정한다
        _goal = g;
        _target = t;
        break;

    case WinState::MOVING:
        if (g == Goal::CLOSE) {
            _goal = Goal::CLOSE;
            if (_dir < 0) _state = WinState::CLOSING;
            else goReverseWait(WinState::CLOSING, -1, now);
        } else {
            _goal = Goal::TARGET;
            _target = t;
            int8_t nd = t > _pos ? 1 : (t < _pos ? -1 : 0);
            if (nd == 0) { cut(now, Cut::ARRIVED); _goal = Goal::NONE; settleIdle(); }
            else if (nd != _dir) goReverseWait(WinState::MOVING, nd, now);
            // 방향이 같으면 목표만 바꾼다
        }
        break;

    case WinState::HOMING:
        if (g == Goal::CLOSE) {
            _goal = Goal::CLOSE;
            if (_dir < 0) _state = WinState::CLOSING;
            else goReverseWait(WinState::CLOSING, -1, now);
        } else {
            _goal = Goal::TARGET;
            _target = t;
        }
        break;

    case WinState::CLOSING:
        if (g == Goal::CLOSE) break;
        _goal = Goal::TARGET;
        _target = t;
        if (_posState == PosState::VALID) {
            if (t < _pos) _state = WinState::MOVING;
            else if (t > _pos) goReverseWait(WinState::MOVING, +1, now);
            else { cut(now, Cut::ARRIVED); _goal = Goal::NONE; settleIdle(); }
        }
        // 위치를 모르면 닫힌 뒤 그 목표로 간다
        break;

    default:
        break;
    }
}

void Window::settleIdle() {
    _resync = false;
    _finding = false;
    bool atLimit = _posState == PosState::VALID && limitEnabled() && _pos >= limitPos();
    _state = atLimit ? WinState::LIMIT : WinState::IDLE;
}

// ============================================================
//  판정
// ============================================================
void Window::handleSensor(const WindowInputs& in) {
    SensorState s = in.sensor;
    // 입력이 ON이 되면 센서 "있음"으로 정한다
    if (_known == Known::UNDECIDED && _s.homeSensAuto && !_sensorErrMode && s == SensorState::PRESENT)
    {
        _known = Known::PRESENT;
        note(Act::SENSOR_KNOWN, 1);
    }
    if (!sensorActive()) return;
    if (s == SensorState::UNKNOWN) return;           // 전원 켠 직후 첫 판정 전
    // 올라가며 센서가 "없음"으로 바뀌는 순간: 센서 지점으로 고쳐 쓴다
    if (_lastSensor == SensorState::PRESENT && s == SensorState::ABSENT && _dir > 0 && !_waitRelay) {
        _passedThisTick = true;
        note(Act::PASS, 0, 0, 0, sensorPoint());
        if (_state != WinState::CALIBRATING) {
            _pos = sensorPoint();
            _acc = 0;
            _posState = PosState::VALID;
        }
        startUpPass(sensorPoint());
    }
    // 위치 확인: 센서 지점보다 5초 넘게 위에 있는데 ON
    if (_known == Known::PRESENT && _state != WinState::CALIBRATING && _posState == PosState::VALID
        && s == SensorState::PRESENT && _pos > sensorPoint() + POS_CHECK_MARGIN) {
        sensorFailure(in.now);
    }
}

void Window::sensorFailure(uint32_t now) {
    if (!sensorActive()) return;
    _sensorErrMode = true;            // 설정은 바꾸지 않고 센서 없는 것처럼 동작한다
    pushEvent(Cause::HOME_SENSOR);

    if (_state == WinState::CALIBRATING) {
        calFail(Cause::SENSOR, now);
        return;
    }
    // 원점을 잡던 중이면 하한 기준으로 다시 잡는다. 그 밖에는 하던 이동을 이어간다.
    if (_state == WinState::HOMING) {
        _hPhase = HomePhase::NOSENSOR_DOWN;
        if (_dir > 0) goReverseWait(WinState::HOMING, -1, now);
    } else if (_state == WinState::REVERSE_WAIT && _resume == WinState::HOMING) {
        _hPhase = HomePhase::NOSENSOR_DOWN;
        _resumeDir = -1;
    }
}

void Window::checkRunning(const WindowInputs& in) {
    uint32_t now = in.now;
    _mon.sample(in.currentMa);
    if (_mon.moveMax() > _moveMax) _moveMax = _mon.moveMax();

    bool cal = _state == WinState::CALIBRATING;
    bool backoff = _state == WinState::FAULT;
    if (_mon.everFlowed()) _bottomGuess = false;      // 전류가 흘렀으니 모터와 24V는 살아 있다

    if (in.driverFault) {
        noteJudge(Cause::DRIVER, 0, now);
        if (backoff) { cut(now, Cut::DRIVER); _fPhase = FaultPhase::HOLD; }
        else raiseFault(Cause::DRIVER, now);
        return;
    }
    if (!backoff && _mon.pastStartup() && _mon.windowFull()
        && _mon.average() > (cal ? fixedLimitMa() : overloadMa(_dir))) {
        noteJudge(Cause::OVERLOAD, cal ? fixedLimitMa() : overloadMa(_dir), now);
        overload(now);
        return;
    }
    // 리밋에서 떠나는 처음 LIMIT_RELEASE_MS는 전류가 낮아도 끊김, 무전류로 보지 않는다
    bool releasing = _releasing && now - _driveStartMs < LIMIT_RELEASE_MS;
    if (!releasing && _mon.pastStartup() && !_mon.everFlowed()) {
        onNoCurrent(now, in.sensor);
        return;
    }
    // 목표로 내려가는 중(MOVING 하강)에는 끊김을 보지 않는다. 부하가 가벼우면 하강 전류가 경계 아래로
    // 내려가 리밋 도달로 잘못 보기 때문 (2026-11-26). CLOSE, 원점 잡기, 측정의 하강은 하한을 끊김으로 찾으므로 그대로 본다
    bool downMove = _state == WinState::MOVING && _dir < 0;
    if (!releasing && !downMove && _mon.pastStartup() && _mon.stopped()) {
        onCurrentStopped(now, in.sensor);
        return;
    }
    uint32_t limit = cal ? CAL_TIMEOUT_MS : maxRunMs();
    if (limit == 0) limit = MAX_RUN_FALLBACK_MS;
    if (!backoff && now - _driveStartMs > limit) {
        noteJudge(Cause::TIMEOUT, 0, now);
        if (cal) calFail(Cause::TIMEOUT, now);
        else warnStop(Cause::TIMEOUT, now, true);     // 경고만. 위치를 모름으로 돌려 다음 이동 때 원점부터
    }
}

void Window::onNoCurrent(uint32_t now, SensorState sensor) {
    noteJudge(Cause::NO_CURRENT, NO_CURRENT_MA, now);
    if (_state == WinState::FAULT) { cut(now, Cut::NO_CURRENT); _fPhase = FaultPhase::HOLD; return; }

    if (_dir < 0) {
        // 측정의 첫 하강: 이미 하한에 있어 전류가 흐르지 않음
        if (_state == WinState::CALIBRATING && _cal.phase == CalPhase::DOWN_FIRST) {
            cut(now, Cut::END_STOP);
            _atLimit = -1;
            calAtBottom(sensor, now);
            return;
        }
        // 닫기나 원점 잡기에서 내려가려는데 처음부터 전류가 없음: 이미 하한으로 본다
        bool downward = _state == WinState::CLOSING || _state == WinState::HOMING;
        if (downward && (!sensorActive() || _known == Known::UNDECIDED || sensor == SensorState::PRESENT)) {
            _bottomGuess = true;
            onCurrentStopped(now, sensor);
            return;
        }
    }
    // 끊고 쉬며 내리다 쉬는 동안 bottom까지 흘러내렸으면 다시 출발해도 전류가 없다: bottom으로 본다
    if (_state == WinState::CALIBRATING && _cal.phase == CalPhase::DOWN2 && _dir < 0 && _cal.pauses > 0) {
        cut(now, Cut::END_STOP);
        _atLimit = -1;
        calFinish(0);
        return;
    }
    if (_state == WinState::CALIBRATING) { calFail(Cause::NO_CURRENT, now); return; }
    // 전류가 한 번도 흐르지 않았으면 모터가 돌지 않은 것: 쌓인 위치를 시작 자리로 되돌린다
    // 하한도 전류 없이 짐작한 것이면(모터 플러그 빠짐, 24V 없음) 위치를 믿을 수 없다: 모름으로
    if (_posState == PosState::VALID) _pos = _driveStartPos;
    // 위치를 찾다 되돌아가지 못함: 내려올 때 전류가 흘렀으면 계산한 위치를 두었다가 다음에 그리로 간다
    bool keepFind = _finding && _findDone && !_bottomGuess;
    warnStop(Cause::NO_CURRENT, now, _bottomGuess || _finding);
    _findResume = keepFind;
    _bottomGuess = false;          // 경고만. 위치는 그대로, 다음 이동을 받는다
}

void Window::onCurrentStopped(uint32_t now, SensorState sensor) {
    int8_t d = _dir;
    _atLimit = d;                       // 내장 리밋에 닿아 섰다 (다음에 반대로 떠날 때 LIMIT_RELEASE_MS)

    if (_state == WinState::FAULT) { cut(now, Cut::END_STOP); _fPhase = FaultPhase::HOLD; return; }

    if (_state == WinState::CALIBRATING) {
        // 끊김을 확인하는 동안(전속 기준 한 주기에 1cs) 쌓인 시간은 뺀다
        cs_t run = runCs() - _mon.lowRun();
        int32_t imax = _mon.settledMax();
        int32_t iavg = _mon.settledAvg();
        cut(now, Cut::END_STOP);
        switch (_cal.phase) {
        case CalPhase::DOWN_FIRST:
            calAtBottom(sensor, now);
            break;
        case CalPhase::UP:
            if (_calSensor && !_calMark) { calFail(Cause::SENSOR, now); return; }
            _cal.upTime = run;                                   // bottom → top
            _cal.sensorRun = _calSensor ? _calMarkRun : CS_EMPTY; // bottom → 센서 지점
            _cal.iMaxUp = imax * CAL_IMAX_RATE_X10 / 10;          // 잰 값 × 1.3을 저장할 값으로
            _cal.iAvgUp = iavg;
            _cal.phase = CalPhase::WAIT_2;
            break;
        case CalPhase::DOWN:
            _cal.downTime = run;                                 // top → bottom, 쉬지 않고
            _cal.iMaxDn = imax * CAL_IMAX_RATE_X10 / 10;
            _cal.iAvgDn = iavg;
            _cal.phase = CalPhase::WAIT_3;                       // 흘러내림을 재러 다시 top으로
            break;
        case CalPhase::UP2:
            _cal.upTime2 = run;
            _cal.phase = CalPhase::WAIT_4;
            break;
        case CalPhase::DOWN2:
            calFinish(run);
            break;
        default:
            break;
        }
        return;
    }

    // 위치 찾기: 하한까지 내려온 시간으로 있던 위치를 안다 (끊김을 확인한 50ms는 뺀다)
    if (_finding && !_findDone && d < 0 && _state == WinState::HOMING)
        findAt(0, _mon.everFlowed() ? runCs() - _mon.lowRun() : 0);

    cut(now, Cut::END_STOP);
    if (d < 0) {
        // 하한에서 전류가 끊김: 닫힘
        _posState = PosState::CLOSED;
        _pos = 0;
        if (sensorActive() && sensor != SensorState::PRESENT) {
            if (_known == Known::UNDECIDED) {
                decideAbsentAtBottom(now);     // OFF인 채로 처음 하한: 센서 없음으로 이어간다
            } else {
                sensorFailure(now);            // 센서가 있는 창이 닫혔는데 OFF
            }
        }
        if (_state == WinState::CLOSING) {
            if (_goal == Goal::CLOSE) { _goal = Goal::NONE; settleIdle(); }
            else beginGoal(now);       // 위치를 몰라 먼저 닫았던 목표
            return;
        }
        if (_state == WinState::HOMING) {
            if (_goal != Goal::TARGET) { settleIdle(); return; }
            if (_finding && _target <= 0) { _goal = Goal::NONE; settleIdle(); return; }   // home이 bottom이고 닫혀 있었음
            if (sensorActive()) {
                _hPhase = HomePhase::UP;
                goReverseWait(WinState::HOMING, +1, now);
            } else {
                // bottom에서 1초 쉬고 올라간다 (닫힘에서 목표로 가는 것과 같다)
                goReverseWait(WinState::MOVING, +1, now);
            }
            return;
        }
        // 그 밖의 하강 중 하한: 경고만 내고 닫힘에서 하던 목표로 간다 (2026-11-28)
        pushEvent(Cause::LIMIT_HIT);
        if (_goal == Goal::TARGET) beginGoal(now);
        else { _goal = Goal::NONE; settleIdle(); }
    } else {
        // 상한에서 전류가 끊김: top으로 고쳐 쓴다.
        // top 근처(LIMIT_NEAR_TOP_PCT 안)면 정상 도착, 그보다 아래면 위치가 어긋난 것이라 고장
        bool valid = _posState == PosState::VALID;
        cs_t calc = _pos;
        bool nearTop = valid && (int64_t)(maxPos() - _pos) * 100 <= (int64_t)maxPos() * LIMIT_NEAR_TOP_PCT;
        if (valid) _pos = maxPos();
        if (nearTop && (_state == WinState::MOVING || _state == WinState::HOMING)) {
            _goal = Goal::NONE;
            settleIdle();
            return;
        }
        // top보다 일찍 닿음: 고장으로 세우지 않고, 계산 위치에서 가까운 끝점에서 위치를 다시 맞춘 뒤
        // 목표로 간다. 자동 운전이 멈추지 않게 하려는 것이다. 몇 번이든 이렇게 한다 (2026-11-26)
        if (valid && _state == WinState::MOVING) {
            _resync = true;
            note(Act::RESYNC, (int64_t)calc * 2 >= (int64_t)maxPos(), 0, 0, calc, maxPos());
            if ((int64_t)calc * 2 >= (int64_t)maxPos()) {
                beginGoal(now);                         // top 쪽: 지금 top에 있다고 보고 목표로 (내려감)
            } else {
                _posState = PosState::UNKNOWN;          // bottom 쪽: 내려가 원점을 다시 잡고 목표로
                goReverseWait(WinState::MOVING, -1, now);
            }
            return;
        }
        // 위치를 모르는 채 올라가다 닿음(센서로 원점 잡기 중 등): 경고만 내고 top으로 잡은 뒤 목표로 (2026-11-28)
        _pos = maxPos();
        _acc = 0;
        _posState = PosState::VALID;
        pushEvent(Cause::LIMIT_HIT);
        if (_goal == Goal::TARGET) beginGoal(now);
        else { _goal = Goal::NONE; settleIdle(); }
    }
}

// 과전류가 아닌 이상: 그 한 번의 구동만 끝내고 경고를 낸다. 창은 다음 이동을 받는다 (스펙 6절, 2026-11-28)
void Window::warnStop(Cause c, uint32_t now, bool forgetPos) {
    cut(now, c == Cause::TIMEOUT ? Cut::TIMEOUT : Cut::NO_CURRENT);
    if (forgetPos) _posState = PosState::UNKNOWN;
    _goal = Goal::NONE;
    _pendingValid = false;
    settleIdle();
    _findResume = false;
    _findWait = true;                  // 바로 되풀이하지 않고 조금 뒤 다시 찾는다
    _findNextMs = now + FIND_RETRY_MS;
    if (_posState == PosState::UNKNOWN && _findAllowed && hasMotorTimes()) note(Act::FIND_WAIT);
    pushEvent(c);
}

// 측정의 첫 하강에서 하한에 닿음: 센서 판단 뒤 1초 정지
void Window::calAtBottom(SensorState sensor, uint32_t now) {
    if (_calSensor && sensor != SensorState::PRESENT && _known == Known::UNDECIDED) {
        decideAbsentAtBottom(now);
        _calSensor = false;            // 센서 없는 측정으로 이어간다
        _cal.sensorMode = false;
    }
    _cal.phase = CalPhase::WAIT_1;
}

// 끊고 쉬며 내린 하강이 bottom에 닿음. 끊을 때마다 흘러내린 만큼 모터를 덜 돌렸으므로
// 한 번 설 때 흘러내림 = (쉬지 않고 내린 하강 시간 − 모터를 돌린 시간 합) ÷ 끊은 횟수 (2026-12-10)
void Window::calFinish(cs_t lastRun) {
    _cal.downStopRun = _calSum + lastRun;
    _cal.drift = _cal.pauses ? (_cal.downTime - _cal.downStopRun) / (cs_t)_cal.pauses : 0;
    _posState = PosState::CLOSED;
    _pos = 0;
    _cal.outOfRange = !SettingsRules::calInRange(_cal);
    _cal.phase = _cal.outOfRange ? CalPhase::FAILED : CalPhase::DONE;
    _state = WinState::IDLE;
}

void Window::raiseFault(Cause c, uint32_t now) {
    if (_state == WinState::CALIBRATING
        || (_state == WinState::REVERSE_WAIT && _resume == WinState::CALIBRATING)) {
        _cal.phase = CalPhase::FAILED;
        _cal.failCause = c;
        _posState = PosState::UNKNOWN;
    }
    cut(now, c == Cause::DRIVER ? Cut::DRIVER : Cut::OVERLOAD);
    // 해제 후 바로 다시 고장 나면 위치를 "모름"으로 돌린다
    if (_everCleared && now - _clearMs < REFAULT_WINDOW_MS) _posState = PosState::UNKNOWN;
    _resync = false;
    forgetFind();
    _state = WinState::FAULT;
    _fault = c;
    _fPhase = FaultPhase::HOLD;
    _goal = Goal::NONE;
    _pendingValid = false;
    pushEvent(c);
}

void Window::overload(uint32_t now) {
    int8_t d = _dir;
    raiseFault(Cause::OVERLOAD, now);
    // 끊고, 1초 뒤 반대로 1.5초 되돌린 다음 FAULT
    _fPhase = FaultPhase::BACKOFF_WAIT;
    _backoffDir = (int8_t)-d;
}

void Window::calFail(Cause c, uint32_t now) {
    cut(now, c == Cause::NONE ? Cut::USER : (c == Cause::TIMEOUT ? Cut::TIMEOUT
             : (c == Cause::NO_CURRENT ? Cut::NO_CURRENT : (c == Cause::SENSOR ? Cut::SENSOR : Cut::OTHER))));
    _cal.phase = CalPhase::FAILED;
    _cal.failCause = c;
    _posState = PosState::UNKNOWN;
    _goal = Goal::NONE;
    _state = WinState::IDLE;
}

// ============================================================
//  상태별 일
// ============================================================
void Window::tickHoming(const WindowInputs& in) {
    uint32_t now = in.now;
    switch (_hPhase) {
    case HomePhase::DOWN_TO_SENSOR:
        if (!_waitRelay && _dir < 0 && in.sensor == SensorState::PRESENT) {
            if (_finding && !_findDone) findAt(sensorPoint(), runCs());
            _hPhase = HomePhase::EXTRA_DOWN;
            _phaseMs = now;
        }
        break;
    case HomePhase::EXTRA_DOWN:
        if (_waitRelay || _dir == 0) { _phaseMs = now; break; }
        if (now - _phaseMs >= HOME_EXTRA_DOWN_MS) {
            _hPhase = HomePhase::UP;
            goReverseWait(WinState::HOMING, +1, now);
        }
        break;
    case HomePhase::UP: {
        if (_passedThisTick) {
            // 목표가 센서 지점보다 위면 멈추지 않고 계속 간다. 아래면 끊고 1초 정지 후 내려간다.
            if (_goal == Goal::TARGET && _target > _pos) {
                _state = WinState::MOVING;
            } else {
                goReverseWait(WinState::MOVING, -1, now);
            }
            break;
        }
        if (_waitRelay || _dir == 0) break;
        // bottom에서 센서 지점까지 + 여유 안에 전환이 없으면 센서 이상
        uint32_t limitMs = (uint32_t)sensorPoint() * 10 * 2 + 2 * HOME_EXTRA_DOWN_MS + 5000;
        if (now - _driveStartMs > limitMs) {
            // 센서를 못 찾음: 경고를 내고 센서 없는 방식으로 bottom에서 원점을 잡아 이어간다 (2026-11-28)
            if (sensorActive()) sensorFailure(now);
            else { _hPhase = HomePhase::NOSENSOR_DOWN; goReverseWait(WinState::HOMING, -1, now); }
        }
        break;
    }
    case HomePhase::NOSENSOR_DOWN:
        break;     // 하한에서 전류가 끊기면 onCurrentStopped가 이어간다
    }
}

void Window::tickMoving(const WindowInputs& in) {
    uint32_t now = in.now;
    if (_dir > 0 && !_waitRelay) {
        // 상한 리밋: 현재 위치가 리밋에 닿으면 끊는다
        bool hit = limitEnabled() && _pos >= limitPos();
        // bottom이나 센서 지점에서 연속으로 올린 시간이 리밋 위치를 넘으면 끊는다
        if (!hit && _upPassActive && limitEnabled()
            && runCs() - _upPassStart > limitPos() - _upPassBase + LIMIT_BACKUP_MARGIN) {
            hit = true;
        }
        if (hit) {
            cut(now, Cut::LIMIT);
            _goal = Goal::NONE;
            _finding = false;
            _state = WinState::LIMIT;
            return;
        }
    }
    if (_dir == 0) return;
    // 내려갈 때는 흘러내림만큼 먼저 끊어 목표에 서게 한다 (2026-12-10)
    bool arrived = (_dir > 0 && _pos >= _target) || (_dir < 0 && !_waitRelay && _pos - driftPos() <= _target);
    if (arrived) {
        cut(now, Cut::ARRIVED);
        _goal = Goal::NONE;
        settleIdle();
    }
}

void Window::tickReverseWait(const WindowInputs& in) {
    uint32_t now = in.now;
    if (now - _lastCutMs < REVERSE_WAIT_MS) return;
    if ((int32_t)(now - _bootGuardMs) < 0) return;

    if (_resume == WinState::CALIBRATING) {
        _state = WinState::CALIBRATING;
        startDrive(_resumeDir, now);
    } else if (_resume == WinState::HOMING && _goal == Goal::TARGET) {
        _state = WinState::HOMING;
        _phaseMs = now;
        startDrive(_resumeDir, now);
    } else {
        beginGoal(now);
    }
}

void Window::tickCalibrating(const WindowInputs& in) {
    uint32_t now = in.now;
    _cal.currentMa = in.currentMa;
    switch (_cal.phase) {
    case CalPhase::DOWN_FIRST:
        _cal.elapsed = runCs();
        break;
    case CalPhase::UP:
        _cal.elapsed = runCs();
        if (_calSensor && !_calMark && _passedThisTick) {
            _calMark = true;
            _calMarkRun = runCs();
        }
        break;
    case CalPhase::DOWN:
        _cal.elapsed = runCs();
        if (_calSensor && !_calMark && !_waitRelay
            && _lastSensor == SensorState::ABSENT && in.sensor == SensorState::PRESENT) {
            _calMark = true;
            _calMarkRun = runCs();
        }
        break;
    case CalPhase::WAIT_1:
        _cal.elapsed = 0;
        if (now - _lastCutMs >= REVERSE_WAIT_MS) {
            _cal.phase = CalPhase::UP;
            _calMark = false;
            startDrive(+1, now);
        }
        break;
    case CalPhase::WAIT_2:
        _cal.elapsed = 0;
        if (now - _lastCutMs >= REVERSE_WAIT_MS) {
            _cal.phase = CalPhase::DOWN;
            _calMark = false;
            startDrive(-1, now);
        }
        break;
    case CalPhase::WAIT_3:
        _cal.elapsed = 0;
        if (now - _lastCutMs >= REVERSE_WAIT_MS) {
            _cal.phase = CalPhase::UP2;
            startDrive(+1, now);
        }
        break;
    case CalPhase::UP2:
        _cal.elapsed = runCs();
        break;
    case CalPhase::WAIT_4:
        _cal.elapsed = 0;
        if (now - _lastCutMs >= REVERSE_WAIT_MS) {
            _cal.phase = CalPhase::DOWN2;
            _cal.pauses = 0;
            _calSum = 0;
            _calSeg = _cal.downTime / (CAL_PAUSE_COUNT + 1);
            startDrive(-1, now);
        }
        break;
    case CalPhase::DOWN2:
        _cal.elapsed = _calSum + runCs();
        // 구간 끝: 끊고 쉰다. 마지막 구간은 bottom(전류 끊김)까지 간다
        if (_cal.pauses < CAL_PAUSE_COUNT && _dir < 0 && !_waitRelay && runCs() >= _calSeg) {
            _calSum += runCs();
            cut(now, Cut::CAL_PAUSE);
            _cal.pauses++;
            _cal.phase = CalPhase::PAUSE;
        }
        break;
    case CalPhase::PAUSE:
        _cal.elapsed = _calSum;
        if (now - _lastCutMs >= CAL_PAUSE_MS) {
            _cal.phase = CalPhase::DOWN2;
            startDrive(-1, now);              // 같은 방향이라 방향 전환 정지는 없다
        }
        break;
    default:
        break;
    }
}

void Window::tickFault(const WindowInputs& in) {
    uint32_t now = in.now;
    switch (_fPhase) {
    case FaultPhase::BACKOFF_WAIT:
        if (now - _lastCutMs >= REVERSE_WAIT_MS) {
            _fPhase = FaultPhase::BACKOFF_RUN;
            startDrive(_backoffDir, now);
        }
        break;
    case FaultPhase::BACKOFF_RUN:
        if (!_waitRelay && _dir != 0 && now - _driveStartMs >= OVERLOAD_BACKOFF_MS) {
            cut(now, Cut::BACKOFF);
            _fPhase = FaultPhase::HOLD;
        }
        break;
    case FaultPhase::HOLD:
        break;
    }
}

// ============================================================
//  상태 복사본과 이벤트
// ============================================================
void Window::fillStatus(WindowStatus& st) const {
    st.state = _state;
    st.posState = _posState;
    st.pos = _pos;
    st.target = (_goal == Goal::TARGET) ? _target : -1;
    st.dir = _waitRelay ? 0 : _dir;
    st.nextDir = (_state == WinState::REVERSE_WAIT) ? _resumeDir : (_waitRelay ? _dir : 0);
    st.fault = _fault;
    st.configured = configured();
    st.defaults = _defaults;
    st.sensorFound = _known == Known::PRESENT;
    st.sensorAbsent = _known == Known::ABSENT;
    st.sensorActive = sensorActive();
    st.sensorError = _sensorErrMode && _s.homeSensAuto;
    st.resync = _resync && isMovingState(_state);
    st.sensor = _lastSensor;
    st.home = _s.homeTime;
    st.maxPos = maxPos();
    st.limit = limitPos();
    st.currentMa = _currentMa;
    st.moveMaxMa = _moveMax;
    st.overloadUpMa = overloadMa(+1);
    st.overloadDnMa = overloadMa(-1);
    st.cal = _cal;
}

void Window::pushEvent(Cause c) {
    if (_evCount < sizeof(_events) / sizeof(_events[0])) _events[_evCount++] = c;
}

bool Window::popEvent(Cause& c) {
    if (_evCount == 0) return false;
    c = _events[0];
    for (uint8_t i = 1; i < _evCount; i++) _events[i - 1] = _events[i];
    _evCount--;
    return true;
}
