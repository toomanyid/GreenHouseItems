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
#include "../../io_Stats.h"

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
    s.run(50);
    s.d.fillStatus(status);
    CHECK(!status.estop && status.win[1].state == WinState::IDLE);   // 풀어도 스스로 움직이지 않음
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

// 온도제어(하우스 모형)의 10초 기록: 시각, 설정, 창, 수동 표시. 설정을 바꾸면 1분을 기다리지 않고 판단 (2026-12-04)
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
    CHECK((r.flags & 1) && (r.flags & 32) && !(r.flags & 64));    // 돌아감, RTC, 아직 판단 안 함
    CHECK((r.mode >> 4) == TEMP_REC_VERSION && (r.mode & 3) == 0);
    CHECK((r.win[0] & 1) && ((r.win[0] >> 1) & 3) == (uint8_t)PosState::UNKNOWN);

    // 10초마다 한 건, 1분이 지나면 판단 (flags 64)
    unsigned n = 0, decided = 0;
    for (int k = 0; k < 7; k++) { s.run(10000); while (s.d.takeTempRec(r)) { n++; if (r.flags & 64) decided++; } }
    CHECK(n == 7 && decided == 1);

    // 설정을 바꾸면 다음 10초 단계에서 바로 판단
    Settings st2 = st;
    st2.temp.setT = 200;
    s.d.settingsChanged(st2, 0, 0);
    s.run(10000);
    CHECK(s.d.takeTempRec(r) && (r.flags & 64) && r.setT == 200);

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
    run(150000);
    d.fillStatus(status);
    CHECK(status.win[0].cal.phase == CalPhase::DONE);
    CHECK(!status.win[0].cal.outOfRange);
    CHECK_NEAR(status.win[0].cal.upTime, SIM_TRAVEL_CS, 3);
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

    struct V3 { uint16_t version; WindowSettings win[2]; TempSettings temp; bool clickSound; bool alarmSound; };
    V3 old;
    memset(&old, 0, sizeof(old));
    old.version = 3;
    old.win[0] = cur.win[0]; old.win[1] = cur.win[1];
    old.temp = cur.temp; old.temp.setT = 255;
    old.clickSound = false; old.alarmSound = true;
    Settings m;
    CHECK(SettingsRules::load(&old, sizeof(old), m) == SettingsRules::LOAD_MIGRATED);
    CHECK(m.version == SETTINGS_VERSION);
    CHECK(m.win[0].upTime == 20000 && m.win[1].homeSensAuto && m.temp.setT == 255 && m.temp.sensorAuto);
    CHECK(!m.clickSound && m.alarmSound);
    CHECK(!m.relayUse && !m.basicAcked);                       // 새 항목은 기본 구성 값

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

// 제어 성적: 최근 10분 (2026-11-28). 10분 요약과 PSRAM 원본은 뺐다 (2026-12-03)
static void test_stats() {
    Stats st;
    StatSample x = {};
    x.active = true; x.setT = 280; x.deadband = 5; x.pos1 = 120; x.pos2 = -1;
    // 300초는 +0.3도(불감대 안), 300초는 -1.0도(밖)
    for (int i = 0; i < 300; i++) { x.temp = 283; x.moving = i < 10; x.moveStart = i == 0; st.second(x); }
    for (int i = 0; i < 300; i++) { x.temp = 270; x.moving = false; x.moveStart = false; st.second(x); }
    StatRolling r = st.rolling();
    CHECK(r.n == 600 && r.inBand == 50);
    CHECK(r.maxOver == 3 && r.maxUnder == -10);
    CHECK(r.moves == 1 && r.motorS == 10);
    CHECK(r.rmsC == 73);                                   // sqrt((9+100)/2)=7.38 → 0.73도
    // 성적에 세지 않는 시간(수동, 센서 끊김)은 빠진다
    x.active = false; x.temp = 400;
    for (int i = 0; i < 100; i++) st.second(x);
    r = st.rolling();
    CHECK(r.n == 500 && r.maxOver == 3);
    // 창이 끝에 있어 갈 수 없는 동안은 세지 않는다 (추운데 모두 CLOSE)
    Stats sat;
    x.active = true; x.temp = 250; x.saturated = true;
    for (int i = 0; i < 100; i++) sat.second(x);
    x.temp = 281; x.saturated = false;
    for (int i = 0; i < 100; i++) sat.second(x);
    r = sat.rolling();
    CHECK(r.n == 100 && r.inBand == 100 && r.rmsC == 10 && r.maxUnder == 1);
    CHECK(StatMath::isqrt(0) == 0 && StatMath::isqrt(99) == 9 && StatMath::isqrt(100) == 10);

    // 2004 아래 두 줄
    char l0[21], l1[21];
    StatRolling rr = {};
    rr.n = 600; rr.rmsC = 42; rr.inBand = 87; rr.maxOver = 12; rr.maxUnder = -8; rr.moves = 3;
    Fmt::devLines(l0, l1, true, 9, 5, rr, 234, 1 | 4);
    CHECK(eq(l0, "09:05 E0.42 B 87 M 3"));
    CHECK(eq(l1, "+1.2 -0.8 U23.4 1W  "));
    StatRolling e = {};
    Fmt::devLines(l0, l1, false, 0, 0, e, 0, 1 | 2);
    CHECK(eq(l0, "--:-- E-.-- B--- M 0"));
    CHECK(eq(l1, " -    -   U 0.0 FB  "));
    CHECK(strlen(l0) == 20 && strlen(l1) == 20);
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

int main() {
    RUN(test_zigzag);
    RUN(test_status_led);
    RUN(test_clock);
    RUN(test_stats);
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
    return finish();
}
