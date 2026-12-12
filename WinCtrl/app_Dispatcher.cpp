#include "app_Dispatcher.h"
#include "app_TempConv.h"
#include "Clock.h"

void Dispatcher::begin(Model model, const Settings& s, uint32_t now) {
    _model = model;
    _s = s;
    _startMs = now;
    _bootDone = false;
    _acts.setNow(now);
    _logEstop = false;
    _logMc = _logFlags = 0;
    _logStage = VtStage::NONE;
    _logAm = _logPm = VENT_WAIT;
    _logHold = false;
    for (uint8_t i = 0; i < 2; i++) {
        _w[i].setActs(&_acts);
        _w[i].setSettings(s.win[i]);
        _w[i].begin(i, model, now);
    }
    _relay.begin(now);
    {
        float beta, gamma;
        TempClimate::normal(0, beta, gamma);      // 시계를 알면 그달 값으로 바꾼다
        _temp.begin(TmParams(), TrParams(), beta, gamma);
        _temp.setSetpoint(s.temp.setT);
        _temp.setSunShift(s.vt.riseMin, s.vt.setMin);
        _regSet = s.temp.setT;
        _month = 0;
    }
    _vt.reset();
    _varOn = false;
    _estop.set(false);
    _tempSum = 0;
    _tempN = 0;
    _relayRestart = false;
    _modeKnown = false;
    _wasFinding = false;
}

void Dispatcher::pushEvent(uint8_t window, Cause c) {
    ErrorEvent& e = _events[_eventCount % EVENT_RING_SIZE];
    e.window = window;
    e.cause = c;
    _eventCount++;
}

// 전원 켤 때: 온도 센서 2초, MC 자가 점검 (MC 없음 설정이면 하지 않음).
// 원점 센서 유무는 창이 스스로 정한다 (ON이 들어오거나 OFF인 채로 처음 하한에 닿을 때)
void Dispatcher::bootStep(const ControlInputs& in) {
    uint32_t elapsed = in.now - _startMs;
    if (elapsed < TEMP_DETECT_MS) {
        _tempSum += in.tempUa;
        _tempN++;
    }
    if (elapsed >= TEMP_DETECT_MS && (!_s.relayUse || _relay.selfTestDone())) {
        int32_t avg = _tempN ? (int32_t)(_tempSum / _tempN) : 0;
        _tempFound = _s.temp.sensorAuto && avg >= TEMP_PRESENT_UA;
        _tempValid = _tempFound;
        _bootDone = true;
        note(Act::BOOT, _tempFound, 0, 0, avg, in.estopMv, in.relayMv);
        // 쓰기로 한 센서가 없음: 경고한다. 나중에 들어오면 step()이 다시 쓴다 (2026-12-12)
        if (_s.temp.sensorAuto && !_tempFound) pushEvent(0, Cause::TEMP_LOST);
        _tempBadSince = in.now;
    }
}

void Dispatcher::alert(const Alert& a, uint32_t now) {
    _acts.setNow(now);
    switch (a.type) {
    case AlertType::STOP_ALL:
        _w[0].stop(now);
        _w[1].stop(now);
        break;
    case AlertType::CLEAR_FAULT:
        for (uint8_t i = 0; i < 2; i++) {
            if (a.window == 0xFF || a.window == i) _w[i].clearFault(now);
        }
        break;
    case AlertType::RECHECK_SENSOR:
        if (a.window < 2) _w[a.window].recheckSensor();
        break;
    case AlertType::RESTORE_FAULT:
        if (a.window < 2) _w[a.window].restoreFault(a.cause);
        break;
    case AlertType::SENSOR_HISTORY:
        if (a.window < 2) _w[a.window].setSensorHistory();
        break;
    case AlertType::MENU_ENTER:
        _menu = true;
        break;
    case AlertType::MENU_EXIT:
        _menu = false;
        break;
    case AlertType::MODE_MANUAL:
        _manual = true;
        _var = false;
        break;
    case AlertType::MODE_AUTO:
        _manual = false;
        _var = false;
        break;
    case AlertType::MODE_VAR:
        _manual = false;
        if (!_var) _vt.reset();     // 이미 지난 환기 시각은 건너뛰고 시작
        _var = true;
        break;
    }
    if (a.type == AlertType::MODE_MANUAL || a.type == AlertType::MODE_AUTO || a.type == AlertType::MODE_VAR) _modeKnown = true;
    if (!_var) { _vt.reset(); _varOn = false; }   // 변온관리에서 나가면 하던 환기는 버린다 (창은 그대로)
}

bool Dispatcher::submit(const Job& j) {
    if (_w[j.window].submit(j)) return true;
    _acts.add(Act::REJECT, j.window, (uint8_t)j.type, (uint8_t)j.source, (uint8_t)_w[j.window].state());
    return false;
}

bool Dispatcher::job(const Job& j, uint32_t now) {
    _acts.setNow(now);
    if (!_bootDone || j.window > JOB_BOTH) return false;
    if (j.type == JobType::SETTINGS_CHANGED) return false;
    if (j.window != JOB_BOTH) return submit(j);

    // 위치 동기: 같은 주기에 두 창 모두에 넣는다. 목표가 -1이면 CLOSE
    bool any = false;
    for (uint8_t i = 0; i < 2; i++) {
        if (!((j.bothMask >> i) & 1)) continue;
        Job one = j;
        one.window = i;
        cs_t t = i == 0 ? j.target : j.target2;
        if (t < 0) { one.type = JobType::CLOSE; one.target = 0; }
        else       { one.type = JobType::MOVE;  one.target = t; }
        if (submit(one)) any = true;
    }
    return any;
}

void Dispatcher::settingsChanged(const Settings& s, uint8_t timesMask, uint8_t calMask) {
    bool wasAuto = _s.temp.sensorAuto;
    if (s.relayUse && !_s.relayUse) _relayRestart = true;
    _s = s;
    for (uint8_t i = 0; i < 2; i++) {
        _w[i].settingsChanged(s.win[i], (timesMask >> i) & 1, (calMask >> i) & 1);
    }
    // 목표는 step()이 정해 넣는다. 바뀌면 바로 판단 (설정 온도 2026-11-26, 변온관리 단계 2026-12-06)
    _temp.setSunShift(s.vt.riseMin, s.vt.setMin);
    if (!s.temp.sensorAuto) _tempFound = false;
    else if (!wasAuto && _bootDone) {
        // 끔에서 자동으로: 지금 읽는 전류로 바로 판단한다 (2026-11-28)
        _tempFound = _lastTempUa >= TEMP_PRESENT_UA;
        _tempValid = _tempFound;
        _tempBadPending = false;
    }
}

ControlOutputs Dispatcher::step(const ControlInputs& in) {
    uint32_t now = in.now;
    _nowMs = now;
    _acts.setNow(now);
    ControlOutputs out = {};

    if (!_bootDone) bootStep(in);
    _lastTempUa = in.tempUa;
    _lastRelayMv = in.relayMv;
    _lastEstopMv = in.estopMv;
    if (_relayRestart) { _relayRestart = false; _relay.begin(now); }

    // 비상정지: 버튼 뒤 전압이 없음. 눌림은 바로 받고, 풀림은 1초 동안 이어져야 받는다 (2026-12-12 사용자 결정)
    bool pressed = _estop.update(in.estopMv < ESTOP_OK_MV, now, _estop.value() ? ESTOP_RELEASE_MS : ESTOP_DEBOUNCE_MS);
    if (pressed != _logEstop) { _logEstop = pressed; note(Act::ESTOP, pressed, 0, 0, in.estopMv); }
    bool wasEstop = _w[0].state() == WinState::ESTOP || _w[1].state() == WinState::ESTOP;
    for (uint8_t i = 0; i < 2; i++) {
        _w[i].setEstop(pressed, now);
        _w[i].allowFind(_bootDone && _modeKnown && !_menu);    // 메뉴에서는 측정을 할 수 있게 기다린다
    }
    if (wasEstop && !pressed) _temp.decideNow();               // 풀면 1분을 기다리지 않고 판단

    // 창 2개의 상태 흐름. MC가 없으면 MC를 기다리지 않고 바로 구동한다
    bool ready = !_s.relayUse || _relay.ready();
    WindowOutputs wo[2];
    for (uint8_t i = 0; i < 2; i++) {
        WindowInputs wi;
        wi.now = now;
        wi.currentMa = in.currentMa[i];
        wi.driverFault = in.driverFault[i];
        wi.sensor = in.sensor[i];
        wi.relayReady = ready;
        wo[i] = _w[i].tick(wi);
    }

    // 주 차단 MC: 두 창이 모두 멈추면 10초 뒤에 뗀다. 비상정지나 고장이면 바로 뗀다.
    // MC 없음 설정이면 FET를 켜지 않고 MC 뒤 전압도 보지 않는다 (2026-11-28)
    if (_s.relayUse) {
        bool want = (wo[0].wantRelay || wo[1].wantRelay) && _relay.selfTestDone();
        bool holdOk = !pressed && _w[0].state() != WinState::FAULT && _w[1].state() != WinState::FAULT;
        _relay.tick(now, in.relayMv, want, holdOk);
        if (_relay.takeWarning()) pushEvent(0, Cause::RELAY);   // 경고만. 시도할 때마다 기록에 넣는다
        out.fetA = _relay.fetA();
        out.fetB = _relay.fetB();
        ready = ready && _relay.ready();
    }
    _lastRelayOn = out.fetA && out.fetB;
    uint8_t mc = !_lastRelayOn ? 0 : (_relay.ready() ? 2 : 1);
    if (mc != _logMc) { _logMc = mc; note(Act::MC, mc, 0, 0, in.relayMv); }
    for (uint8_t i = 0; i < 2; i++) {
        bool run = ready && wo[i].dir != 0;
        out.dir[i] = run ? wo[i].dir : 0;
        out.duty[i] = run ? wo[i].duty : 0;
    }

    // 창에서 생긴 에러를 에러 저장으로
    for (uint8_t i = 0; i < 2; i++) {
        Cause c;
        while (_w[i].popEvent(c)) pushEvent((uint8_t)(i + 1), c);
    }

    // 온도 센서. 켤 때 없던 센서도 정상 전류가 이어지면 그때부터 쓴다
    if (_bootDone && !_tempFound && _s.temp.sensorAuto) {
        bool ok = in.tempUa >= TEMP_PRESENT_UA && in.tempUa <= TEMP_OVER_UA;
        if (!ok) _tempBadSince = now;
        else if (now - _tempBadSince >= TEMP_LOSS_MS) {
            _tempFound = true;
            _tempBadPending = false;
            _tempValid = false;          // 아래에서 값을 읽으며 돌아온 것으로 남긴다
        }
    }
    if (_bootDone && _tempFound) {
        bool lost = in.tempUa < TEMP_PRESENT_UA;
        bool over = in.tempUa > TEMP_OVER_UA;
        if (lost || over) {
            if (!_tempBadPending) { _tempBadPending = true; _tempBadSince = now; }
            if (_tempValid && now - _tempBadSince >= TEMP_LOSS_MS) {
                _tempValid = false;
                note(Act::TEMP_SENS, over, 0, 0, in.tempUa, _tempValue);
                for (uint8_t i = 0; i < 2; i++) _w[i].stopTemp(now);   // 그 자리에 멈춤 (2026-12-12 사용자 결정)
                pushEvent(0, over ? Cause::TEMP_BAD : Cause::TEMP_LOST);
            }
        } else {
            _tempBadPending = false;
            _tempValue = TempConv::toTemp(in.tempUa, _s.temp);
            if (!_tempValid) note(Act::TEMP_SENS, 2, 0, 0, in.tempUa, _tempValue);
            _tempValid = true;
        }

        // 시계를 처음 알거나 달이 바뀌면 그달 평년값 (외기 처음 값, 일교차)
        if (in.clockS) {
            uint8_t m = Clock::fromSeconds(in.clockS).month;
            if (m != _month) {
                float beta, gamma;
                TempClimate::normal(m, beta, gamma);
                _temp.setClimate(beta, gamma);
                _month = m;
            }
        }
        TempRegulator::WinView v[2];
        VarTemp::WinView vv[2];
        for (uint8_t i = 0; i < 2; i++) {
            WinState st = _w[i].state();
            v[i].eligible = _s.win[i].link && _w[i].configured() && st != WinState::FAULT
                         && st != WinState::ESTOP && st != WinState::CALIBRATING;
            v[i].posState = _w[i].posState();
            v[i].pos = _w[i].pos();
            v[i].home = _w[i].home();
            v[i].limit = _w[i].limitPos();
            vv[i].eligible = v[i].eligible;
            vv[i].moving = isMovingState(st);
            vv[i].posState = v[i].posState;
            vv[i].pos = v[i].pos;
            vv[i].home = v[i].home;
            vv[i].limit = v[i].limit;
        }
        // 위치를 찾고 되돌아가는 동안은 판단과 환기를 시작하지 않고, 끝나면 바로 판단한다 (2026-12-12)
        bool finding = false;
        for (uint8_t i = 0; i < 2; i++) if (_s.win[i].link && _w[i].finding()) finding = true;
        if (_wasFinding && !finding) _temp.decideNow();
        _wasFinding = finding;
        // 변온관리: 단계에 따라 목표를 정하고, 환기는 직접 창을 연다. 시계가 없으면 자동처럼 설정 온도로
        _varOn = _var && in.clockS;
        bool pauseVar = false;
        if (_varOn) {
            _vo = _vt.tick(now, in.clockS, _tempValid, _tempValue, _menu || finding, _s.vt, vv);
            // 온도를 모르면 환기를 닫는 잡도 넣지 않는다: 그 자리에 둔다
            for (uint8_t k = 0; _tempValid && k < _vo.nJobs; k++) submit(_vo.jobs[k]);
            pauseVar = _vo.pauseReg;
        }
        noteVar();
        int16_t want = _varOn ? _vo.setT : _s.temp.setT;
        if (want != _regSet) {
            if (!_varOn) note(Act::TARGET, 0, 0, 0, _regSet, want);
            _regSet = want;
            _temp.setSetpoint(want);
            _temp.decideNow();                     // 목표가 바뀌면 바로 판단
        }
        Job jobs[2];
        uint8_t n = _temp.tick(now, in.clockS, _tempValid, _tempValue, _menu || _manual || pauseVar || finding, v, jobs);
        noteDecide(jobs, n);
        for (uint8_t k = 0; k < n; k++) submit(jobs[k]);
    }
    return out;
}

// 온도 판단은 창을 움직일 때만 남긴다 (움직이지 않은 1분 판단은 30초 기록에 있다)
void Dispatcher::noteDecide(const Job* jobs, uint8_t n) {
    const TempRec& r = _temp.lastRec();
    uint8_t f = r.flags & 14;                    // 단순 규칙, 한 창, 밤
    if (f != _logFlags) { note(Act::TFLAGS, f, _logFlags); _logFlags = f; }
    if (!n) return;
    uint8_t move = 0, close = 0;
    for (uint8_t k = 0; k < n; k++) (jobs[k].type == JobType::CLOSE ? close : move) |= (uint8_t)(1 << jobs[k].window);
    _acts.add(Act::DECIDE, ACT_NO_WIN, r.flags, move, close, (int32_t)(r.Tm * 100), r.setT, r.q, r.uCmd,
              (int32_t)(r.uAvg * 1000), r.b);
}

void Dispatcher::noteVar() {
    if (!_varOn) {
        _logStage = VtStage::NONE;
        _logAm = _logPm = VENT_WAIT;
        _logHold = false;
        return;
    }
    int16_t t = _tempValid ? _tempValue : TARGET_NONE;
    const uint8_t cur[2] = { _vo.am, _vo.pm };
    uint8_t* last[2] = { &_logAm, &_logPm };
    for (uint8_t i = 0; i < 2; i++) {
        if (cur[i] == *last[i]) continue;
        *last[i] = cur[i];
        if (cur[i] != VENT_WAIT) note(Act::VENT, cur[i], (uint8_t)_vt.ventWhy(i == 1), i, t);
    }
    bool hold = _vo.ventLeftS != VENT_LEFT_NONE;
    if (hold && !_logHold) note(Act::VENT_HOLD, 0, 0, _vo.stage == VtStage::PMV, t, _vo.ventLeftS);
    _logHold = hold;
    if (_vo.stage != _logStage) {
        note(Act::STAGE, (uint8_t)_vo.stage, (uint8_t)_logStage, 0, t, _vo.target);
        _logStage = _vo.stage;
    }
}

void Dispatcher::fillStatus(Status& st) const {
    for (uint8_t i = 0; i < 2; i++) _w[i].fillStatus(st.win[i]);
    st.temp.found = _tempFound;
    st.temp.valid = _tempFound && _tempValid;
    st.temp.temp = _tempValue;
    bool paused = _menu || _manual || (_varOn && _vo.pauseReg);
    st.temp.nextS = paused ? 0 : _temp.nextDecisionS(_nowMs);
    st.temp.paused = paused;
    st.temp.manual = _manual;
    st.temp.mode = _manual ? TEMP_MODE_MANUAL : (_var ? TEMP_MODE_VAR : TEMP_MODE_AUTO);
    if (_varOn) {
        st.temp.vtStage = (uint8_t)_vo.stage;
        st.temp.target = _vo.target;
        st.temp.ventLeftS = _vo.ventLeftS;
        st.temp.vtAm = _vo.am;
        st.temp.vtPm = _vo.pm;
    } else {
        st.temp.vtStage = (uint8_t)VtStage::NONE;
        st.temp.target = _s.temp.setT;
        st.temp.ventLeftS = VENT_LEFT_NONE;
        st.temp.vtAm = st.temp.vtPm = VENT_WAIT;
    }
    const TempRec& r = _temp.lastRec();
    st.temp.alpha = r.alpha;
    st.temp.b = r.b;
    st.temp.q = r.q;
    st.temp.uCmd = r.uCmd;
    st.temp.flags = r.flags;
    st.model = _model;
    st.bootDone = _bootDone;
    st.estop = _estop.value();
    st.relayUse = _s.relayUse;
    st.relayFault = relayFault();
    st.relayOn = _lastRelayOn;
    st.relayMv = _lastRelayMv;
    st.estopMv = _lastEstopMv;
    st.tempUa = _lastTempUa;
    st.eventCount = _eventCount;
    for (uint8_t i = 0; i < EVENT_RING_SIZE; i++) st.events[i] = _events[i];
}

bool Dispatcher::takeTempRec(TempRec& r) {
    if (!_temp.takeRec(r)) return false;
    r.mode |= (uint8_t)((_manual ? 1 : 0) | (_menu ? 2 : 0) | (_varOn ? 4 : 0) | (_varOn && _vt.venting() ? 8 : 0));
    return true;
}

bool Dispatcher::statusLedOn(uint32_t now) const {
    if (!_bootDone) return true;
    bool err = _unacked || _estop.value();     // MC 경고는 미확인 에러로 들어온다
    for (uint8_t i = 0; i < 2; i++) {
        WinState st = _w[i].state();
        if (st == WinState::FAULT || st == WinState::ESTOP) err = true;
    }
    if (err) return (now / STATUS_LED_FAST_MS) % 2 == 0;
    return now % STATUS_LED_PERIOD_MS < STATUS_LED_ON_MS;
}
