#include "app_Dispatcher.h"
#include "app_TempConv.h"
#include "Clock.h"

void Dispatcher::begin(Model model, const Settings& s, uint32_t now) {
    _model = model;
    _s = s;
    _startMs = now;
    _bootDone = false;
    for (uint8_t i = 0; i < 2; i++) {
        _w[i].setSettings(s.win[i]);
        _w[i].begin(i, model, now);
    }
    _relay.begin(now);
    {
        float beta, gamma;
        TempClimate::normal(0, beta, gamma);      // 시계를 알면 그달 값으로 바꾼다
        _temp.begin(TmParams(), TrParams(), beta, gamma);
        _temp.setSetpoint(s.temp.setT);
        _month = 0;
    }
    _estop.set(false);
    _tempSum = 0;
    _tempN = 0;
    _relayRestart = false;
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
    }
}

void Dispatcher::alert(const Alert& a, uint32_t now) {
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
        break;
    case AlertType::MODE_AUTO:
        _manual = false;
        break;
    }
}

bool Dispatcher::job(const Job& j, uint32_t now) {
    (void)now;
    if (!_bootDone || j.window > JOB_BOTH) return false;
    if (j.type == JobType::SETTINGS_CHANGED) return false;
    if (j.window != JOB_BOTH) return _w[j.window].submit(j);

    // 위치 동기: 같은 주기에 두 창 모두에 넣는다. 목표가 -1이면 CLOSE
    bool any = false;
    for (uint8_t i = 0; i < 2; i++) {
        if (!((j.bothMask >> i) & 1)) continue;
        Job one = j;
        one.window = i;
        cs_t t = i == 0 ? j.target : j.target2;
        if (t < 0) { one.type = JobType::CLOSE; one.target = 0; }
        else       { one.type = JobType::MOVE;  one.target = t; }
        if (_w[i].submit(one)) any = true;
    }
    return any;
}

void Dispatcher::settingsChanged(const Settings& s, uint8_t timesMask, uint8_t calMask) {
    bool wasAuto = _s.temp.sensorAuto;
    bool setChanged = s.temp.setT != _s.temp.setT;
    if (s.relayUse && !_s.relayUse) _relayRestart = true;
    _s = s;
    for (uint8_t i = 0; i < 2; i++) {
        _w[i].settingsChanged(s.win[i], (timesMask >> i) & 1, (calMask >> i) & 1);
    }
    _temp.setSetpoint(s.temp.setT);
    if (setChanged) _temp.decideNow();            // 설정 온도를 바꾸면 바로 판단 (2026-11-26)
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
    ControlOutputs out = {};

    if (!_bootDone) bootStep(in);
    _lastTempUa = in.tempUa;
    _lastRelayMv = in.relayMv;
    _lastEstopMv = in.estopMv;
    if (_relayRestart) { _relayRestart = false; _relay.begin(now); }

    // 비상정지: 버튼 뒤 전압이 없음
    bool pressed = _estop.update(in.estopMv < ESTOP_OK_MV, now, ESTOP_DEBOUNCE_MS);
    for (uint8_t i = 0; i < 2; i++) _w[i].setEstop(pressed, now);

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

    // 온도 센서
    if (_bootDone && _tempFound) {
        bool lost = in.tempUa < TEMP_PRESENT_UA;
        bool over = in.tempUa > TEMP_OVER_UA;
        if (lost || over) {
            if (!_tempBadPending) { _tempBadPending = true; _tempBadSince = now; }
            if (_tempValid && now - _tempBadSince >= TEMP_LOSS_MS) {
                _tempValid = false;
                pushEvent(0, over ? Cause::TEMP_BAD : Cause::TEMP_LOST);
            }
        } else {
            _tempBadPending = false;
            _tempValid = true;
            _tempValue = TempConv::toTemp(in.tempUa, _s.temp);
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
        for (uint8_t i = 0; i < 2; i++) {
            WinState st = _w[i].state();
            v[i].eligible = _s.win[i].link && _w[i].configured() && st != WinState::FAULT
                         && st != WinState::ESTOP && st != WinState::CALIBRATING;
            v[i].posState = _w[i].posState();
            v[i].pos = _w[i].pos();
            v[i].home = _w[i].home();
            v[i].limit = _w[i].limitPos();
        }
        Job jobs[2];
        uint8_t n = _temp.tick(now, in.clockS, _tempValid, _tempValue, _menu || _manual, v, jobs);
        for (uint8_t k = 0; k < n; k++) _w[jobs[k].window].submit(jobs[k]);
    }
    return out;
}

void Dispatcher::fillStatus(Status& st) const {
    for (uint8_t i = 0; i < 2; i++) _w[i].fillStatus(st.win[i]);
    st.temp.found = _tempFound;
    st.temp.valid = _tempFound && _tempValid;
    st.temp.temp = _tempValue;
    st.temp.nextS = (_menu || _manual) ? 0 : _temp.nextDecisionS(_nowMs);
    st.temp.paused = _menu || _manual;
    st.temp.manual = _manual;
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
    r.mode |= (uint8_t)((_manual ? 1 : 0) | (_menu ? 2 : 0));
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
