// 화면 글자, 에러 저장, 센서 판정, 온도 센서 변환, Dispatcher(온도제어 연결 포함)를 PC에서 시험한다.
#include <cstring>
#include <cmath>
#include "../minitest.h"
#include "../../io_Format.h"
#include "../../ErrorLog.h"
#include "../../ctl_Safety.h"
#include "../../app_TempConv.h"
#include "../../app_Dispatcher.h"
#include "../../dev_Sim.h"
#include "../../Settings.h"
#include "../../Clock.h"

static bool eq(const char* a, const char* b) {
    bool ok = std::strcmp(a, b) == 0;
    if (!ok) std::printf("    got [%s] want [%s]\n", a, b);
    return ok;
}

static WindowStatus idleWin(PosState ps, cs_t pos, cs_t maxPos, cs_t home = 0) {
    WindowStatus w = {};
    w.state = WinState::IDLE;
    w.posState = ps;
    w.pos = pos;
    w.home = home;
    w.maxPos = maxPos;
    w.limit = maxPos;
    w.target = CS_EMPTY;
    return w;
}

// ------------------------------------------------------------
static void test_format_values() {
    char b[24];
    Fmt::secs(b, 18234, 5); CHECK(eq(b, "182.5"));
    Fmt::secs(b, 18224, 5); CHECK(eq(b, "182.0"));
    Fmt::secs(b, 4500, 5);  CHECK(eq(b, " 45.0"));
    Fmt::secs(b, CS_EMPTY, 5); CHECK(eq(b, "---.-"));
    Fmt::secs2(b, 16352); CHECK(eq(b, "163.52"));
    Fmt::pct4(b, 496); CHECK(eq(b, "49.6"));
    Fmt::pct4(b, 5);   CHECK(eq(b, " 0.5"));
    Fmt::pct4(b, 999); CHECK(eq(b, "99.9"));
    Fmt::pct4(b, PCT_UNKNOWN); CHECK(eq(b, "--.-"));
    Fmt::amps(b, 2140); CHECK(eq(b, "2.1A"));
    Fmt::temp4(b, 255); CHECK(eq(b, "25.5"));
    Fmt::temp4(b, 50);  CHECK(eq(b, " 5.0"));
    Fmt::temp4(b, -150); CHECK(eq(b, "-9.9"));             // 표시만 -9.9
    Fmt::temp4(b, 1234); CHECK(eq(b, "99.9"));
    Fmt::buildDate(b, "Oct  9 2026", "19:47:12"); CHECK(eq(b, "2026-10-09 19:47"));
    Fmt::splashTop(b, "WIN CTRL", 0, 9); CHECK(eq(b, "WIN CTRL   00.09"));
    Fmt::splashTop(b, "WIN CTRL", 0, 90); CHECK(eq(b, "WIN CTRL   00.90"));
    Fmt::splashTop(b, "WIN CTRL", 1, 1);  CHECK(eq(b, "WIN CTRL   01.01"));
    Fmt::splashTop(b, "WIN CTRL", 1, 0); CHECK(eq(b, "WIN CTRL   01.00"));
    Fmt::splashTop(b, "WIN CTRL", 1, 12); CHECK(eq(b, "WIN CTRL   01.12"));

    // 위치는 백분율로만 (스펙 3절): 0.0 CLOSE(bottom), 1.0 = home, 99.9 = top
    CHECK(Fmt::winPct(idleWin(PosState::VALID, 2000, 15000, 2000)) == 10);
    CHECK(Fmt::winPct(idleWin(PosState::VALID, 8000, 15000, 2000)) == 466);
    CHECK(Fmt::winPct(idleWin(PosState::VALID, 0, 18300)) == PCT_CLOSE);   // home = bottom이면 CLOSE
    CHECK(Fmt::winPct(idleWin(PosState::VALID, 9000, 18300)) == 496);
    CHECK(Fmt::winPct(idleWin(PosState::VALID, 18300, 18300)) == 999);
    CHECK(Fmt::winPct(idleWin(PosState::CLOSED, 0, 18300)) == PCT_CLOSE);
    CHECK(Fmt::winPct(idleWin(PosState::UNKNOWN, 0, 18300)) == PCT_UNKNOWN);
}

// 작은 글씨 화면 (스펙 7절)
static void test_format_small() {
    char l[24];
    WindowStatus w = idleWin(PosState::VALID, 9000, 18300);
    {
        char r0[17], r1[17];
        Fmt::notSetLines(r0, r1, 3); CHECK(eq(r0, "MOTOR NOT SET 12")); CHECK(eq(r1, "USE DEFAULT PUSH"));
        Fmt::notSetLines(r0, r1, 1); CHECK(eq(r0, "MOTOR NOT SET 1 "));
        Fmt::notSetLines(r0, r1, 2); CHECK(eq(r0, "MOTOR NOT SET  2"));
        // 기본 구성 경고 (2026-11-28)
        Fmt::basicLines(r0, r1, Fmt::BASIC_MC, 0, false);
        CHECK(eq(r0, "NO MAIN MC      ")); CHECK(eq(r1, "NO POWER CUT   >"));
        Fmt::basicLines(r0, r1, Fmt::BASIC_HOME, 3, false); CHECK(eq(r0, "NO HOME SENSOR  "));
        CHECK(eq(r1, "POS BY TIME    >"));
        Fmt::basicLines(r0, r1, Fmt::BASIC_HOME, 2, false); CHECK(eq(r0, "NO HOME SENS 2  "));
        Fmt::basicLines(r0, r1, Fmt::BASIC_TEMP, 0, true);
        CHECK(eq(r0, "NO TEMP SENSOR  ")); CHECK(eq(r1, "MANUAL ONLY   OK"));
    }
    Fmt::smallLine(l, w, 2, Cause::NONE); CHECK(eq(l, "2 49.6          "));
    w = idleWin(PosState::CLOSED, 0, 18000);
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 CLOSE         "));
    w = idleWin(PosState::UNKNOWN, 0, 18000);
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 --.-         ?"));

    w = idleWin(PosState::VALID, 9000, 18300);
    w.state = WinState::MOVING; w.dir = 1; w.target = 18300;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 49.6>99.9    ^"));
    w.target = -1; w.dir = -1;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 49.6>CLOSE   v"));

    w.state = WinState::REVERSE_WAIT; w.dir = 0; w.nextDir = -1;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(l[15] == 'v');          // 전환 정지 중에는 다음 방향

    w = idleWin(PosState::VALID, 18300, 18300);
    w.state = WinState::LIMIT;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 99.9         L"));

    w.state = WinState::FAULT; w.fault = Cause::OVERLOAD;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 ERR OVERLOAD !"));

    w = idleWin(PosState::UNKNOWN, 0, 18300);
    w.state = WinState::HOMING; w.dir = -1; w.target = 9000;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 HOME >49.6   v"));

    w.state = WinState::CALIBRATING; w.dir = 1; w.cal.elapsed = 6350;
    Fmt::smallLine(l, w, 1, Cause::NONE); CHECK(eq(l, "1 CAL  63.5s   ^"));

    w = idleWin(PosState::VALID, 9000, 18300);
    Fmt::smallLine(l, w, 1, Cause::HOME_SENSOR); CHECK(eq(l, "1 ERR SENSOR    "));
}

// 큰 글씨와 가로 두 배 숫자
static void test_format_big() {
    char r0[17], r1[17];
    std::memset(r0, ' ', 16); std::memset(r1, ' ', 16); r0[16] = r1[16] = 0;
    int8_t dec = Fmt::bigNumber(r0, r1, 287);
    // 2: " UR" / "LB ", 8: "LUR" / "LBR" (U 위아래, B 아래 가로획), 아랫줄 소수점과 소수 자리 반쪽 둘
    const char want0[10] = { ' ', Fmt::G_BOTH, Fmt::G_VR, Fmt::G_VL, Fmt::G_BOTH, Fmt::G_VR, ' ', ' ', ' ', 0 };
    const char want1[10] = { Fmt::G_VL, Fmt::G_BOT, ' ', Fmt::G_VL, Fmt::G_BOT, Fmt::G_VR, '.',
                             Fmt::G_DEC, (char)(Fmt::G_DEC + 1), 0 };
    CHECK(dec == 7);
    CHECK(std::memcmp(r0, want0, 9) == 0);
    CHECK(std::memcmp(r1, want1, 9) == 0);
    CHECK(r0[10] == ' ' && r1[10] == ' ');                      // 오른쪽은 건드리지 않음
    // 소수 자리는 가로 두 배 숫자를 한 줄 내린 것
    uint8_t D[8], W[8];
    Fmt::bigDecHalf(7, 0, D); Fmt::wideHalf(7, 0, W);
    CHECK(D[0] == 0 && std::memcmp(D + 1, W, 7) == 0);
    Fmt::bigNumber(r0, r1, 55);                                 // 10 아래는 앞자리를 비운다
    CHECK(r0[0] == ' ' && r0[1] == ' ' && r0[2] == ' ' && r1[0] == ' ');
    CHECK(Fmt::bigNumber(r0, r1, PCT_UNKNOWN) == -1);
    CHECK(r0[1] == Fmt::G_BOT && r0[0] == ' ' && r1[1] == ' ');
    Fmt::bigDecHalf(-1, 0, D);                                  // 모름: 소수 자리도 가운데 획만
    CHECK(D[4] == 0x0F && D[1] == 0 && D[7] == 0);

    // 가로 두 배 숫자: 9x7 점, 맨 왼쪽 줄과 맨 아래 줄은 빈다
    for (uint8_t d = 0; d < 10; d++) {
        uint8_t L[8], R[8];
        Fmt::wideHalf(d, 0, L); Fmt::wideHalf(d, 1, R);
        bool ok = L[7] == 0 && R[7] == 0;
        for (uint8_t y = 0; y < 8; y++) if (L[y] & 0x10) ok = false;
        CHECK(ok);
    }
    uint8_t L[8], R[8];
    Fmt::wideHalf(8, 0, L); Fmt::wideHalf(8, 1, R);
    CHECK(L[0] == 0x0F && R[0] == 0x1F);                        // 가로획 1점 (윗줄 9점)
    CHECK(L[1] == 0x0C && R[1] == 0x03);                        // 세로획 2점

    // 숫자 칸 나누기: 이미 있는 숫자는 그 칸에 둔다
    Fmt::WideSlots s = { { -1, -1, -1, -1 } };
    bool need[10] = {};
    Fmt::wideNeed(need, 496); Fmt::wideNeed(need, 999);
    Fmt::wideAssign(s, need);
    CHECK(s.digit[0] == 4 && s.digit[1] == 9 && s.digit[2] == -1);
    bool need2[10] = {};
    Fmt::wideNeed(need2, 355); Fmt::wideNeed(need2, 999);
    Fmt::wideAssign(s, need2);
    CHECK(s.digit[1] == 9 && (s.digit[0] == 3 || s.digit[2] == 3) && (s.digit[0] == 5 || s.digit[2] == 5));

    char l[17];
    Fmt::WideSlots t = { { 4, 9, -1, -1 } };
    Fmt::wideLine(l, 1, 496, t, false, ">35.5 v");
    const char wl[17] = { '1', ' ', 8, 9, 10, 11, '.', '6', ' ', '>', '3', '5', '.', '5', ' ', 'v', 0 };
    CHECK(std::memcmp(l, wl, 16) == 0);
    Fmt::wideLine(l, 2, 50, t, false, "CLOSE");                   // 5.0: 앞자리 비움, 5는 칸이 없어 작게
    CHECK(l[2] == ' ' && l[3] == ' ' && l[4] == '5' && l[6] == '.' && l[7] == '0');
    Fmt::wideLine(l, 1, 496, t, true, nullptr);                   // 고른 창: 번호 옆에 *
    CHECK(l[0] == '1' && l[1] == '*' && l[2] == 8 && l[7] == '6');
}

// ------------------------------------------------------------
static void test_error_log() {
    ErrorLog log;
    CHECK(log.add(1, Cause::OVERLOAD, 3, 100));
    CHECK(!log.add(1, Cause::OVERLOAD, 3, 120));            // 같은 창 같은 원인 미확인: 추가 안 함
    CHECK(log.add(2, Cause::OVERLOAD, 3, 130));
    CHECK(log.count() == 2);
    ErrorEntry e;
    CHECK(log.ackOldest(e) && e.window == 1);
    CHECK(log.add(1, Cause::OVERLOAD, 3, 140));             // 확인 뒤에는 다시 추가
    CHECK(log.hasAny(1, Cause::OVERLOAD));
    CHECK(log.newest(0).uptimeS == 140);

    // 가득 차면 확인한 것 중 가장 오래된 것부터
    ErrorLog full;
    for (uint8_t i = 0; i < ERROR_LOG_SIZE; i++) full.add((uint8_t)(i % 3), (Cause)(1 + i / 3), 1, i);
    CHECK(full.count() == ERROR_LOG_SIZE);
    full.ackOldest(e); full.ackOldest(e);
    full.add(0, Cause::TEMP_BAD, 1, 99);
    CHECK(full.count() == ERROR_LOG_SIZE);
    CHECK(full.newest(0).cause == Cause::TEMP_BAD);
    int acked = 0;
    for (uint8_t i = 0; i < full.count(); i++) if (full.at(i).acked) acked++;
    CHECK(acked == 1);
}

// ------------------------------------------------------------
static void test_sensor_filter() {
    SensorFilter f;
    f.begin(0);
    uint32_t t = 0;
    for (; t < 90; t += 10) f.update(true, t);
    CHECK(f.value() == SensorState::UNKNOWN);               // 0.1초가 안 됨
    for (; t <= 110; t += 10) f.update(true, t);
    CHECK(f.value() == SensorState::PRESENT);
    f.update(false, t); t += 10;                             // 한 번 튐: 무시
    f.update(true, t);  t += 10;
    CHECK(f.value() == SensorState::PRESENT);
    for (uint32_t e = t + 110; t <= e; t += 10) f.update(false, t);
    CHECK(f.value() == SensorState::ABSENT);
}

// ------------------------------------------------------------
static void test_temp_conv() {
    TempSettings ts;
    SettingsRules::defaultsTemp(ts);
    CHECK(TempConv::toTemp(4000, ts) == 0);
    CHECK(TempConv::toTemp(20000, ts) == 500);
    CHECK(TempConv::toTemp(12000, ts) == 250);
    ts.offset = -7;
    CHECK(TempConv::toTemp(12000, ts) == 243);
    CHECK(TempConv::toTemp(100000, ts) == 1500);
}

// ------------------------------------------------------------
//  Dispatcher: 가짜 개폐기 두 대와 릴레이 전압
// ------------------------------------------------------------
struct Plant {
    double u = 0, top = 20000, sensorAt = 1000;
    int32_t current(int8_t dir, uint16_t duty) const {
        if (dir == 0 || duty == 0) return 0;
        if (dir > 0 && u >= top) return 0;
        if (dir < 0 && u <= 0) return 0;
        return 2000 * (duty < 200 ? 200 : duty) / 1000 + 400;
    }
    void step(int8_t dir, uint16_t duty) {
        double d = duty / 1000.0;
        if (dir > 0) { u += d; if (u > top) u = top; }
        if (dir < 0) { u -= d; if (u < 0) u = 0; }
    }
};

struct DSim {
    Dispatcher d;
    Plant p[2];
    ControlOutputs out = {};
    uint32_t now = 0;
    int32_t estopMv = 24000;
    int32_t tempUa = 0;
    uint32_t clockS = 0;          // 0 = 시계 없음
    bool relayStuck = false;
    void step() {
        ControlInputs in = {};
        in.now = now;
        in.clockS = clockS ? clockS + now / 1000 : 0;
        for (int i = 0; i < 2; i++) {
            in.currentMa[i] = p[i].current(out.dir[i], out.duty[i]);
            in.sensor[i] = p[i].u < p[i].sensorAt ? SensorState::PRESENT : SensorState::ABSENT;
        }
        in.relayMv = (out.fetA && out.fetB) || relayStuck ? 24000 : 0;
        in.estopMv = estopMv;
        in.tempUa = tempUa;
        out = d.step(in);
        for (int i = 0; i < 2; i++) p[i].step(out.dir[i], out.duty[i]);
        now += CONTROL_PERIOD_MS;
    }
    void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += CONTROL_PERIOD_MS) step(); }
};

static Settings baseSettings() {
    Settings s;
    SettingsRules::defaults(s);
    for (int i = 0; i < 2; i++) {
        WindowSettings& w = s.win[i];
        // bottom → top 200초, 센서 지점 10초, 되내림 1.5초 → 원점 시간 8.5초
        w.upTime = 20000; w.downTime = 20000; w.backoff = 150; w.sensorRun = 1000;
        w.iMaxUp = 3250; w.iMaxDn = 3250; w.homeSensAuto = true;
        SettingsRules::recomputeHomeTime(w);
    }
    s.relayUse = true;            // 이 시험들은 MC와 온도 센서가 있는 구성
    s.temp.sensorAuto = true;
    return s;
}

static void test_dispatcher_boot_and_move() {
    DSim s;
    Settings st = baseSettings();
    s.tempUa = 12000;
    s.d.begin(Model::W50, st, 0);
    Job j = {};
    j.type = JobType::MOVE; j.source = JobSource::ENCODER; j.window = 0; j.target = 5000;
    CHECK(!s.d.job(j, s.now));                               // 점검 전에는 받지 않음
    s.run(2100);
    CHECK(s.d.bootDone());
    Status status;
    s.d.fillStatus(status);
    CHECK(status.win[0].sensorFound && status.win[1].sensorFound);   // 하한에 있어 입력이 ON
    CHECK(status.temp.found && status.temp.valid && status.temp.temp == 250);
    CHECK(!status.relayFault);

    // 메뉴 안에서는 온도제어가 멈춘다 (설정 온도 28.0, 현재 25.0이라 원래는 CLOSE를 넣음)
    Alert menu = { AlertType::MENU_ENTER, 0xFF, Cause::NONE };
    s.d.alert(menu, s.now);
    CHECK(s.d.job(j, s.now));
    s.run(80000);
    s.d.fillStatus(status);
    CHECK(status.win[0].state == WinState::IDLE);
    CHECK(status.win[0].posState == PosState::VALID);
    CHECK_NEAR(status.win[0].pos, 5000, 5);
    CHECK(status.win[1].posState == PosState::UNKNOWN);      // 온도제어가 움직이지 않음
    CHECK(status.temp.paused);
    s.run(RELAY_HOLD_MS + 500);
    CHECK(s.out.fetA == false && s.out.fetB == false);       // 멈추고 10초 지나면 MC를 뗀다
}

static void test_dispatcher_estop_and_relay() {
    DSim s;
    Settings st = baseSettings();
    st.temp.sensorAuto = false;
    s.d.begin(Model::W50, st, 0);
    s.run(3100);
    Job j = {};
    j.type = JobType::MOVE; j.source = JobSource::ENCODER; j.window = 1; j.target = 8000;
    CHECK(s.d.job(j, s.now));
    s.run(5000);
    Status status;
    s.d.fillStatus(status);
    CHECK(isMovingState(status.win[1].state));
    s.estopMv = 0;
    s.run(50);
    s.d.fillStatus(status);
    CHECK(status.estop && status.win[1].state == WinState::ESTOP);
    CHECK(s.out.dir[1] == 0);
    s.run(200);
    CHECK(s.out.fetA == false && s.out.fetB == false);       // 비상정지는 유지 시간 없이 MC를 뗀다
    s.estopMv = 24000;
    s.run(900);
    s.d.fillStatus(status);
    CHECK(status.estop && status.win[1].state == WinState::ESTOP);   // 풀림은 1초 이어져야 받는다
    s.run(200);
    s.d.fillStatus(status);
    CHECK(!status.estop && status.win[1].state == WinState::IDLE);   // 위치 찾기를 허락하기 전(모드를 모름)에는 그대로
    s.run(2000);
    s.d.fillStatus(status);
    CHECK(status.win[1].state == WinState::IDLE);

    // MC 접점 융착: 경고만 내고 두 창 모두 그대로 운전한다. 시도할 때마다 경고 (2026-11-28)
    DSim r;
    r.relayStuck = true;
    r.d.begin(Model::W300, st, 0);
    r.run(3100);
    r.d.fillStatus(status);
    CHECK(status.relayFault);
    CHECK(status.win[0].state != WinState::FAULT && status.win[1].state != WinState::FAULT);
    CHECK(status.eventCount == 1 && status.events[0].window == 0 && status.events[0].cause == Cause::RELAY);
    Job mv = {};
    mv.type = JobType::MOVE; mv.source = JobSource::ENCODER; mv.window = 0; mv.target = 3000;
    CHECK(r.d.job(mv, r.now));
    r.run(3000);
    CHECK(r.out.dir[0] != 0);                                // 구동한다
    r.d.fillStatus(status);
    CHECK(status.eventCount >= 2 && status.events[1].cause == Cause::RELAY);   // 이번 시도의 경고

    // MC가 붙지 않음(24V가 안 감): 경고를 내고 구동은 시도한다. 전류가 없으니 무전류 경고로 끝난다
    struct NoEngage : DSim {
        void stepNo() {
            ControlInputs in = {};
            in.now = now;
            in.relayMv = 0;
            in.estopMv = 24000;
            out = d.step(in);
            now += CONTROL_PERIOD_MS;
        }
    } ne;
    ne.d.begin(Model::W300, st, 0);
    for (int i = 0; i < 310; i++) ne.stepNo();
    Job mv2 = mv;
    CHECK(ne.d.job(mv2, ne.now));
    bool drove = false;
    for (int i = 0; i < 1500; i++) { ne.stepNo(); if (ne.out.dir[0] != 0) drove = true; }
    CHECK(drove);
    ne.d.fillStatus(status);
    bool relayEv = false, noCurr = false;
    for (uint32_t k = 0; k < status.eventCount && k < EVENT_RING_SIZE; k++) {
        if (status.events[k].cause == Cause::RELAY) relayEv = true;
        if (status.events[k].cause == Cause::NO_CURRENT) noCurr = true;
    }
    CHECK(relayEv && noCurr);
    CHECK(status.win[0].state != WinState::FAULT);
}

static void test_dispatcher_temp_lost() {
    DSim s;
    Settings st = baseSettings();
    s.tempUa = 12000;
    s.d.begin(Model::W50, st, 0);
    s.run(3100);
    s.tempUa = 500;                                           // 끊김
    s.run(900);
    Status status;
    s.d.fillStatus(status);
    CHECK(status.temp.valid);                                 // 1초 전에는 그대로
    s.run(200);
    s.d.fillStatus(status);
    CHECK(!status.temp.valid);
    CHECK(status.eventCount >= 1 && status.events[(status.eventCount - 1) % EVENT_RING_SIZE].cause == Cause::TEMP_LOST);
    s.tempUa = 12000;
    s.run(100);
    s.d.fillStatus(status);
    CHECK(status.temp.valid);
}

// 온도제어의 10초 기록: 시각, 설정, 창, 수동 표시. 판단은 10초마다, 6분 모인 뒤부터 (2026-12-20 "반응 보고 다시")
static void test_dispatcher_temp_records() {
    DSim s;
    Settings st = baseSettings();
    s.tempUa = 12000;                                         // 25.0도
    s.clockS = Clock::toSeconds({ 2026, 12, 4, 12, 0, 0 });
    s.d.begin(Model::W50, st, 0);
    s.run(2100);
    TempRec r;
    while (s.d.takeTempRec(r)) {}
    s.run(10000);
    CHECK(s.d.takeTempRec(r));
    CHECK(!s.d.takeTempRec(r));                               // 한 번만
    CHECK(r.time >= s.clockS && r.time < s.clockS + 20);
    CHECK(fabsf(r.Tm - 25.0f) < 0.01f && r.setT == st.temp.setT);
    CHECK(!(r.flags & 1) && (r.flags & 32) && !(r.flags & 64));   // 아직 6분 안 됨, RTC, 움직이지 않음
    CHECK((r.mode >> 4) == TEMP_STEP_VERSION && (r.mode & 3) == 0);
    CHECK((r.win[0] & 1) && ((r.win[0] >> 1) & 3) == (uint8_t)PosState::UNKNOWN);

    // 10초마다 한 건, 6분이 모이면 돌아감 (flags 1)
    unsigned n = 0, ready = 0;
    for (int k = 0; k < 36; k++) { s.run(10000); while (s.d.takeTempRec(r)) { n++; if (r.flags & 1) ready++; } }
    CHECK(n == 36 && ready >= 1 && ready <= 3);

    // 설정을 바꾸면 다음 10초 단계부터 새 설정
    Settings st2 = st;
    st2.temp.setT = 200;
    s.d.settingsChanged(st2, 0, 0);
    s.run(10000);
    CHECK(s.d.takeTempRec(r) && (r.flags & 1) && r.setT == 200);

    // 수동이면 멈춤 표시
    Alert man = { AlertType::MODE_MANUAL, 0xFF, Cause::NONE };
    s.d.alert(man, s.now);
    s.run(10000);
    CHECK(s.d.takeTempRec(r) && (r.flags & 128) && (r.mode & 1));
    Status status;
    s.d.fillStatus(status);
    CHECK(status.temp.paused && status.temp.nextS == 0);
}

// 위치 동기 잡(양쪽), LINK, 수동과 자동 (스펙 7절, 9절)
static void test_dispatcher_sync_and_modes() {
    DSim s;
    Settings st = baseSettings();
    st.win[1].link = false;                                  // 창2는 온도제어에서 빠짐
    s.tempUa = 12000;                                         // 25.0도, 설정 28.0도라 온도제어는 닫으려 함
    s.d.begin(Model::W50, st, 0);
    Alert man = { AlertType::MODE_MANUAL, 0xFF, Cause::NONE };
    s.d.alert(man, s.now);
    s.run(2100);
    CHECK(s.d.bootDone());

    Job j = {};
    j.type = JobType::MOVE; j.source = JobSource::ENCODER; j.window = JOB_BOTH;
    j.bothMask = 3; j.target = 5000; j.target2 = 8000;
    CHECK(s.d.job(j, s.now));
    s.step();
    Status status;
    s.d.fillStatus(status);
    CHECK(isMovingState(status.win[0].state) && isMovingState(status.win[1].state));   // 같은 주기에 둘 다
    s.run(150000);
    s.d.fillStatus(status);
    CHECK_NEAR(status.win[0].pos, 5000, 5);
    CHECK_NEAR(status.win[1].pos, 8000, 5);
    CHECK(status.temp.manual && status.temp.paused);
    s.run(70000);                                             // 수동이라 온도제어가 움직이지 않음
    s.d.fillStatus(status);
    CHECK_NEAR(status.win[0].pos, 5000, 5);

    // 양쪽 잡의 -1은 CLOSE, 마스크에 없는 창은 그대로
    j.bothMask = 1; j.target = -1; j.target2 = 0;
    CHECK(s.d.job(j, s.now));
    s.run(80000);
    s.d.fillStatus(status);
    CHECK(status.win[0].posState == PosState::CLOSED);
    CHECK_NEAR(status.win[1].pos, 8000, 5);

    // 자동: LINK가 켜진 창만 움직인다 (창1은 닫혀 있어 그대로, 창2는 LINK 꺼짐)
    j.bothMask = 1; j.target = 5000;
    CHECK(s.d.job(j, s.now));
    s.run(60000);
    Alert aut = { AlertType::MODE_AUTO, 0xFF, Cause::NONE };
    s.d.alert(aut, s.now);
    s.run(130000);
    s.d.fillStatus(status);
    CHECK(!status.temp.manual);
    CHECK(status.win[0].pos < 5000 || status.win[0].posState == PosState::CLOSED);
    CHECK_NEAR(status.win[1].pos, 8000, 5);
}

// ------------------------------------------------------------
//  UI 시험 빌드의 가짜 개폐기 (dev_Sim.h)로 실제 흐름이 끝까지 도는지
// ------------------------------------------------------------
static void test_uisim_plant() {
    Dispatcher d;
    Settings st;
    SettingsRules::defaults(st);                              // 빈 설정: 처음 켠 보드와 같음
    st.relayUse = true;                                       // UI 시험 빌드는 가짜 MC와 온도 센서가 있음
    st.temp.sensorAuto = true;
    SimWindow w[2];
    bool fetA = false, fetB = false;
    ControlOutputs out = {};
    uint32_t now = 0;
    d.begin(Model::W50, st, now);
    auto run = [&](uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += CONTROL_PERIOD_MS) {
            ControlInputs in = {};
            in.now = now;
            for (int i = 0; i < 2; i++) {
                w[i].step(out.dir[i], out.duty[i], CONTROL_PERIOD_MS);
                in.currentMa[i] = w[i].currentMa(out.dir[i], out.duty[i]);
                in.sensor[i] = w[i].sensorOn() ? SensorState::PRESENT : SensorState::ABSENT;
            }
            in.relayMv = (fetA && fetB) ? SIM_24V_MV : 0;
            in.estopMv = SIM_24V_MV;
            in.tempUa = SIM_TEMP_UA;
            out = d.step(in);
            fetA = out.fetA; fetB = out.fetB;
            now += CONTROL_PERIOD_MS;
        }
    };
    run(3000);
    CHECK(d.bootDone());
    Status status;
    d.fillStatus(status);
    CHECK(!status.relayFault && !status.estop);
    CHECK(status.temp.valid && status.temp.temp == 250);

    Job j = {};
    j.type = JobType::CALIBRATE; j.source = JobSource::ENCODER; j.window = 0;
    CHECK(d.job(j, now));
    run(250000);                                              // 왕복 두 번과 흘러내림 재기의 쉬는 30초 (2026-12-10)
    d.fillStatus(status);
    CHECK(status.win[0].cal.phase == CalPhase::DONE);
    CHECK(!status.win[0].cal.outOfRange);
    CHECK_NEAR(status.win[0].cal.upTime, SIM_TRAVEL_CS, 3);
    CHECK_NEAR(status.win[0].cal.upTime2, SIM_TRAVEL_CS, 3);
    CHECK(status.win[0].cal.pauses == CAL_PAUSE_COUNT);
    CHECK(status.win[0].state == WinState::IDLE);
    CHECK(w[0].pos() == 0);
}

// 기본 구성 (2026-11-28): 설정이 없으면 MC 없음, 원점 센서 없음, 온도 센서 없음
static void test_basic_config() {
    Settings st;
    SettingsRules::defaults(st);
    CHECK(!st.relayUse && !st.basicAcked);
    CHECK(!st.win[0].homeSensAuto && !st.win[1].homeSensAuto && !st.temp.sensorAuto);
    CHECK(SettingsRules::valid(st));

    // MC 없음: 자가 점검 없이 2초 뒤 부팅 끝, FET는 켜지 않고 MC 뒤 전압이 없어도 구동한다
    DSim s;
    s.tempUa = 12000;                                          // 센서가 달려 있어도 끔이면 쓰지 않음
    s.p[0].u = 2000;                                           // 반쯤 열린 창
    s.d.begin(Model::W50, st, 0);
    s.run(TEMP_DETECT_MS + 20);
    CHECK(s.d.bootDone());
    Status status;
    s.d.fillStatus(status);
    CHECK(!status.relayUse && !status.relayFault && !status.temp.found);
    Job j = {};
    j.type = JobType::CLOSE; j.source = JobSource::ENCODER; j.window = 0;
    CHECK(s.d.job(j, s.now));
    s.run(2000);
    CHECK(s.out.dir[0] < 0);
    CHECK(!s.out.fetA && !s.out.fetB);
    s.run(30000);
    s.d.fillStatus(status);
    CHECK(status.win[0].posState == PosState::CLOSED && status.win[0].state == WinState::IDLE);
    CHECK(status.eventCount == 0);                              // MC 고장이 나지 않음

    // MC 뒤 전압이 떠 있어도(GPIO6 미결선) 고장이 아님
    DSim f;
    f.relayStuck = true;
    f.d.begin(Model::W50, st, 0);
    f.run(3000);
    f.d.fillStatus(status);
    CHECK(!status.relayFault && status.win[0].state != WinState::FAULT);

    // 메뉴에서 온도 센서를 켜면 다시 켜지 않아도 지금 전류로 판단한다
    Settings on = st;
    on.temp.sensorAuto = true;
    s.d.settingsChanged(on, 0, 0);
    s.run(100);
    s.d.fillStatus(status);
    CHECK(status.temp.found && status.temp.valid && status.temp.temp == 250);
    // 센서가 없는 채로 켜면 없음
    DSim n;
    n.d.begin(Model::W50, st, 0);
    n.run(2500);
    n.d.settingsChanged(on, 0, 0);
    n.run(100);
    n.d.fillStatus(status);
    CHECK(!status.temp.found);

    // MC 있음으로 바꾸면 자가 점검부터 하고, 그동안은 구동하지 않는다
    Settings mc = on;
    mc.relayUse = true;
    s.d.settingsChanged(mc, 0, 0);
    j.type = JobType::MOVE; j.window = 1; j.target = 3000;
    CHECK(s.d.job(j, s.now));
    s.run(100);
    CHECK(s.out.dir[1] == 0);
    s.run(3000);
    s.d.fillStatus(status);
    CHECK(status.relayUse && !status.relayFault);
    CHECK(s.out.fetA && s.out.fetB && s.out.dir[1] != 0);
}

// 저장 모양 버전 (2026-11-28): 지금 버전은 그대로, 3은 옮겨 읽고, 모르는 버전은 기본값
static void test_settings_load() {
    Settings cur = baseSettings();
    cur.basicAcked = true;
    Settings out;
    CHECK(SettingsRules::load(&cur, sizeof(cur), out) == SettingsRules::LOAD_OK);
    CHECK(out.relayUse && out.basicAcked && out.win[0].upTime == 20000);
    CHECK(SettingsRules::load(&cur, sizeof(cur) - 1, out) == SettingsRules::LOAD_NONE);

    // 3 ~ 5의 창 설정 (흘러내림 칸 없음)
    struct W5 { cs_t upTime, downTime, homeTime, backoff, sensorRun; int16_t limitPct; int32_t iMaxUp, iMaxDn;
                int16_t maxRunS; bool homeSensAuto, link; };
    auto toW5 = [](const WindowSettings& w) {
        W5 o = { w.upTime, w.downTime, w.homeTime, w.backoff, w.sensorRun, w.limitPct, w.iMaxUp, w.iMaxDn,
                 w.maxRunS, w.homeSensAuto, w.link };
        return o;
    };
    struct V3 { uint16_t version; W5 win[2]; TempSettings temp; bool clickSound; bool alarmSound; };
    V3 old;
    memset(&old, 0, sizeof(old));
    old.version = 3;
    old.win[0] = toW5(cur.win[0]); old.win[1] = toW5(cur.win[1]);
    old.temp = cur.temp; old.temp.setT = 255;
    old.clickSound = false; old.alarmSound = true;
    Settings m;
    CHECK(SettingsRules::load(&old, sizeof(old), m) == SettingsRules::LOAD_MIGRATED);
    CHECK(m.version == SETTINGS_VERSION);
    CHECK(m.win[0].upTime == 20000 && m.win[1].homeSensAuto && m.temp.setT == 255 && m.temp.sensorAuto);
    CHECK(!m.clickSound && m.alarmSound);
    CHECK(!m.relayUse && !m.basicAcked);                       // 새 항목은 기본 구성 값

    CHECK(m.vt.riseMin == 30 && m.vt.dayT == 250 && m.vt.amOpenS == 20);   // 변온관리는 기본값 (3 → 4 → 5)

    // 4 → 5: 변온관리는 경고 없이 기본값, 나머지는 그대로 (2026-12-06)
    struct V4 { uint16_t version; W5 win[2]; TempSettings temp; bool clickSound; bool alarmSound;
                bool relayUse; bool basicAcked; };
    V4 o4;
    memset(&o4, 0, sizeof(o4));
    o4.version = 4;
    o4.win[0] = toW5(cur.win[0]); o4.win[1] = toW5(cur.win[1]);
    o4.temp = cur.temp; o4.temp.setT = 230;
    o4.clickSound = true; o4.alarmSound = false; o4.relayUse = true; o4.basicAcked = true;
    CHECK(SettingsRules::load(&o4, sizeof(o4), m) == SettingsRules::LOAD_MIGRATED);
    CHECK(m.version == SETTINGS_VERSION && m.temp.setT == 230 && m.relayUse && m.basicAcked && !m.alarmSound);
    CHECK(m.vt.riseMin == 30 && m.vt.setMin == 30 && m.vt.amMin == 120 && m.vt.pmMin == 120);
    CHECK(m.vt.amHoldMin == 3 && m.vt.pmDrop == 20 && m.vt.amEarly == 200 && m.vt.eveT == 200 && m.vt.minT == 150);
    CHECK(SettingsRules::load(&o4, sizeof(o4) - 1, m) == SettingsRules::LOAD_NONE);

    // 5 → 6: 창별 하강 흘러내림이 생김. 0으로 채우고 나머지는 그대로 (2026-12-10)
    CHECK(m.win[0].driftDn == 0 && m.win[1].driftDn == 0);
    struct V5 { uint16_t version; W5 win[2]; TempSettings temp; bool clickSound; bool alarmSound;
                bool relayUse; bool basicAcked; VarTempSettings vt; };
    V5 o5;
    memset(&o5, 0, sizeof(o5));
    o5.version = 5;
    o5.win[0] = toW5(cur.win[0]); o5.win[1] = toW5(cur.win[1]);
    o5.win[1].upTime = 15000;
    o5.temp = cur.temp; o5.clickSound = true; o5.alarmSound = true; o5.relayUse = true; o5.basicAcked = true;
    o5.vt = cur.vt; o5.vt.dayT = 240;
    CHECK(SettingsRules::load(&o5, sizeof(o5), m) == SettingsRules::LOAD_MIGRATED);
    CHECK(m.version == SETTINGS_VERSION && m.win[1].upTime == 15000 && m.vt.dayT == 240 && m.relayUse);
    CHECK(m.win[0].driftDn == 0 && m.win[1].driftDn == 0);
    CHECK(SettingsRules::load(&o5, sizeof(o5) - 1, m) == SettingsRules::LOAD_NONE);
    Settings dr = cur;
    dr.win[0].driftDn = RANGE_DRIFT_MAX + 1;
    CHECK(!SettingsRules::validWindow(dr.win[0]));
    dr.win[0].driftDn = 42;
    CHECK(SettingsRules::load(&dr, sizeof(dr), m) == SettingsRules::LOAD_OK && m.win[0].driftDn == 42);
    // 6 → 7: 환기량 모양(VENT EXP)이 생김. 0으로 채우고 나머지는 그대로 (2026-12-22)
    struct V6 { uint16_t version; WindowSettings win[2]; TempSettings temp; bool clickSound; bool alarmSound;
                bool relayUse; bool basicAcked; VarTempSettings vt; };
    V6 o6;
    memset(&o6, 0, sizeof(o6));
    o6.version = 6;
    o6.win[0] = cur.win[0]; o6.win[1] = cur.win[1]; o6.win[0].driftDn = 37;
    o6.temp = cur.temp; o6.clickSound = true; o6.alarmSound = false; o6.relayUse = true; o6.basicAcked = true;
    o6.vt = cur.vt; o6.vt.eveT = 190;
    CHECK(SettingsRules::load(&o6, sizeof(o6), m) == SettingsRules::LOAD_MIGRATED);
    CHECK(m.version == SETTINGS_VERSION && m.ventExp == 0 && m.win[0].driftDn == 37 && m.vt.eveT == 190 && !m.alarmSound);
    CHECK(SettingsRules::load(&o6, sizeof(o6) - 1, m) == SettingsRules::LOAD_NONE);
    CHECK(SettingsRules::load(&o5, sizeof(o5), m) == SettingsRules::LOAD_MIGRATED && m.ventExp == 0);
    Settings ve = cur;
    ve.ventExp = -100;
    CHECK(SettingsRules::load(&ve, sizeof(ve), m) == SettingsRules::LOAD_OK && m.ventExp == -100);
    ve.ventExp = 101;
    CHECK(SettingsRules::load(&ve, sizeof(ve), m) == SettingsRules::LOAD_NONE);
    Settings badv = cur;
    badv.vt.amMin = 7;                                          // 5분 단위가 아님
    CHECK(SettingsRules::load(&badv, sizeof(badv), m) == SettingsRules::LOAD_NONE);
    badv = cur;
    badv.vt.amOpenS = 2;
    CHECK(!SettingsRules::validVar(badv.vt));

    old.version = 2;
    CHECK(SettingsRules::load(&old, sizeof(old), m) == SettingsRules::LOAD_NONE);
    Settings newer = cur;
    newer.version = SETTINGS_VERSION + 1;                      // 이 펌웨어보다 새 모양
    CHECK(SettingsRules::load(&newer, sizeof(newer), m) == SettingsRules::LOAD_NONE);
    Settings bad = cur;
    bad.temp.deadband = 0;                                     // 범위 밖
    CHECK(SettingsRules::load(&bad, sizeof(bad), m) == SettingsRules::LOAD_NONE);
    CHECK(SettingsRules::load(nullptr, 0, m) == SettingsRules::LOAD_NONE);
}

// 시계 계산 (RTC DS3231, 2026-11-28)
static void test_clock() {
    DateTime a = { 2026, 11, 28, 21, 40, 5 };
    uint32_t s = Clock::toSeconds(a);
    DateTime b = Clock::fromSeconds(s);
    CHECK(b.year == 2026 && b.month == 11 && b.day == 28 && b.hour == 21 && b.minute == 40 && b.second == 5);
    DateTime leap = { 2028, 2, 29, 23, 59, 59 };
    CHECK(Clock::valid(leap));
    DateTime n = Clock::fromSeconds(Clock::toSeconds(leap) + 1);
    CHECK(n.year == 2028 && n.month == 3 && n.day == 1 && n.hour == 0 && n.minute == 0 && n.second == 0);
    DateTime bad = { 2027, 2, 29, 0, 0, 0 };
    CHECK(!Clock::valid(bad));
    CHECK(Clock::daysInMonth(2026, 4) == 30 && Clock::daysInMonth(2000, 2) == 29 && Clock::daysInMonth(2100, 2) == 28);
    DateTime p;
    CHECK(Clock::parse("2026-11-28 07:05", p) && p.hour == 7 && p.minute == 5 && p.second == 0);
    CHECK(Clock::parse("2026-01-31 23:59:58", p) && p.second == 58);
    CHECK(!Clock::parse("2026-02-30 10:00", p) && !Clock::parse("12:00", p) && !Clock::parse("2023-01-01 00:00", p));
    CHECK(Clock::toSeconds({ 2000, 1, 1, 0, 0, 0 }) == 0);
}

// 상태 LED: 부팅 중 계속 켜짐, 정상은 1초에 0.1초, 에러는 0.2초 간격 (스펙 7절)
static void test_status_led() {
    Dispatcher d;
    Settings st;
    SettingsRules::defaults(st);
    d.begin(Model::W50, st, 0);
    CHECK(d.statusLedOn(0) && d.statusLedOn(550));           // 부팅 중
    uint32_t now = 0;
    for (; now < 3000; now += CONTROL_PERIOD_MS) {
        ControlInputs in = {};
        in.now = now;
        in.estopMv = SIM_24V_MV;
        in.sensor[0] = in.sensor[1] = SensorState::ABSENT;
        d.step(in);
    }
    CHECK(d.bootDone());
    CHECK(d.statusLedOn(5000) && d.statusLedOn(5090));
    CHECK(!d.statusLedOn(5100) && !d.statusLedOn(5550) && !d.statusLedOn(5999));
    d.setUnackedError(true);
    CHECK(d.statusLedOn(5200) && d.statusLedOn(5399));
    CHECK(!d.statusLedOn(5400) && !d.statusLedOn(5599));
    CHECK(d.statusLedOn(5600));
    d.setUnackedError(false);
    CHECK(!d.statusLedOn(5600));
}

// 지그재그 취소 판정 (+3 -3 +3, 1초 안)
static bool zigRun(Fmt::Zigzag& z, const int8_t* seq, uint8_t n, uint32_t t0, uint32_t dt) {
    bool hit = false;
    for (uint8_t i = 0; i < n; i++) hit |= z.feed(seq[i], t0 + i * dt);
    return hit;
}
static void test_zigzag() {
    const int8_t ok[]    = { 1,1,1, -1,-1,-1, 1,1,1 };
    const int8_t two[]   = { 1,1, -1,-1, 1,1, -1,-1, 1,1 };       // 2칸씩은 아님
    const int8_t pair[]  = { 1,1,1, -1,-1,-1 };                   // 묶음 2개는 아님
    const int8_t fix[]   = { 1,1,1,1,1,1,1,1, -1 };               // 넘쳐서 한 칸 되돌림
    const int8_t back[]  = { 1,1,1,1, -1,-1,-1 };                 // 넘쳐서 되돌림 (묶음 2개)
    const int8_t lead[]  = { 1, -1, 1,1,1, -1,-1,-1, 1,1,1 };     // 앞의 튐은 무시
    const int8_t neg[]   = { -1,-1,-1, 1,1,1, -1,-1,-1 };         // - 로 시작해도 같음
    Fmt::Zigzag z;
    CHECK(zigRun(z, ok, 9, 1000, 120));          // 0.96초
    z.reset(); CHECK(!zigRun(z, ok, 9, 1000, 130));    // 1.04초: 늦음
    z.reset(); CHECK(!zigRun(z, two, 10, 1000, 50));
    z.reset(); CHECK(!zigRun(z, pair, 6, 1000, 50));
    z.reset(); CHECK(!zigRun(z, fix, 9, 1000, 50));
    z.reset(); CHECK(!zigRun(z, back, 7, 1000, 50));
    z.reset(); CHECK(zigRun(z, lead, 11, 1000, 50));
    z.reset(); CHECK(zigRun(z, neg, 9, 1000, 120));
    // 한 번 맞으면 처음부터: 바로 이어서 묶음 2개만 해도 안 걸림
    z.reset(); CHECK(zigRun(z, ok, 9, 1000, 50)); CHECK(!zigRun(z, pair, 6, 2000, 50));
}

static void test_auto_state() {
    // 이동이 끝날 때까지 남은 초
    WindowStatus w = {};
    w.state = WinState::IDLE;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == -1);
    w.state = WinState::MOVING; w.posState = PosState::VALID; w.dir = 1; w.pos = 2000; w.target = 3250;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == 13);           // 12.5초 → 올림
    w.dir = -1; w.target = 1000;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == 8);            // 10초 × 하강/상승 = 8초
    w.state = WinState::CLOSING; w.target = -1;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == 16);           // bottom까지 20초 × 0.8
    w.state = WinState::REVERSE_WAIT; w.nextDir = 1; w.dir = 0; w.target = 2500;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == 6);            // 5초 + 정지 1초
    w.state = WinState::HOMING;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == -2);
    w.state = WinState::CALIBRATING;
    CHECK(Fmt::moveRemainS(w, 10000, 8000) == -1);
    char b[4] = {};
    Fmt::waitSecs3(b, 8);    CHECK(std::memcmp(b, "  8", 3) == 0);
    Fmt::waitSecs3(b, 45);   CHECK(std::memcmp(b, " 45", 3) == 0);
    Fmt::waitSecs3(b, 600);  CHECK(std::memcmp(b, "600", 3) == 0);
    Fmt::waitSecs3(b, 1200); CHECK(std::memcmp(b, "999", 3) == 0);
}


// ------------------------------------------------------------
//  변온관리 (2026-12-06): 하루 흐름, 환기 여닫기, 건너뛰는 경우
// ------------------------------------------------------------
struct VtRig {
    VarTemp vt;
    VarTempSettings s;
    VarTemp::WinView v[2];
    uint32_t day0, now = 0;
    VtRig() {
        SettingsRules::defaultsVar(s);
        day0 = Clock::toSeconds({ 2026, 12, 6, 0, 0, 0 });
        for (int i = 0; i < 2; i++) {
            v[i] = {};
            v[i].eligible = true; v[i].posState = PosState::CLOSED; v[i].pos = 0;
            v[i].home = 500; v[i].limit = 7000;
        }
    }
    VarTemp::Out at(uint32_t tod, int16_t temp, bool menu = false) {
        now = tod * 1000;                                     // millis는 그날 초와 같게
        return vt.tick(now, day0 + tod, true, temp, menu, s, v);
    }
};

static void test_vartemp_day() {
    VtRig r;
    VtDay d = VarTempRules::dayTimes(r.day0 + 43200, r.s);
    CHECK(d.rise > 7 * 3600 + 20 * 60 && d.rise < 7 * 3600 + 50 * 60);     // 12월 초 일출 7시 반 무렵
    CHECK(d.set > 17 * 3600 && d.set < 17 * 3600 + 30 * 60);
    CHECK(d.riseC == d.rise + 1800 && d.setC == d.set - 1800);
    CHECK(d.am == d.riseC + 7200 && d.pm == d.setC - 7200);

    // 새벽: 밤 (목표 없음, 제어 멈추지 않음)
    VarTemp::Out o = r.at(5 * 3600, 120);
    CHECK(o.stage == VtStage::NGT && o.target == TARGET_NONE && !o.pauseReg && o.nJobs == 0);
    // 새 날로 넘어가면 둘 다 기다림
    r.day0 += 86400;
    d = VarTempRules::dayTimes(r.day0 + 43200, r.s);
    o = r.at(60, 120);
    CHECK(o.stage == VtStage::NGT && o.am == VENT_WAIT && o.pm == VENT_WAIT);
    // 보정 일출 뒤: 아침 (제어를 멈추고 닫힌 채 데움). 목표는 앞당김 온도
    o = r.at(d.riseC + 60, 150);
    CHECK(o.stage == VtStage::MOR && o.pauseReg && o.target == 200 && o.nJobs == 0);
    // 20도에 닿으면 오전 환기: 두 창을 home에서 20초 위치로
    o = r.at(d.riseC + 1800, 200);
    CHECK(o.stage == VtStage::AMV && o.vent && o.nJobs == 2 && o.am == VENT_RUN);
    CHECK(o.jobs[0].type == JobType::MOVE && o.jobs[0].target == 2500 && o.jobs[1].target == 2500);
    // 여는 중 (남은 초 없음), 다 열면 3분 세기
    r.v[0].moving = r.v[1].moving = true;
    o = r.at(d.riseC + 1810, 198);
    CHECK(o.vent && o.ventLeftS == VENT_LEFT_NONE && o.nJobs == 0);
    r.v[0].moving = r.v[1].moving = false;
    r.v[0].posState = r.v[1].posState = PosState::VALID; r.v[0].pos = r.v[1].pos = 2500;
    o = r.at(d.riseC + 1820, 195);
    CHECK(o.vent && o.ventLeftS == 180);
    o = r.at(d.riseC + 1880, 190);
    CHECK(o.vent && o.ventLeftS == 120 && o.stage == VtStage::AMV);
    // 열 때(20.0)에서 2도 떨어지면 닫고 낮으로 (목표 25도, 제어 다시 돔)
    o = r.at(d.riseC + 1890, 180);
    CHECK(!o.vent && o.nJobs == 2 && o.jobs[0].type == JobType::CLOSE && o.am == VENT_DONE);
    CHECK(o.stage == VtStage::DAY && !o.pauseReg && o.setT == 250 && o.target == 250);
    // 오전 환기 시각이 지나도 다시 하지 않음
    o = r.at(d.am + 60, 210);
    CHECK(o.stage == VtStage::DAY && o.nJobs == 0);

    // 오후 환기: 온도와 상관없이. 15도 위면 연다. 3분 지나면 닫고 저녁(20도)
    r.v[0].posState = r.v[1].posState = PosState::CLOSED; r.v[0].pos = r.v[1].pos = 0;
    o = r.at(d.pm, 160);
    CHECK(o.stage == VtStage::PMV && o.nJobs == 2 && o.pauseReg && o.target == 250);
    r.v[0].posState = r.v[1].posState = PosState::VALID; r.v[0].pos = r.v[1].pos = 2500;
    o = r.at(d.pm + 30, 155);                                   // 다 엶: 여기서부터 3분
    o = r.at(d.pm + 30 + 179, 145);                             // 15도 아래로 내려가도 기다림 (2도 전)
    CHECK(o.vent && o.ventLeftS == 1);
    o = r.at(d.pm + 30 + 180, 145);
    CHECK(!o.vent && o.nJobs == 2 && o.pm == VENT_DONE && o.stage == VtStage::EVE && o.setT == 200);
    // 보정 일몰 뒤: 밤
    o = r.at(d.setC + 10, 160);
    CHECK(o.stage == VtStage::NGT && o.target == TARGET_NONE && !o.pauseReg);
}

static void test_vartemp_skips() {
    // 아침에 15도 아래면 오전 환기를 건너뛰고 바로 낮
    VtRig r;
    VtDay d = VarTempRules::dayTimes(r.day0, r.s);
    r.at(60, 100);                                              // 0시: 새 날로 시작
    VarTemp::Out o = r.at(d.am, 140);
    CHECK(o.am == VENT_SKIP && o.nJobs == 0 && o.stage == VtStage::DAY);

    // 이미 그만큼 열려 있으면 하지 않음 (한 창만 덜 열렸으면 그 창만)
    VtRig q;
    q.at(60, 100);
    q.v[0].posState = q.v[1].posState = PosState::VALID;
    q.v[0].pos = 4000; q.v[1].pos = 1000;
    o = q.at(d.am, 200);
    CHECK(o.nJobs == 1 && o.jobs[0].window == 1 && o.am == VENT_RUN);
    VtRig w;
    w.at(60, 100);
    w.v[0].posState = w.v[1].posState = PosState::VALID;
    w.v[0].pos = w.v[1].pos = 3000;
    o = w.at(d.am, 220);
    CHECK(o.nJobs == 0 && o.am == VENT_SKIP && o.stage == VtStage::DAY);

    // 켜거나 변온관리로 바꾼 때 이미 지난 환기는 건너뜀 (낮 1시에 시작하면 오전은 건너뛰고 오후는 함)
    VtRig a;
    o = a.at(13 * 3600, 230);
    CHECK(o.am == VENT_SKIP && o.pm == VENT_WAIT && o.stage == VtStage::DAY && o.nJobs == 0);
    // 메뉴 중에는 새 환기를 시작하지 않는다
    o = a.at(d.pm, 230, true);
    CHECK(o.nJobs == 0 && o.stage == VtStage::DAY);
    o = a.at(d.pm + 5, 230);
    CHECK(o.nJobs == 2 && o.stage == VtStage::PMV);
    // 변온관리를 다시 시작하면 하던 환기는 버린다
    a.vt.reset();
    o = a.at(d.pm + 10, 230);
    CHECK(!o.vent && o.pm == VENT_SKIP && o.stage == VtStage::EVE);

    // 보정 분을 바꾸면 그날 시각이 바로 바뀐다
    VtRig b;
    b.at(60, 100);
    b.s.riseMin = 120;
    o = b.at(d.riseC + 60, 150);                                // 기본(30분)이면 아침이지만 120분이면 아직 밤
    CHECK(o.stage == VtStage::NGT);
    VtDay d2 = VarTempRules::dayTimes(b.day0, b.s);
    CHECK(d2.riseC == d.rise + 7200);
    CHECK(std::strcmp(VarTempRules::stageName(VtStage::AMV), "AMV") == 0
          && std::strcmp(VarTempRules::stageName(VtStage::NONE), "---") == 0);
}

// Dispatcher의 변온관리 모드: 상태와 기록 표시, 자동으로 바꾸면 설정 온도
static void test_dispatcher_vartemp() {
    DSim s;
    Settings st = baseSettings();
    st.temp.setT = 220;
    s.tempUa = 12000;                                         // 25.0도
    s.clockS = Clock::toSeconds({ 2026, 12, 6, 13, 0, 0 });   // 낮 1시: 오전 환기는 지남
    s.d.begin(Model::W50, st, 0);
    Alert var = { AlertType::MODE_VAR, 0xFF, Cause::NONE };
    s.d.alert(var, s.now);
    s.run(12100);
    Status status;
    s.d.fillStatus(status);
    CHECK(status.temp.mode == TEMP_MODE_VAR && status.temp.vtStage == (uint8_t)VtStage::DAY);
    CHECK(status.temp.target == 250 && status.temp.vtAm == VENT_SKIP && status.temp.vtPm == VENT_WAIT);
    TempRec r = {}, last = {};
    while (s.d.takeTempRec(r)) last = r;
    CHECK((last.mode & 4) && !(last.mode & 8) && last.setT == 250);
    // 자동으로: 목표는 설정 온도, 단계 없음
    Alert aut = { AlertType::MODE_AUTO, 0xFF, Cause::NONE };
    s.d.alert(aut, s.now);
    s.run(10000);
    s.d.fillStatus(status);
    CHECK(status.temp.mode == TEMP_MODE_AUTO && status.temp.vtStage == (uint8_t)VtStage::NONE && status.temp.target == 220);
    while (s.d.takeTempRec(r)) last = r;
    CHECK(!(last.mode & 4) && last.setT == 220);
    // 변온관리라도 시계가 없으면 자동처럼 설정 온도
    DSim n;
    n.tempUa = 12000;
    n.d.begin(Model::W50, st, 0);
    n.d.alert(var, n.now);
    n.run(12100);
    n.d.fillStatus(status);
    CHECK(status.temp.mode == TEMP_MODE_VAR && status.temp.vtStage == (uint8_t)VtStage::NONE && status.temp.target == 220);
}

// 온도 화면 오른쪽과 수동 화면 (2026-12-06)
static void test_format_screens() {
    char r0[17], r1[17];
    std::memset(r0, ' ', 16); std::memset(r1, ' ', 16); r0[16] = r1[16] = 0;
    Fmt::bigRight(r0, r1, "DAY", 180, 250, false);
    CHECK(eq(r0 + 6, " [DAY] 180"));
    CHECK(r1[11] == Fmt::ARROW_RIGHT && eq(r1 + 12, "25.0") && r1[10] == ' ');
    std::memset(r0, ' ', 16); std::memset(r1, ' ', 16);
    Fmt::bigRight(r0, r1, "---", 8, 50, false);
    CHECK(eq(r0 + 6, " [---]   8") && eq(r1 + 12, " 5.0"));
    std::memset(r0, ' ', 16); std::memset(r1, ' ', 16);
    Fmt::bigRight(r0, r1, "NGT", Fmt::SECS_NONE, TARGET_NONE, false);       // 밤: 목표 없음
    CHECK(eq(r0 + 6, " [NGT]    ") && eq(r1 + 9, "       "));
    std::memset(r0, ' ', 16); std::memset(r1, ' ', 16);
    Fmt::bigRight(r0, r1, "MOR", Fmt::SECS_UNKNOWN, 200, true);
    CHECK(eq(r0 + 13, " --") && eq(r1 + 10, "RESYNC"));

    char t[8];
    Fmt::tempC(t, 183, true);  CHECK(eq(t, "18.3C"));
    Fmt::tempC(t, -15, true);  CHECK(eq(t, "-1.5C"));
    Fmt::tempC(t, 183, false); CHECK(eq(t, "--.-C"));

    WindowStatus w = idleWin(PosState::VALID, 9000, 18300);
    CHECK(Fmt::manualMark(w, true) == ' ');
    w.state = WinState::MOVING; w.dir = 1;
    CHECK(Fmt::manualMark(w, true) == '^' && Fmt::manualMark(w, false) == ' ');   // 움직이면 깜빡임
    w.state = WinState::REVERSE_WAIT; w.dir = 0; w.nextDir = -1;
    CHECK(Fmt::manualMark(w, true) == 'v' && Fmt::manualMark(w, false) == 'v');   // 방향 바꾸려 멈춤: 깜빡이지 않음
    w.state = WinState::LIMIT;
    CHECK(Fmt::manualMark(w, false) == 'L');
    w = idleWin(PosState::UNKNOWN, 0, 18300);
    CHECK(Fmt::manualMark(w, false) == '?');
}

// 켠 뒤 위치 찾기와 온도제어 (2026-12-12): 12/12 13:36에 재부팅 뒤 64분 동안 창이 멈춰 있던 일
static Settings fieldSettings() {
    Settings st = baseSettings();
    st.relayUse = false;
    for (int i = 0; i < 2; i++) st.win[i].homeSensAuto = false;
    st.temp.setT = 250;
    return st;
}
static void test_dispatcher_find_at_boot() {
    DSim s;
    s.clockS = Clock::toSeconds({ 2026, 12, 12, 12, 0, 0 });
    s.tempUa = 12960;                                         // 28.0도, 목표 25도
    s.p[0].u = 10000; s.p[1].u = 9000;
    s.d.begin(Model::W50, fieldSettings(), 0);
    s.run(5000);
    CHECK(s.out.dir[0] == 0 && s.p[0].u == 10000);            // 모드와 고장 기록을 받기 전에는 기다림
    Alert aut = { AlertType::MODE_AUTO, 0xFF, Cause::NONE };
    s.d.alert(aut, s.now);
    s.run(3000);
    CHECK(s.out.dir[0] < 0 && s.out.dir[1] < 0);
    while ((s.d.window(0).finding() || s.d.window(1).finding()) && s.now < 400000) s.step();
    CHECK(s.now < 230000);
    CHECK_NEAR(s.p[0].u, 10000, 60);                          // 내려갔다가 있던 자리로
    CHECK_NEAR(s.p[1].u, 9000, 60);
    double u = s.p[0].u;
    s.run(180000);
    // 온도제어가 창을 건너뛰지 않는다 (2026-12-22 모형 예측: 내려갔다 다시 연 효과가 아직 오지 않은 것을 알아
    // 온도가 그대로인 이 시험에서는 조금 닫는다. 01.08은 더 열었다)
    CHECK(fabs(s.p[0].u - u) > 300);

    // 수동이어도 찾고, 온도제어는 하지 않는다
    DSim m;
    m.tempUa = 12960;
    m.p[0].u = 10000;
    m.d.begin(Model::W50, fieldSettings(), 0);
    Alert man = { AlertType::MODE_MANUAL, 0xFF, Cause::NONE };
    m.d.alert(man, 0);
    m.run(400000);
    CHECK_NEAR(m.p[0].u, 10000, 60);
    CHECK_NEAR(m.p[1].u, 850, 20);                            // 닫혀 있던 창은 home으로

    // 미확인 과전류로 시작한 창은 찾지 않고, 다른 창은 찾는다
    DSim f;
    f.p[0].u = f.p[1].u = 5000;
    f.d.begin(Model::W50, fieldSettings(), 0);
    Alert rf = { AlertType::RESTORE_FAULT, 0, Cause::OVERLOAD };
    f.d.alert(rf, 0);
    f.d.alert(man, 0);
    f.run(10000);
    CHECK(f.p[0].u == 5000 && f.p[1].u < 5000);

    // 메뉴에서는 기다리고, 나가면 찾는다
    DSim n;
    n.p[0].u = 5000;
    n.d.begin(Model::W50, fieldSettings(), 0);
    Alert in = { AlertType::MENU_ENTER, 0xFF, Cause::NONE }, ex = { AlertType::MENU_EXIT, 0xFF, Cause::NONE };
    n.d.alert(in, 0);
    n.d.alert(man, 0);
    n.run(10000);
    CHECK(n.p[0].u == 5000);
    n.d.alert(ex, n.now);
    n.run(5000);
    CHECK(n.p[0].u < 5000);
}

// 비상정지로 켜짐: 눌린 동안은 멈추고, 풀면 스스로 찾는다
static void test_dispatcher_find_after_estop() {
    DSim s;
    s.estopMv = 0;
    s.p[0].u = 6000;
    s.d.begin(Model::W50, fieldSettings(), 0);
    Alert man = { AlertType::MODE_MANUAL, 0xFF, Cause::NONE };
    s.d.alert(man, 0);
    s.run(30000);
    CHECK(s.p[0].u == 6000 && s.out.dir[0] == 0);
    s.estopMv = 24000;
    s.run(5000);
    CHECK(s.out.dir[0] < 0);
    s.run(200000);
    CHECK_NEAR(s.p[0].u, 6000, 60);
}

// 비상정지 선이 떨림: 처음 눌림에 멈추고, 풀림이 1초 이어질 때까지 모터를 켜지 않는다 (2026-12-12)
static void test_dispatcher_estop_chatter() {
    DSim s;
    s.p[0].u = 6000;
    s.d.begin(Model::W50, fieldSettings(), 0);
    Alert man = { AlertType::MODE_MANUAL, 0xFF, Cause::NONE };
    s.d.alert(man, 0);
    s.run(10000);
    CHECK(s.out.dir[0] < 0);                                 // 위치를 찾으러 내려가는 중
    s.estopMv = 0;
    s.run(50);
    CHECK(s.out.dir[0] == 0);                                // 눌림은 바로
    bool ran = false;
    for (int k = 0; k < 100; k++) {                          // 0.1초와 0.9초 풀림을 섞어 떨림
        s.estopMv = 24000;
        for (uint32_t t = 0; t < (k % 2 ? 900u : 100u); t += CONTROL_PERIOD_MS) { s.step(); if (s.out.dir[0]) ran = true; }
        s.estopMv = 0;
        for (int t = 0; t < 2; t++) { s.step(); if (s.out.dir[0]) ran = true; }   // 20ms만 눌려도 풀림을 처음부터 다시 센다
    }
    CHECK(!ran);
    s.estopMv = 24000;
    s.run(5000);
    CHECK(s.out.dir[0] < 0);                                 // 풀린 채 있으면 이어서 찾는다
    s.run(200000);
    CHECK_NEAR(s.p[0].u, 6000, 60);
}

// 온도 센서가 끊기면 온도제어가 움직이던 창을 그 자리에 세우고 경고. 돌아오면 다시 조절. 켤 때 없던 센서도
static void test_dispatcher_temp_lost_stops() {
    DSim s;
    s.clockS = Clock::toSeconds({ 2026, 12, 12, 12, 0, 0 });
    s.tempUa = 14000;                                         // 31도
    s.d.begin(Model::W50, fieldSettings(), 0);
    Alert aut = { AlertType::MODE_AUTO, 0xFF, Cause::NONE };
    s.d.alert(aut, 0);
    Status st;
    bool moving = false;
    for (int k = 0; k < 60000 && !moving; k++) {
        s.step();
        s.d.fillStatus(st);
        moving = s.out.dir[0] > 0 && st.win[0].posState == PosState::VALID && !s.d.window(0).finding();
    }
    CHECK(moving);
    s.tempUa = 0;
    s.run(1200);
    CHECK(s.out.dir[0] == 0);
    double u = s.p[0].u;
    s.run(300000);
    CHECK(s.p[0].u == u);
    s.d.fillStatus(st);
    CHECK(!st.temp.valid && st.events[(st.eventCount - 1) % EVENT_RING_SIZE].cause == Cause::TEMP_LOST);
    s.tempUa = 14000;
    s.run(450000);                                            // 돌아오면 10초 값을 6분 다시 모은 뒤 판단 (2026-12-20)
    CHECK(s.p[0].u > u);

    DSim n;
    n.d.begin(Model::W50, fieldSettings(), 0);
    n.run(5000);
    n.d.fillStatus(st);
    CHECK(!st.temp.found && st.eventCount == 1 && st.events[0].cause == Cause::TEMP_LOST);
    n.tempUa = 12000;
    n.run(1500);
    n.d.fillStatus(st);
    CHECK(st.temp.found && st.temp.valid && st.temp.temp == 250);
}

int main() {
    RUN(test_dispatcher_find_at_boot);
    RUN(test_dispatcher_find_after_estop);
    RUN(test_dispatcher_estop_chatter);
    RUN(test_dispatcher_temp_lost_stops);
    RUN(test_zigzag);
    RUN(test_status_led);
    RUN(test_clock);
    RUN(test_basic_config);
    RUN(test_settings_load);
    RUN(test_auto_state);
    RUN(test_format_values);
    RUN(test_format_small);
    RUN(test_format_big);
    RUN(test_error_log);
    RUN(test_sensor_filter);
    RUN(test_temp_conv);
    RUN(test_dispatcher_boot_and_move);
    RUN(test_dispatcher_estop_and_relay);
    RUN(test_dispatcher_temp_lost);
    RUN(test_dispatcher_temp_records);
    RUN(test_dispatcher_sync_and_modes);
    RUN(test_uisim_plant);
    RUN(test_vartemp_day);
    RUN(test_vartemp_skips);
    RUN(test_dispatcher_vartemp);
    RUN(test_format_screens);
    return finish();
}
