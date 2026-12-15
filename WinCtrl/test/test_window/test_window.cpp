// ctl_Window를 가짜 개폐기(Plant)에 물려 시험한다.
#include "../minitest.h"
#include "../../ctl_Window.h"
#include "../../Settings.h"

// ------------------------------------------------------------
//  가짜 개폐기
//    u: 하한에서 위로 100% 출력으로 올라간 시간 (cs)
//    하한(0)과 상한(top)에서 내장 리밋이 전류를 끊는다
//    u < sensorAt 이면 리밋 스위치 레버가 눌려 "있음"
// ------------------------------------------------------------
struct Plant {
    double  u = 0;
    double  top = 20000;
    double  sensorAt = 1000;
    double  downSpeed = 1.0;     // 내려갈 때 속도 배율
    int32_t loadMa = 2000;
    bool    connected = true;    // 모터 플러그가 자동 소켓에 꽂혀 있음
    int     stuck = 0;           // 원점 센서: 0 정상, 1 늘 OFF (단선이나 센서 없음), 2 늘 ON
    // 리밋 스위치 풀림 (releaseZone > 0일 때만): 리밋에 닿으면 그 끝에서 releaseZone(cs)만큼 떠날 때까지
    // 반대로 가는 전류는 다이오드를 거쳐 releaseMa로 낮고, 다시 리밋 쪽으로 가면 전류도 움직임도 없다
    double  releaseZone = 0;
    int32_t releaseMa = 60;      // 전류 없음 경계(100mA)보다 낮게
    int8_t  latched = 0;         // -1 하한 리밋 눌림, +1 상한 리밋 눌림
    double  coastDown = 0;       // 내려가다 끊으면 더 흘러내리는 거리 (cs)
    int8_t  lastDir = 0;
    uint16_t lastDuty = 0;

    void step(int8_t dir, uint16_t duty, uint32_t dtMs) {
        double d = (double)duty * dtMs / 10.0 / 1000.0;   // cs
        if (!connected) return;
        if (lastDir < 0 && lastDuty > 0 && dir == 0 && u > 0) { u -= coastDown; if (u < 0) u = 0; }
        lastDir = dir; lastDuty = duty;
        if (latched != 0 && dir == latched) return;
        if (dir > 0) { u += d; if (u > top) u = top; }
        if (dir < 0) { u -= d * downSpeed; if (u < 0) u = 0; }
        if (releaseZone > 0) {
            if (u <= 0) latched = -1;
            else if (u >= top) latched = 1;
            else if (latched < 0 && u >= releaseZone) latched = 0;
            else if (latched > 0 && u <= top - releaseZone) latched = 0;
        }
    }
    int32_t current(int8_t dir, uint16_t duty) const {
        if (!connected || dir == 0 || duty == 0) return 0;
        if (dir > 0 && u >= top) return 0;
        if (dir < 0 && u <= 0) return 0;
        if (latched != 0) return dir == latched ? 0 : releaseMa;
        return loadMa * (duty < 200 ? 200 : duty) / 1000 + 400;
    }
    SensorState sensor() const {
        if (stuck == 1) return SensorState::ABSENT;
        if (stuck == 2) return SensorState::PRESENT;
        return u < sensorAt ? SensorState::PRESENT : SensorState::ABSENT;
    }
};

struct Sim {
    Window   w;
    Plant    p;
    uint32_t now = 0;
    WindowOutputs out = {0, 0, false};
    uint32_t relayOnSince = 0;
    bool     relayOn = false;
    uint32_t noDriveMs = 0;      // 방향 전환 시험용: 출력이 0인 시간
    bool     startGlitch = false;  // 기동 첫 0.01초에 전류가 튀고 0.1초 동안 0으로 읽힘 (2026-12-13 W2)
    uint32_t driveSteps = 0;

    void begin(const WindowSettings& s, Model m = Model::W50) {
        w.setSettings(s);
        w.begin(0, m, now);
    }
    void step() {
        // 릴레이: 원하면 붙고 0.1초 뒤 준비
        if (out.wantRelay && !relayOn) { relayOn = true; relayOnSince = now; }
        if (!out.wantRelay) relayOn = false;
        bool ready = relayOn && now - relayOnSince >= RELAY_SETTLE_MS;

        WindowInputs in;
        in.now = now;
        in.currentMa = p.current(out.dir, out.duty);
        driveSteps = out.dir != 0 && out.duty > 0 ? driveSteps + 1 : 0;
        if (startGlitch && driveSteps >= 1 && driveSteps <= 10) in.currentMa = driveSteps == 1 ? 500 : 0;
        in.driverFault = false;
        in.sensor = p.sensor();
        in.relayReady = ready;
        out = w.tick(in);
        p.step(out.dir, out.duty, CONTROL_PERIOD_MS);
        now += CONTROL_PERIOD_MS;
    }
    void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += CONTROL_PERIOD_MS) step(); }
    // 상태가 바뀔 때까지 (최대 limitMs)
    bool runUntil(WinState st, uint32_t limitMs) {
        for (uint32_t t = 0; t < limitMs; t += CONTROL_PERIOD_MS) {
            step();
            if (w.state() == st) return true;
        }
        return false;
    }
    bool runUntilIdle(uint32_t limitMs) {
        for (uint32_t t = 0; t < limitMs; t += CONTROL_PERIOD_MS) {
            step();
            if (w.state() == WinState::IDLE || w.state() == WinState::LIMIT
                || w.state() == WinState::FAULT) return true;
        }
        return false;
    }
    // 쌓인 이벤트 중에 c가 있는지 (다 비운다)
    bool popped(Cause c) {
        Cause e; bool hit = false;
        while (w.popEvent(e)) if (e == c) hit = true;
        return hit;
    }
    void move(cs_t target, JobSource src = JobSource::ENCODER) {
        Job j = {};
        j.type = JobType::MOVE;
        j.source = src;
        j.target = target;
        w.submit(j);
    }
    void close() {
        Job j = {};
        j.type = JobType::CLOSE;
        w.submit(j);
    }
};

// 시험용 설정: 상승/하강 200초(bottom → top), 센서는 bottom에서 10초 위, 되내림 1.5초,
// 원점 시간은 센서 지점 − 되내림 = 8.5초. 위치는 bottom = 0이라 가짜 개폐기의 u와 같다 (스펙 3절)
static WindowSettings baseSettings() {
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    s.upTime = 20000;
    s.downTime = 20000;
    s.backoff = 150;
    s.sensorRun = 1000;
    s.iMaxUp = 3250;
    s.iMaxDn = 3250;
    s.homeSensAuto = true;
    SettingsRules::recomputeHomeTime(s);
    return s;
}

static const cs_t HOME = 850;

static void test_settings_basics() {
    WindowSettings s = baseSettings();
    CHECK(s.homeTime == HOME);
    CHECK(SettingsRules::sensorPoint(s) == 1000);
    CHECK(SettingsRules::validWindow(s));
    // 위치 ↔ 백분율 (스펙 3절): 1.0 + (pos − home) × 98.9 ÷ (top − home)
    CHECK(SettingsRules::pctFromPos(HOME, HOME, 20000) == 10);
    CHECK(SettingsRules::pctFromPos(425, HOME, 20000) == 5);           // bottom~home은 0.0~1.0 비례 (2026-11-25)
    CHECK(SettingsRules::pctFromPos(300, HOME, 20000) == 4);
    CHECK(SettingsRules::pctFromPos(10, HOME, 20000) == 1);            // 0보다 위면 적어도 0.1
    CHECK(SettingsRules::pctFromPos(0, HOME, 20000) == PCT_CLOSE);
    CHECK(SettingsRules::pctFromPos(20000, HOME, 20000) == 999);
    CHECK(SettingsRules::pctFromPos(25000, HOME, 20000) == 999);
    CHECK(SettingsRules::pctFromPos(8000, 2000, 15000) == 466);        // 46.6 (스펙 3절 예)
    CHECK(SettingsRules::posFromPct(10, HOME, 20000) == HOME);
    CHECK(SettingsRules::posFromPct(999, HOME, 20000) == 20000);
    CHECK(SettingsRules::pctFromPos(SettingsRules::posFromPct(496, 0, 18300), 0, 18300) == 496);
    CHECK(SettingsRules::limitPos(s, HOME, 20000) == 20000);           // 99.9는 리밋 없음
    s.limitPct = 5;
    CHECK(!SettingsRules::validWindow(s));                             // 1.0 아래
    s.limitPct = 500;
    CHECK(SettingsRules::validWindow(s));
    s.maxRunS = 190;                                                    // 상승 200초보다 짧음
    CHECK(!SettingsRules::validWindow(s));
    s.maxRunS = -1;
    s.homeTime = 20000;                                                 // 원점 시간이 상승 시간 이상
    CHECK(!SettingsRules::validWindow(s));
}

static void test_defaults_50w() {
    // 50W 빈 창: 상승/하강 150초, 원점 시간 20초, 최대 운전 전류 3A, 원점 센서 끔 (2026-11-22)
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    CHECK(!s.homeSensAuto);
    sim.p.u = 5000;
    sim.begin(s);
    CHECK(sim.w.configured());
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.defaults);
    CHECK(st.home == 2000 && st.maxPos == 15000 && st.limit == 15000);
    CHECK(st.overloadUpMa == 3000 && st.overloadDnMa == 3000);
    sim.move(6000);
    CHECK(sim.runUntil(WinState::HOMING, 3000));
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 6000);
    CHECK(sim.w.posState() == PosState::VALID);
    CHECK_NEAR(sim.p.u, 6000, 3);
    // home 아래 목표는 home에서 멈춘다 (그 아래는 CLOSE)
    sim.move(500);
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 2000);

    // 값을 넣은 항목은 그 값을 쓰고, 모두 넣으면 기본값 표시가 꺼진다
    WindowSettings f = baseSettings();
    Sim g;
    g.begin(f);
    g.w.fillStatus(st);
    CHECK(!st.defaults);
    CHECK(st.overloadUpMa == 3250);                  // 최대 운전 전류를 넘으면 과부하 (배율 없음)
    f.iMaxDn = -1;                                   // 하나라도 비면 다시 기본값 표시
    g.w.settingsChanged(f, false, false);
    g.w.fillStatus(st);
    CHECK(st.defaults && st.overloadUpMa == 3250 && st.overloadDnMa == 3000);
}

static void test_defaults_300w() {
    // 300W 빈 창: 상승/하강 300초, 원점 시간 0초(home = bottom), 최대 운전 전류 10A
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    sim.p.top = 30000;
    sim.p.u = 7000;
    sim.begin(s, Model::W300);
    CHECK(sim.w.configured());
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.defaults && st.home == 0 && st.maxPos == 30000);
    CHECK(st.overloadUpMa == 10000 && st.overloadDnMa == 10000);
    sim.move(3000);
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 3000);
    CHECK_NEAR(sim.p.u, 3000, 3);
}

static void test_power_on_waits() {
    Sim sim;
    sim.p.u = 5000;
    sim.begin(baseSettings());
    sim.run(5000);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::UNKNOWN);
    CHECK_NEAR(sim.p.u, 5000, 0);                       // 스스로 움직이지 않음
}

static void test_homing_then_target_above() {
    Sim sim;
    sim.p.u = 5000;                                     // 센서 위, 위치 모름
    sim.begin(baseSettings());
    sim.move(3000);
    CHECK(sim.runUntil(WinState::HOMING, 2000));
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::VALID);
    CHECK(sim.w.pos() == 3000);
    CHECK_NEAR(sim.p.u, 3000, 3);
}

static void test_homing_then_target_below_sensor_point() {
    Sim sim;
    sim.p.u = 500;                                      // 센서 아래 ("있음")
    sim.begin(baseSettings());
    sim.move(0);                                        // home 아래는 home으로
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.posState() == PosState::VALID);
    CHECK(sim.w.pos() == HOME);
    CHECK_NEAR(sim.p.u, HOME, 3);
}

static void test_move_and_reverse_wait() {
    Sim sim;
    sim.p.u = 2000;
    sim.begin(baseSettings());
    sim.move(5000);
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.pos() == 5000);

    sim.move(9000);
    sim.run(3000);
    CHECK(sim.w.state() == WinState::MOVING);
    // 올라가는 중에 아래 목표: 끊고 1초 정지 후 내려감
    sim.move(4000);
    sim.step();
    CHECK(sim.w.state() == WinState::REVERSE_WAIT);
    cs_t posAtTurn = sim.w.pos();
    sim.run(900);
    CHECK(sim.w.state() == WinState::REVERSE_WAIT);
    CHECK(sim.w.pos() == posAtTurn);
    sim.run(200);
    CHECK(sim.w.state() == WinState::MOVING);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.pos() == 4000);
    CHECK_NEAR(sim.p.u, 4000, 3);
}

static void test_down_ratio() {
    Sim sim;
    WindowSettings s = baseSettings();
    s.downTime = 16000;          // 내려갈 때 1.25배 빠름
    SettingsRules::recomputeHomeTime(s);
    CHECK(s.homeTime == 1000 - 187);           // 되내림 150 × 20000/16000 = 187 (상승 기준)
    sim.p.downSpeed = 20000.0 / 16000.0;
    sim.p.u = 3000;
    sim.begin(s);
    CHECK(SettingsRules::sensorPoint(s) == 1000);
    sim.move(12000);
    CHECK(sim.runUntilIdle(300000));
    CHECK_NEAR(sim.p.u, 12000, 4);
    sim.move(2000);
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 2000);
    CHECK_NEAR(sim.p.u, 2000, 15);
}

static void test_close_and_reopen() {
    Sim sim;
    sim.p.u = 4000;
    sim.begin(baseSettings());
    sim.move(6000);
    CHECK(sim.runUntilIdle(200000));
    sim.close();
    CHECK(sim.runUntil(WinState::CLOSING, 2000));
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::CLOSED);
    CHECK(sim.p.u <= 0.01);
    // 닫힘에서 열기: 올라가며 센서 지점을 잡고 그대로 감
    sim.move(1000);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.pos() == 1000);
    CHECK_NEAR(sim.p.u, 1000, 3);
}

static void test_close_when_unknown_and_already_closed() {
    Sim sim;
    sim.p.u = 0;                 // 이미 하한. 내려가려 해도 전류가 흐르지 않음
    sim.begin(baseSettings());
    sim.close();
    CHECK(sim.runUntilIdle(10000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::CLOSED);
}

static void test_upper_limit() {
    Sim sim;
    WindowSettings s = baseSettings();
    s.limitPct = 526;             // 52.6 → home + 51.6/98.9 × (top − home) ≈ 108.4초
    cs_t lim = SettingsRules::posFromPct(526, HOME, 20000);
    CHECK_NEAR(lim, 10841, 2);
    sim.p.u = 3000;
    sim.begin(s);
    sim.move(15000);              // 리밋으로 잘림
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.state() == WinState::LIMIT);
    CHECK(sim.w.pos() == lim);
    // 바깥으로 가는 목표는 움직이지 않음, 안쪽은 움직임
    sim.move(12000);
    sim.run(2000);
    CHECK(sim.w.state() == WinState::LIMIT);
    sim.move(8000);
    CHECK(sim.runUntil(WinState::MOVING, 3000));
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.state() == WinState::IDLE);
}

// 기동 1초 안에 전류가 튀었다 0으로 읽혀도 상한(끊김)으로 보지 않는다 (2026-12-13 W2가 0.01초에 "상한에 닿음")
static void test_start_glitch_not_limit() {
    Sim sim;
    sim.p.u = 3000;
    sim.startGlitch = true;
    sim.begin(baseSettings());
    sim.move(8000);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == 8000);
    CHECK_NEAR(sim.p.u, 8000, 3);
}

static void test_overload_backoff() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(15000);
    CHECK(sim.runUntilIdle(200000));
    sim.move(18000);
    sim.run(5000);
    double before = sim.p.u;
    sim.p.loadMa = 4000;          // 이물이 말려 전류가 오름 (4.4A > 최대 운전 전류 3.25A)
    CHECK(sim.runUntil(WinState::FAULT, 2000));
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.fault == Cause::OVERLOAD);
    double atFault = sim.p.u;
    CHECK(atFault > before);
    sim.run(4000);                // 1초 뒤 반대로 1.5초 되돌림
    CHECK(sim.p.u < atFault - 50);
    double after = sim.p.u;
    sim.run(3000);
    CHECK_NEAR(sim.p.u, after, 0);
    CHECK(sim.w.state() == WinState::FAULT);
    Cause c;
    CHECK(sim.w.popEvent(c) && c == Cause::OVERLOAD);

    // 해제 후 바로 다시 고장 나면 위치를 모름으로
    sim.p.loadMa = 2000;
    sim.w.clearFault(sim.now);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::VALID);
    sim.move(16000);
    sim.run(3000);
    sim.p.loadMa = 4000;
    CHECK(sim.runUntil(WinState::FAULT, 3000));
    CHECK(sim.w.posState() == PosState::UNKNOWN);
}

static void test_no_current() {
    Sim sim;
    sim.p.u = 5000;
    sim.p.connected = false;      // 모터 플러그가 수동 소켓에 있음
    sim.begin(baseSettings());
    sim.move(8000);
    // 위치를 몰라 먼저 내리는데 전류가 없어 하한으로 본다. 그다음 올라가는 것은 리밋에서 떠나는 구동이라
    // LIMIT_RELEASE_MS 뒤에 무전류로 잡힌다 (2026-11-25)
    // 고장으로 세우지 않고 경고만 낸다. 다음 이동도 받고, 시도할 때마다 다시 경고 (2026-11-28)
    uint32_t t0 = sim.now;
    bool warned = false;
    for (uint32_t t = 0; t < 12000 && !warned; t += CONTROL_PERIOD_MS) { sim.step(); warned = sim.popped(Cause::NO_CURRENT); }
    CHECK(warned);
    CHECK(sim.now - t0 > LIMIT_RELEASE_MS);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::UNKNOWN);            // 하한도 전류 없이 짐작한 것이라 믿지 않는다
    for (int k = 0; k < 2; k++) {
        sim.move(8000);
        sim.run(15000);
        CHECK(sim.popped(Cause::NO_CURRENT));
        CHECK(sim.w.state() != WinState::FAULT);
    }
    sim.p.connected = true;                                  // 플러그를 다시 꽂으면 그대로 간다
    sim.move(8000);
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.pos() == 8000);
    CHECK_NEAR(sim.p.u, 8000, 3);
}

// 올라가다 일찍 상한에 닿으면 고장이 아니라 가까운 끝점에서 다시 맞추고 목표로 (2026-11-26)
static void test_limit_early_top_resync() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    sim.p.top = 12000;            // 상한이 생각보다 낮음 (계산 12000은 top 쪽이 가깝다)
    sim.move(15000);
    bool sawResync = false;
    for (int i = 0; i < 100000 && !(sawResync && sim.w.state() == WinState::IDLE); i++) {
        sim.step();
        WindowStatus st; sim.w.fillStatus(st);
        if (st.resync) sawResync = true;
        if (sim.w.state() == WinState::FAULT) break;
    }
    CHECK(sawResync);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == 15000);
    CHECK_NEAR(sim.p.u, 12000 - 5000, 60);   // top으로 고쳐 쓰고 5000만큼 내려옴
    WindowStatus st; sim.w.fillStatus(st);
    CHECK(!st.resync);
}

// 계산 위치가 bottom 쪽이면 내려가 원점을 다시 잡고 목표로
static void test_limit_early_bottom_side_resync() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(3000);
    CHECK(sim.runUntilIdle(200000));
    sim.p.u = 19000;              // 수동 스위치로 창이 올라가 있음 (계산은 3000)
    sim.move(6000);
    CHECK(sim.runUntilIdle(400000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == 6000);
    CHECK_NEAR(sim.p.u, 6000, 60);
}

// 목표로 내려가는 중에는 끊김을 보지 않는다 (2026-11-26)
static void test_down_move_ignores_stop() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    sim.p.u = 2000;               // 실제는 계산보다 낮다
    sim.move(5000);
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == 5000);
}

// top 근처(2% 안)에서 상한 리밋에 닿으면 도착으로 본다 (2026-11-25)
static void test_limit_near_top_is_arrival() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    sim.p.top = 19800;            // 실제 상한이 top보다 1% 낮음
    sim.move(20000);
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == sim.w.maxPos());
    CHECK_NEAR(sim.p.u, 19800, 1);
}

static void test_limit_below_near_top_resync() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    sim.p.top = 19400;            // 3% 낮음: 위치가 어긋남. 고장이 아니라 top으로 고쳐 쓰고 도착
    sim.move(20000);
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == sim.w.maxPos());
}

static void test_timeout() {
    Sim sim;
    WindowSettings s = baseSettings();
    s.maxRunS = 210;
    sim.p.top = 1e9;              // 내장 리밋이 고장 나 끝없이 올라감
    sim.p.u = 3000;
    sim.begin(s);
    sim.move(1000);
    CHECK(sim.runUntilIdle(100000));
    WindowSettings s2 = s;
    s2.upTime = 90000;            // 시간 초과를 보려고 top을 크게
    sim.w.setSettings(s2);
    sim.move(80000);
    // 시간 초과: 경고만 내고 그 구동을 끝낸다. 위치는 모름, 다음 이동 때 원점부터 (2026-11-28)
    bool warned = false;
    for (uint32_t t = 0; t < 300000 && !warned; t += CONTROL_PERIOD_MS) { sim.step(); warned = sim.popped(Cause::TIMEOUT); }
    CHECK(warned);
    CHECK_NEAR(sim.now, 210000 + 30000, 40000);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::UNKNOWN);
    { WindowStatus st; sim.w.fillStatus(st); CHECK(st.dir == 0); }
    sim.move(5000);                                          // 받는다: 원점부터 다시
    sim.run(2000);
    CHECK(sim.w.state() == WinState::HOMING || sim.w.state() == WinState::CLOSING
          || sim.w.state() == WinState::REVERSE_WAIT);
}

static void test_estop() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    sim.move(15000);
    sim.run(3000);
    sim.w.setEstop(true, sim.now);
    sim.step();
    CHECK(sim.w.state() == WinState::ESTOP);
    double u = sim.p.u;
    sim.run(2000);
    CHECK_NEAR(sim.p.u, u, 0);
    sim.move(12000);              // 눌려 있는 동안 어떤 이동도 받지 않음
    sim.run(1000);
    CHECK(sim.w.state() == WinState::ESTOP);
    sim.w.setEstop(false, sim.now);
    sim.run(3000);
    CHECK(sim.w.state() == WinState::IDLE);   // 스스로 다시 움직이지 않음
    CHECK(sim.w.posState() == PosState::VALID);
    CHECK_NEAR(sim.p.u, u, 0);
}

static void test_stop_alert() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    sim.move(15000);
    sim.run(3000);
    sim.w.stop(sim.now);
    sim.step();
    CHECK(sim.w.state() == WinState::IDLE);
    cs_t p = sim.w.pos();
    CHECK(p > 10000 && p < 15000);
    CHECK_NEAR(sim.p.u, p, 3);
}

static void test_calibration_with_sensor() {
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);       // 비어 있는 창
    s.homeSensAuto = true;
    sim.p.u = 6000;
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(sim.w.submit(j));
    CHECK(sim.runUntil(WinState::CALIBRATING, 3000));
    for (int i = 0; i < 200000 && sim.w.state() == WinState::CALIBRATING; i++) sim.step();
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.cal.phase == CalPhase::DONE);
    CHECK(st.cal.sensorMode);
    CHECK_NEAR(st.cal.upTime, 20000, 3);     // bottom → top
    CHECK_NEAR(st.cal.downTime, 20000, 3);   // top → bottom
    CHECK_NEAR(st.cal.sensorRun, 1000, 3);   // bottom → 센서 지점
    CHECK_NEAR(st.cal.iMaxUp, 2400 * 13 / 10, 70);   // 잰 값 × 1.3
    CHECK_NEAR(st.cal.iAvgUp, 2400, 50);
    CHECK(sim.w.posState() == PosState::CLOSED);
    CHECK(sim.p.u <= 0.01);
    // 저장할 원점 시간 = 센서 지점 − 되내림
    WindowSettings r = s;
    r.upTime = st.cal.upTime; r.downTime = st.cal.downTime; r.sensorRun = st.cal.sensorRun;
    SettingsRules::recomputeHomeTime(r);
    CHECK_NEAR(r.homeTime, HOME, 3);
}

static void test_calibration_without_sensor() {
    // 기본(원점 센서 끔): bottom → top, top → bottom, 전류만 잰다
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    sim.p.stuck = 1;
    sim.p.u = 6000;
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(sim.w.submit(j));
    for (int i = 0; i < 200000 && (i < 10 || sim.w.state() == WinState::CALIBRATING
                                   || sim.w.state() == WinState::REVERSE_WAIT); i++) sim.step();
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.cal.phase == CalPhase::DONE);
    CHECK(!st.cal.sensorMode);
    CHECK(st.cal.sensorRun == CS_EMPTY);
    CHECK_NEAR(st.cal.upTime, 20000, 3);
    CHECK_NEAR(st.cal.downTime, 20000, 3);
}

static void test_calibration_drift() {
    // 하강 흘러내림 (2026-12-10): 다시 top까지 올리고, 10번 끊고 쉬며 내려 한 번 설 때 흘러내림을 잰다
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    sim.p.u = 6000;
    sim.p.coastDown = 50;         // 끊을 때마다 0.5초만큼 더 내려감
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(sim.w.submit(j));
    bool sawPause = false;
    uint8_t maxPauses = 0;
    for (int i = 0; i < 200000 && (i < 10 || sim.w.state() == WinState::CALIBRATING
                                   || sim.w.state() == WinState::REVERSE_WAIT); i++) {
        sim.step();
        WindowStatus t;
        sim.w.fillStatus(t);
        if (t.cal.phase == CalPhase::PAUSE) {
            sawPause = true;
            CHECK(t.dir == 0);
            CHECK(t.cal.upTime > 0 && t.cal.downTime > 0);   // 쉬지 않고 잰 값은 이미 있다
        }
        if (t.cal.pauses > maxPauses) maxPauses = t.cal.pauses;
    }
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(sawPause);
    CHECK(maxPauses == CAL_PAUSE_COUNT);
    CHECK(st.cal.phase == CalPhase::DONE);
    CHECK_NEAR(st.cal.upTime, 20000, 3);
    CHECK_NEAR(st.cal.upTime2, 20000, 3);
    CHECK_NEAR(st.cal.downTime, 20000, 3);                 // 쉬지 않은 하강
    CHECK(st.cal.pauses == CAL_PAUSE_COUNT);
    CHECK_NEAR(st.cal.drift, 50, 3);                        // 한 번 설 때 0.5초
    CHECK(sim.w.posState() == PosState::CLOSED);
    CHECK(sim.w.state() == WinState::IDLE);
}

static void test_calibration_drift_reaches_bottom() {
    // 흘러내림이 커서 쉬는 동안 bottom에 닿으면 그때까지 끊은 횟수로 나눈다
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    sim.p.u = 6000;
    sim.p.coastDown = 2500;       // 끊을 때마다 25초
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(sim.w.submit(j));
    for (int i = 0; i < 200000 && (i < 10 || sim.w.state() == WinState::CALIBRATING
                                   || sim.w.state() == WinState::REVERSE_WAIT); i++) sim.step();
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.cal.phase == CalPhase::DONE);
    CHECK(st.cal.pauses > 0 && st.cal.pauses < CAL_PAUSE_COUNT);
    CHECK(st.cal.drift > 1500);
    CHECK(sim.w.posState() == PosState::CLOSED);
}

static void test_calibration_stopped_in_pause() {
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    sim.p.u = 6000;
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(sim.w.submit(j));
    WindowStatus t;
    for (int i = 0; i < 200000; i++) {
        sim.step();
        sim.w.fillStatus(t);
        if (t.cal.phase == CalPhase::PAUSE) break;
    }
    CHECK(t.cal.phase == CalPhase::PAUSE);
    sim.w.stop(sim.now);
    sim.step();
    sim.w.fillStatus(t);
    CHECK(t.cal.phase == CalPhase::FAILED);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::UNKNOWN);
    sim.run(5000);
    CHECK(t.dir == 0 && sim.out.dir == 0);                  // 쉬던 자리에서 다시 출발하지 않는다
}

// 하강 흘러내림을 위치 계산에 넣음 (2026-12-10): 오르내리기를 되풀이해도 위치 오차가 쌓이지 않는다
static cs_t driftCycleError(cs_t driftSetting, uint8_t downSpeedPct) {
    Sim sim;
    WindowSettings s = baseSettings();
    s.homeSensAuto = false;
    s.homeTime = 850;
    s.downTime = 20000 * 100 / downSpeedPct;     // 내려가는 속도가 다르면 하강 시간 기준 흘러내림을 상승 기준으로 바꾼다
    s.driftDn = driftSetting;
    sim.p.stuck = 1;
    sim.p.u = 3000;
    sim.p.downSpeed = downSpeedPct / 100.0;
    sim.p.coastDown = 60;                        // 끊을 때마다 0.6초(상승 기준)만큼 더 내려감
    sim.begin(s);
    sim.move(10000);
    CHECK(sim.runUntilIdle(400000));
    sim.run(1500);
    for (int i = 0; i < 10; i++) {
        sim.move(12000);
        CHECK(sim.runUntilIdle(100000));
        sim.run(1500);
        sim.move(9000);
        CHECK(sim.runUntilIdle(100000));
        sim.run(1500);
    }
    cs_t e = (cs_t)(sim.p.u + 0.5) - sim.w.pos();
    return e < 0 ? -e : e;
}

static void test_drift_applied() {
    cs_t without = driftCycleError(0, 100);
    CHECK(without > 500);                        // 보정이 없으면 11번 내리며 6초 넘게 어긋남
    cs_t with = driftCycleError(60, 100);
    CHECK(with < 20);
    // 하강이 느린 개폐기: 흘러내림 설정은 하강 시간 기준(0.6초 × 하강/상승)
    cs_t slow = driftCycleError(60 * 100 / 80, 80);
    CHECK(slow < 20);
    // 목표에 서는지: 내려간 뒤 실제 자리 = 목표
    Sim sim;
    WindowSettings s = baseSettings();
    s.homeSensAuto = false;
    s.homeTime = 850;
    s.driftDn = 60;
    sim.p.stuck = 1;
    sim.p.u = 3000;
    sim.p.coastDown = 60;
    sim.begin(s);
    sim.move(12000);
    CHECK(sim.runUntilIdle(400000));
    sim.run(1500);
    sim.move(8000);
    CHECK(sim.runUntilIdle(100000));
    sim.run(100);
    CHECK_NEAR(sim.p.u, 8000, 5);
    CHECK_NEAR(sim.w.pos(), 8000, 5);
    // 흘러내림보다 짧게 내리라면 움직이지 않는다
    sim.move(7970);
    sim.run(2000);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK_NEAR(sim.p.u, 8000, 5);
}

static void test_calibration_refused_with_limit() {
    Sim sim;
    WindowSettings s = baseSettings();
    s.limitPct = 526;
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(!sim.w.submit(j));
}

static void test_calibration_stopped() {
    Sim sim;
    sim.p.u = 6000;
    sim.begin(baseSettings());
    Job j = {};
    j.type = JobType::CALIBRATE;
    sim.w.submit(j);
    sim.run(5000);
    sim.w.stop(sim.now);
    sim.step();
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.cal.phase == CalPhase::FAILED);
    CHECK(st.cal.failCause == Cause::NONE);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::UNKNOWN);
}

static void test_sensor_dies_while_moving() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.sensorFound);                       // 원점 잡으며 ON을 봄
    sim.move(14000);
    sim.run(3000);
    sim.p.stuck = 2;                             // 센서 지점보다 한참 위인데 ON (스위치 붙음)
    sim.run(200);
    sim.w.fillStatus(st);
    CHECK(st.sensorError);
    CHECK(!st.sensorActive);
    CHECK(sim.w.state() == WinState::MOVING);    // 멈추지 않고 이어감
    Cause c;
    CHECK(sim.w.popEvent(c) && c == Cause::HOME_SENSOR);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.pos() == 14000);
    CHECK_NEAR(sim.p.u, 14000, 3);

    // 센서 없이 닫고 다시 열기: 원점 시간으로 0.0초를 잡음
    sim.close();
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.posState() == PosState::CLOSED);
    sim.move(2000);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.pos() == 2000);
    CHECK_NEAR(sim.p.u, 2000, 3);

    // 확인하면 센서 판단을 처음으로. 여전히 ON이면 위치 확인에서 다시 에러
    sim.w.recheckSensor();
    sim.run(500);
    CHECK(sim.w.popEvent(c) && c == Cause::HOME_SENSOR);
    // 센서가 정상으로 돌아오면 에러가 다시 나지 않음
    sim.p.stuck = 0;
    sim.w.recheckSensor();
    sim.run(500);
    CHECK(!sim.w.popEvent(c));
    sim.w.fillStatus(st);
    CHECK(!st.sensorError);
    CHECK(st.sensorActive);                      // 아직 모름: 있는 것처럼
    CHECK(!st.sensorFound && !st.sensorAbsent);
}

static void test_sensor_wire_broken_found_at_bottom() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(5000);
    CHECK(sim.runUntilIdle(200000));
    sim.p.stuck = 1;                             // 단선: OFF와 구분되지 않음
    sim.close();
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.posState() == PosState::CLOSED); // 하한에서 닫혔는데 OFF
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.sensorError);
    Cause c;
    CHECK(sim.w.popEvent(c) && c == Cause::HOME_SENSOR);
    sim.move(3000);                              // 센서 없이 원점 시간으로
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.pos() == 3000);
    CHECK_NEAR(sim.p.u, 3000, 3);
}

static void test_no_sensor_decided_at_bottom() {
    // 센서를 달지 않은 창: OFF인 채로 처음 하한에 닿으면 "없음"으로 정하고 그대로 이어간다
    Sim sim;
    sim.p.u = 7000;
    sim.p.stuck = 1;
    sim.begin(baseSettings());
    sim.move(3000);
    CHECK(sim.runUntil(WinState::HOMING, 3000));
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 3000);
    CHECK_NEAR(sim.p.u, 3000, 3);
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.sensorAbsent && !st.sensorError && !st.sensorActive);
    Cause c;
    CHECK(!sim.w.popEvent(c));                   // 처음부터 없던 창은 에러가 아님

    // 원점 센서 에러 기록이 있으면 다시 에러를 낸다
    Sim h;
    h.p.u = 7000;
    h.p.stuck = 1;
    h.begin(baseSettings());
    h.w.setSensorHistory();
    h.move(3000);
    CHECK(h.runUntilIdle(300000));
    CHECK(h.w.popEvent(c) && c == Cause::HOME_SENSOR);
    h.w.fillStatus(st);
    CHECK(st.sensorError);
    CHECK(h.w.pos() == 3000);

}

static void test_sensorless_homing() {
    Sim sim;
    WindowSettings s = baseSettings();
    s.homeSensAuto = false;       // 센서 사용 끔
    sim.p.u = 7000;
    sim.begin(s);
    sim.move(3000);
    CHECK(sim.runUntil(WinState::HOMING, 3000));
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 3000);
    CHECK_NEAR(sim.p.u, 3000, 3);
}

static void test_no_rehome() {
    // 재원점 기동 횟수 규칙은 없앴다: 여러 번 움직여도 원점을 다시 잡지 않는다 (2026-11-22)
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(10000);
    CHECK(sim.runUntilIdle(200000));
    cs_t t[] = {11000, 12000, 13000, 14000, 15000, 9000};
    for (int i = 0; i < 6; i++) {
        sim.move(t[i]);
        sim.step();
        CHECK(sim.w.state() != WinState::HOMING);
        CHECK(sim.runUntilIdle(100000));
        CHECK(sim.w.pos() == t[i]);
    }
}

static void test_limit_backup_from_bottom() {
    // 리밋 세 번째 겹: bottom에서 연속으로 올린 시간이 리밋 위치를 넘으면 끊는다
    Sim sim;
    WindowSettings s = baseSettings();
    s.homeSensAuto = false;
    s.limitPct = 526;
    cs_t lim = SettingsRules::posFromPct(526, HOME, 20000);
    sim.p.u = 0;
    sim.begin(s);
    sim.close();
    CHECK(sim.runUntilIdle(10000));
    CHECK(sim.w.posState() == PosState::CLOSED);
    sim.move(15000);
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.state() == WinState::LIMIT);
    CHECK_NEAR(sim.p.u, lim, 3);
}

static void test_new_target_same_direction() {
    Sim sim;
    sim.p.u = 3000;
    sim.begin(baseSettings());
    sim.move(5000);
    CHECK(sim.runUntilIdle(200000));
    sim.move(9000);
    sim.run(2000);
    sim.move(12000);                                   // 같은 방향: 목표만 바뀜
    sim.step();
    CHECK(sim.w.state() == WinState::MOVING);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.pos() == 12000);
}

static void test_close_on_unknown_then_target() {
    Sim sim;
    sim.p.u = 8000;
    sim.begin(baseSettings());
    sim.close();
    sim.run(5000);
    CHECK(sim.w.state() == WinState::CLOSING);
    sim.move(4000);                                    // 위치를 모르면 닫은 뒤 그 목표로
    CHECK(sim.runUntilIdle(300000));
    CHECK(sim.w.pos() == 4000);
    CHECK_NEAR(sim.p.u, 4000, 3);
}

// ------------------------------------------------------------
//  RelayControl
// ------------------------------------------------------------
static void test_relay_selftest_and_engage() {
    RelayControl r;
    r.begin(0);
    uint32_t t = 0;
    for (; t < 2000 && !r.selfTestDone(); t += 10) r.tick(t, 0, false);
    CHECK(r.selfTestDone());
    CHECK(!r.warned() && !r.takeWarning());
    // 붙일 때 B 먼저
    r.tick(t, 0, true); t += 10;
    CHECK(r.fetB() && !r.fetA());
    r.tick(t, 0, true); t += 10;
    CHECK(r.fetA() && r.fetB());
    for (int i = 0; i < 12; i++) { r.tick(t, 24000, true); t += 10; }
    CHECK(r.ready());
    // 멈추면 10초 더 붙여 둔다. 그 안에 다시 구동하면 바로 준비
    r.tick(t, 24000, false); t += 10;
    CHECK(!r.ready() && r.fetA());
    for (int i = 0; i < 500; i++) { r.tick(t, 24000, false); t += 10; }
    CHECK(r.fetA() && r.fetB());
    r.tick(t, 24000, true); t += 10;
    CHECK(r.ready());
    // 떼기: 유지 시간이 지나고 0.1초 뒤
    uint32_t stop = t;
    for (; t - stop < RELAY_HOLD_MS; t += 10) r.tick(t, 24000, false);
    CHECK(r.fetA() && r.fetB());
    for (int i = 0; i < 11; i++) { r.tick(t, 20000, false); t += 10; }
    CHECK(!r.fetA() && !r.fetB());
    // 뗀 뒤 전압이 남으면 접점 붙음: 경고만
    for (int i = 0; i < 400; i++) { r.tick(t, 20000, false); t += 10; }
    CHECK(r.warned() && r.takeWarning());
    CHECK(!r.takeWarning());
}

static void test_relay_selftest_detects_shorted_fet() {
    RelayControl r;
    r.begin(0);
    uint32_t t = 0;
    for (; t < 2000; t += 10) r.tick(t, r.fetA() ? 24000 : 0, false);   // A만 켰는데 전압: B 붙음
    CHECK(r.warned() && r.takeWarning());
    CHECK(r.selfTestDone());                                             // 경고만 내고 점검은 끝낸다
    // 그래도 붙이고 구동한다 (2026-11-28)
    for (int i = 0; i < 15; i++) { r.tick(t, (r.fetA() && r.fetB()) ? 24000 : 0, true); t += 10; }
    CHECK(r.ready() && r.fetA() && r.fetB());
}

// MC가 붙지 않음(전압이 안 생김): 시도할 때마다 경고, 구동은 그대로 시도 (2026-11-28)
static void test_relay_no_engage_keeps_trying() {
    RelayControl r;
    r.begin(0);
    uint32_t t = 0;
    for (; t < 2000 && !r.selfTestDone(); t += 10) r.tick(t, 0, false);
    for (int attempt = 0; attempt < 3; attempt++) {
        for (int i = 0; i < 15; i++) { r.tick(t, 0, true); t += 10; }
        CHECK(r.ready());                          // 전압이 없어도 구동하게 둔다
        CHECK(r.takeWarning());                    // 이번 시도의 경고
        for (int i = 0; i < 100; i++) { r.tick(t, 0, true); t += 10; }
        CHECK(!r.takeWarning());                   // 한 시도에 한 번
        // 멈추고 완전히 뗀 뒤 다음 시도
        for (uint32_t s = t; t - s < RELAY_HOLD_MS + 500; t += 10) r.tick(t, 0, false);
        CHECK(!r.fetA() && !r.fetB());
    }
}

// MC 융착(떼어도 전압이 남음): 운전은 계속하고, 시도할 때마다 경고 (2026-11-28)
static void test_relay_welded_keeps_running() {
    RelayControl r;
    r.begin(0);
    uint32_t t = 0;
    for (; t < 2000 && !r.selfTestDone(); t += 10) r.tick(t, 24000, false);   // 켤 때부터 전압
    CHECK(r.selfTestDone() && r.takeWarning());
    for (int attempt = 0; attempt < 3; attempt++) {
        for (int i = 0; i < 15; i++) { r.tick(t, 24000, true); t += 10; }
        CHECK(r.ready());
        if (attempt > 0) CHECK(r.takeWarning());   // 붙이기 전부터 전압: 융착
        for (uint32_t s = t; t - s < RELAY_HOLD_MS + 500; t += 10) r.tick(t, 24000, false);
        for (int i = 0; i < 400; i++) { r.tick(t, 24000, false); t += 10; }
        CHECK(r.takeWarning());                    // 뗀 뒤 3초에도 전압
    }
}

static void test_relay_release_without_hold() {
    RelayControl r;
    r.begin(0);
    uint32_t t = 0;
    for (; t < 2000 && !r.selfTestDone(); t += 10) r.tick(t, 0, false);
    for (int i = 0; i < 15; i++) { r.tick(t, (r.fetA() && r.fetB()) ? 24000 : 0, true); t += 10; }
    CHECK(r.ready());
    // 비상정지나 고장: 유지 시간 없이 0.1초 뒤 뗀다
    for (int i = 0; i < 12; i++) { r.tick(t, 24000, false, false); t += 10; }
    CHECK(!r.fetA() && !r.fetB());
}

static void test_current_monitor() {
    CurrentMonitor m;
    m.start();
    for (int i = 0; i < 150; i++) m.sample(i < 100 ? 5000 : 2000);   // 기동 1초는 판정에서 뺌
    CHECK(m.pastStartup());
    CHECK(m.average() == 2000);
    for (int i = 0; i < 100; i++) m.sample(2000);
    for (int i = 0; i < 10; i++) m.sample(0);
    CHECK(m.stopped());
    CHECK(m.settledMax() == 2000);    // 끊기는 순간과 첫 1초는 빠짐
    CHECK(m.settledAvg() == 2000);
}

// 리밋에서 떠나는 5초 동안 전류가 낮아도(다이오드) 끊김으로 보지 않는다 (2026-11-25)
static void test_calibration_limit_release() {
    Sim sim;
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    sim.p.stuck = 1;
    sim.p.u = 6000;
    sim.p.releaseZone = 450;     // 전속 4.5초 거리 (소프트 스타트 포함 5초 안)
    sim.begin(s);
    Job j = {};
    j.type = JobType::CALIBRATE;
    CHECK(sim.w.submit(j));
    for (int i = 0; i < 200000 && (i < 10 || sim.w.state() == WinState::CALIBRATING
                                   || sim.w.state() == WinState::REVERSE_WAIT); i++) sim.step();
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.cal.phase == CalPhase::DONE);
    CHECK(st.cal.failCause == Cause::NONE);
    CHECK_NEAR(st.cal.upTime, 20000, 3);
    CHECK_NEAR(st.cal.downTime, 20000, 3);
}

static void test_open_from_bottom_limit_release() {
    Sim sim;
    sim.p.u = 3000;
    sim.p.stuck = 1;
    sim.p.releaseZone = 450;
    WindowSettings s = baseSettings();
    s.homeSensAuto = false;
    sim.begin(s);
    sim.close();
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.posState() == PosState::CLOSED);
    CHECK(sim.p.latched == -1);
    sim.move(3000);
    CHECK(sim.runUntilIdle(100000));
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.pos() == 3000);
    CHECK_NEAR(sim.p.u, 3000, 3);
}

// 리밋을 떠나는 중에도 과부하는 잡는다
static void test_overload_during_limit_release() {
    Sim sim;
    sim.p.u = 3000;
    sim.p.stuck = 1;
    sim.p.releaseZone = 450;
    WindowSettings s = baseSettings();
    s.homeSensAuto = false;
    sim.begin(s);
    sim.close();
    CHECK(sim.runUntilIdle(200000));
    sim.p.releaseMa = 6000;      // 50W 과부하 기준(3250)보다 큼
    sim.move(3000);
    CHECK(sim.runUntil(WinState::FAULT, 3000));
    WindowStatus st;
    sim.w.fillStatus(st);
    CHECK(st.fault == Cause::OVERLOAD);
}

// 중간에서 출발하면 지금처럼 1초 뒤부터 판정한다 (리밋에서 떠날 때만 5초)
static void test_no_release_from_middle() {
    Sim sim;
    sim.p.u = 5000;
    sim.begin(baseSettings());
    sim.move(6000);
    CHECK(sim.runUntilIdle(200000));
    CHECK(sim.w.posState() == PosState::VALID);
    sim.p.connected = false;
    sim.move(8000);
    bool warned = false;
    for (uint32_t t = 0; t < 2500 && !warned; t += CONTROL_PERIOD_MS) { sim.step(); warned = sim.popped(Cause::NO_CURRENT); }
    CHECK(warned);
    CHECK(sim.w.state() == WinState::IDLE);
    CHECK(sim.w.posState() == PosState::VALID && sim.w.pos() == 6000);
}

// 원점 센서가 붙어 늘 ON: 원점 잡기에서 센서를 못 찾아도 서지 않고 센서 없이 이어간다 (2026-11-28)
static void test_sensor_stuck_on_homing_continues() {
    Sim sim;
    sim.p.u = 5000;
    sim.p.stuck = 2;
    sim.begin(baseSettings());
    sim.move(8000);
    CHECK(sim.runUntilIdle(400000));
    CHECK(sim.w.state() != WinState::FAULT);
    CHECK(sim.popped(Cause::HOME_SENSOR));
    CHECK_NEAR(sim.w.pos(), 8000, 3);
}

// ------------------------------------------------------------
//  위치 찾기 (2026-12-12): 켜지면 스스로 내려가 있던 위치를 알아내고 되돌아간다
// ------------------------------------------------------------
// 현장 1번 창과 비슷하게: 상승 167초, 하강 150초(더 빠름), home 35초, 원점 센서 없음
static WindowSettings findSettings() {
    WindowSettings s;
    SettingsRules::defaultsWindow(s);
    s.upTime = 16700; s.downTime = 15000; s.homeTime = 3500;
    s.homeSensAuto = false;
    s.iMaxUp = 3250; s.iMaxDn = 3250;
    return s;
}
static void findPlant(Sim& sim, double u) {
    sim.p.top = 16700; sim.p.downSpeed = 167.0 / 150.0; sim.p.sensorAt = -1; sim.p.u = u;
}
// 일이 끝날 때까지: 쉬는 상태이면서 찾는 중이 아님
static void runFind(Sim& sim, uint32_t limitMs) {
    sim.run(50);
    sim.runUntilIdle(limitMs);
}

static void test_find_returns_to_place() {
    const double at[] = { 3600, 5000, 10232, 16000 };
    for (double u : at) {
        Sim sim;
        findPlant(sim, u);
        sim.begin(findSettings());
        sim.run(3000);
        CHECK(sim.w.state() == WinState::IDLE);               // 허락 전에는 움직이지 않음
        sim.w.allowFind(true);
        sim.run(5000);
        CHECK(sim.w.finding() && sim.out.dir < 0);
        runFind(sim, 400000);
        CHECK(sim.w.posState() == PosState::VALID && !sim.w.finding());
        CHECK_NEAR(sim.p.u, u, 40);                             // 있던 자리로 (0.4초 안)
        CHECK_NEAR(sim.w.pos(), sim.p.u, 10);
        sim.run(120000);
        CHECK(sim.w.state() == WinState::IDLE && sim.out.dir == 0);   // 한 번만
        CHECK(!sim.popped(Cause::NO_CURRENT));
    }
}

static void test_find_below_home_goes_home() {
    const double at[] = { 0, 1500, 3400 };
    for (double u : at) {
        Sim sim;
        findPlant(sim, u);
        sim.begin(findSettings());
        sim.w.allowFind(true);
        runFind(sim, 200000);
        CHECK(sim.w.posState() == PosState::VALID);
        CHECK_NEAR(sim.p.u, 3500, 20);
    }
    // home이 bottom이고 닫혀 있었으면 그대로 닫힘
    Sim z;
    findPlant(z, 0);
    WindowSettings s = findSettings();
    s.homeTime = 0;
    z.begin(s);
    z.w.allowFind(true);
    runFind(z, 20000);
    CHECK(z.w.posState() == PosState::CLOSED && z.p.u == 0);
    // 상한 리밋보다 위에 있었으면 리밋까지만
    Sim l;
    findPlant(l, 16000);
    s = findSettings();
    s.limitPct = 500;
    l.begin(s);
    l.w.allowFind(true);
    runFind(l, 400000);
    CHECK_NEAR(l.p.u, l.w.limitPos(), 20);
    CHECK(!l.w.finding());
}

static void test_find_needs_motor_times() {
    Sim sim;
    findPlant(sim, 5000);
    WindowSettings s = findSettings();
    s.upTime = s.downTime = s.homeTime = CS_EMPTY;              // 설정이 빈 창은 스스로 움직이지 않는다
    sim.begin(s);
    sim.w.allowFind(true);
    sim.run(60000);
    CHECK(sim.w.state() == WinState::IDLE && sim.p.u == 5000);
}

static void test_find_with_sensor() {
    const double at[] = { 9000, 300 };                        // 센서 지점 위, 아래
    for (double u : at) {
        Sim sim;
        sim.p.u = u;
        sim.begin(baseSettings());
        sim.run(500);
        sim.w.allowFind(true);
        runFind(sim, 400000);
        CHECK(sim.w.posState() == PosState::VALID);
        CHECK_NEAR(sim.p.u, u > 1000 ? u : 850, 40);
    }
}

static void test_find_estop_resumes() {
    // 내려오다 비상정지: 멈추고, 풀면 이어서 찾아 처음 자리로
    Sim sim;
    findPlant(sim, 10000);
    sim.begin(findSettings());
    sim.w.allowFind(true);
    sim.run(40000);
    CHECK(sim.out.dir < 0);
    sim.w.setEstop(true, sim.now);
    double u = sim.p.u;
    sim.run(5000);
    CHECK(sim.w.state() == WinState::ESTOP && sim.p.u == u);
    sim.w.setEstop(false, sim.now);
    runFind(sim, 400000);
    CHECK_NEAR(sim.p.u, 10000, 60);
    // 되돌아가다 비상정지: 풀면 마저 올라간다
    Sim b;
    findPlant(b, 10000);
    b.begin(findSettings());
    b.w.allowFind(true);
    while (b.out.dir <= 0 && b.now < 300000) b.step();
    b.run(20000);
    b.w.setEstop(true, b.now);
    b.run(1000);
    u = b.p.u;
    CHECK(u > 500 && u < 9000);
    b.w.setEstop(false, b.now);
    b.run(3000);
    CHECK(b.out.dir > 0);                                     // 다시 내려가지 않음
    runFind(b, 400000);
    CHECK_NEAR(b.p.u, 10000, 60);
}

static void test_find_retries_without_current() {
    // 모터 전원이 없음: 경고하고 FIND_RETRY_MS마다 다시. 전원이 돌아오면 있던 자리로
    Sim sim;
    findPlant(sim, 8000);
    sim.p.connected = false;
    sim.begin(findSettings());
    sim.w.allowFind(true);
    sim.run(20000);
    CHECK(sim.popped(Cause::NO_CURRENT));
    CHECK(sim.w.posState() == PosState::UNKNOWN && sim.w.state() == WinState::IDLE);
    sim.run(FIND_RETRY_MS);
    CHECK(sim.popped(Cause::NO_CURRENT));                     // 또 해 봄
    CHECK(sim.w.state() != WinState::FAULT);
    sim.p.connected = true;
    sim.run(FIND_RETRY_MS);
    runFind(sim, 400000);
    CHECK(sim.w.posState() == PosState::VALID);
    CHECK_NEAR(sim.p.u, 8000, 40);
    // 내려온 뒤 올라가지 못함: 다음에 처음 자리로
    Sim b;
    findPlant(b, 8000);
    b.begin(findSettings());
    b.w.allowFind(true);
    while (b.p.u > 0 && b.now < 300000) b.step();
    b.p.connected = false;
    b.run(20000);
    CHECK(b.popped(Cause::NO_CURRENT) && b.w.posState() == PosState::UNKNOWN);
    b.p.connected = true;
    b.run(FIND_RETRY_MS);
    runFind(b, 400000);
    CHECK_NEAR(b.p.u, 8000, 40);
}

static void test_find_overload_stops() {
    Sim sim;
    findPlant(sim, 8000);
    sim.begin(findSettings());
    sim.w.allowFind(true);
    sim.run(20000);
    sim.p.loadMa = 6000;
    CHECK(sim.runUntil(WinState::FAULT, 3000));
    CHECK(sim.popped(Cause::OVERLOAD));
    sim.p.loadMa = 2000;
    sim.run(FIND_RETRY_MS * 3);
    CHECK(sim.w.state() == WinState::FAULT && sim.out.dir == 0);   // 과전류는 확인할 때까지 멈춤
    sim.w.clearFault(sim.now);
    runFind(sim, 400000);
    CHECK(sim.w.posState() == PosState::VALID);                    // 확인하면 다시 찾음
}

static void test_find_user_stop_and_job() {
    // 사용자가 세우면 스스로 다시 시작하지 않고, 새 목표는 받는다
    Sim sim;
    findPlant(sim, 8000);
    sim.begin(findSettings());
    sim.w.allowFind(true);
    sim.run(10000);
    sim.w.stop(sim.now);
    double u = sim.p.u;
    sim.run(FIND_RETRY_MS * 2);
    CHECK(sim.w.state() == WinState::IDLE && sim.p.u == u);
    sim.move(6000);
    sim.run(100);
    CHECK(!sim.w.finding());
    runFind(sim, 400000);
    CHECK_NEAR(sim.p.u, 6000, 20);
    // 찾는 중에 넣은 목표가 이긴다
    Sim b;
    findPlant(b, 8000);
    b.begin(findSettings());
    b.w.allowFind(true);
    b.run(10000);
    b.move(5000);
    runFind(b, 400000);
    CHECK_NEAR(b.p.u, 5000, 20);
}

static void test_stop_temp_only() {
    Sim sim;
    findPlant(sim, 0);
    sim.begin(findSettings());
    sim.move(6000, JobSource::TEMP_CONTROL);
    runFind(sim, 200000);
    sim.move(12000, JobSource::TEMP_CONTROL);
    sim.run(10000);
    sim.w.stopTemp(sim.now);
    double u = sim.p.u;
    sim.run(5000);
    CHECK(sim.w.state() == WinState::IDLE && sim.p.u == u && u > 6500 && u < 11000);
    sim.move(12000);                                          // 사람이 넣은 이동은 세우지 않는다
    sim.run(5000);
    sim.w.stopTemp(sim.now);
    runFind(sim, 200000);
    CHECK_NEAR(sim.p.u, 12000, 20);
}

int main() {
    RUN(test_find_returns_to_place);
    RUN(test_find_below_home_goes_home);
    RUN(test_find_needs_motor_times);
    RUN(test_find_with_sensor);
    RUN(test_find_estop_resumes);
    RUN(test_find_retries_without_current);
    RUN(test_find_overload_stops);
    RUN(test_find_user_stop_and_job);
    RUN(test_stop_temp_only);
    RUN(test_settings_basics);
    RUN(test_defaults_50w);
    RUN(test_defaults_300w);
    RUN(test_power_on_waits);
    RUN(test_homing_then_target_above);
    RUN(test_homing_then_target_below_sensor_point);
    RUN(test_move_and_reverse_wait);
    RUN(test_down_ratio);
    RUN(test_close_and_reopen);
    RUN(test_limit_near_top_is_arrival);
    RUN(test_limit_below_near_top_resync);
    RUN(test_calibration_limit_release);
    RUN(test_open_from_bottom_limit_release);
    RUN(test_overload_during_limit_release);
    RUN(test_no_release_from_middle);
    RUN(test_sensor_stuck_on_homing_continues);
    RUN(test_close_when_unknown_and_already_closed);
    RUN(test_upper_limit);
    RUN(test_start_glitch_not_limit);
    RUN(test_overload_backoff);
    RUN(test_no_current);
    RUN(test_limit_early_top_resync);
    RUN(test_limit_early_bottom_side_resync);
    RUN(test_down_move_ignores_stop);
    RUN(test_timeout);
    RUN(test_estop);
    RUN(test_stop_alert);
    RUN(test_calibration_with_sensor);
    RUN(test_calibration_without_sensor);
    RUN(test_calibration_drift);
    RUN(test_drift_applied);
    RUN(test_calibration_drift_reaches_bottom);
    RUN(test_calibration_stopped_in_pause);
    RUN(test_calibration_refused_with_limit);
    RUN(test_calibration_stopped);
    RUN(test_sensor_dies_while_moving);
    RUN(test_sensor_wire_broken_found_at_bottom);
    RUN(test_no_sensor_decided_at_bottom);
    RUN(test_sensorless_homing);
    RUN(test_no_rehome);
    RUN(test_limit_backup_from_bottom);
    RUN(test_new_target_same_direction);
    RUN(test_close_on_unknown_then_target);
    RUN(test_relay_selftest_and_engage);
    RUN(test_relay_selftest_detects_shorted_fet);
    RUN(test_relay_no_engage_keeps_trying);
    RUN(test_relay_welded_keeps_running);
    RUN(test_relay_release_without_hold);
    RUN(test_current_monitor);
    return finish();
}
