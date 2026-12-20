// 온도제어 PC 시험: 해 고도, (시뮬용) 추정기, "반응 보고 다시" 제어기(2026-12-20), 10초 기록과 다시 돌리기
#include "../minitest.h"
#include <cmath>
#include <vector>
#include <cstring>
#include "Sun.h"
#include "Clock.h"
#include "app_TempEstimator.h"
#include "app_TempRegulator.h"

static uint32_t at(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi) {
    DateTime t = { y, mo, d, h, mi, 0 };
    return Clock::toSeconds(t);
}

static void test_sun() {
    // 한국 중부, 하지 정오 무렵은 고도 약 77도, 밤 11시는 해가 없다
    float noon = Sun::sinElevation(at(2026, 6, 21, 12, 30), 36.5f, 127.5f, 9);
    CHECK(noon > 0.95f);
    CHECK(Sun::pattern(at(2026, 6, 21, 23, 0), 36.5f, 127.5f, 9) == 0);
    // 동지 정오는 고도 약 30도
    float w = Sun::sinElevation(at(2026, 12, 21, 12, 30), 36.5f, 127.5f, 9);
    CHECK(w > 0.45f && w < 0.55f);
    // 4월 20일 해 지는 시각은 19시 무렵
    uint32_t ss = Sun::sunsetOfDay(at(2026, 4, 20, 10, 0), 36.5f, 127.5f, 9);
    CHECK(ss > 19 * 3600 && ss < 19 * 3600 + 1800);
    // 동지 해 뜨는 시각은 7시 반 무렵 (2026-12-06)
    uint32_t sr = Sun::sunriseOfDay(at(2026, 12, 21, 15, 0), 36.5f, 127.5f, 9);
    CHECK(sr > 7 * 3600 + 20 * 60 && sr < 7 * 3600 + 50 * 60);
    CHECK(Sun::sinElevation(at(2026, 12, 21, 0, 0) + sr, 36.5f, 127.5f, 9) > 0);
    CHECK(Sun::sinElevation(at(2026, 12, 21, 0, 0) + sr - 60, 36.5f, 127.5f, 9) <= 0);
}

// 일출·일몰 보정 (2026-12-06): 보정 일출 전과 보정 일몰 뒤는 해를 0으로 보고 밤처럼 닫는다
static void test_sun_shift() {
    TempRegulator::WinView v[2];
    for (int i = 0; i < 2; i++) { v[i] = {}; v[i].eligible = true; v[i].posState = PosState::VALID;
                                  v[i].pos = 3000; v[i].home = 500; v[i].limit = 7000; }
    uint32_t day0 = at(2026, 12, 21, 0, 0);
    uint32_t sr = Sun::sunriseOfDay(day0, 36.5f, 127.5f, 9);
    for (int shift = 0; shift <= 1; shift++) {
        TempRegulator reg;
        TrParams rp;
        reg.begin(TmParams(), rp);
        reg.setSunShift(shift ? 30 : 0, shift ? 30 : 0);
        reg.setSetpoint(150);
        Job jobs[2];
        uint32_t t0 = day0 + sr + 600;                          // 계산한 일출 10분 뒤
        for (int k = 0; k < 8; k++)
            reg.step10(k * 10000, 10000, t0 + k * 10, 20.0f, 0.36f, false, v, jobs);
        TempRec r;
        reg.takeRec(r);
        CHECK(((r.flags & 8) != 0) == (shift == 1));          // 보정 30분이면 아직 밤
    }
    CHECK(TEMP_STEP_VERSION == 4 && TEMP_REC_VERSION == 4);
}

// 참값이 일정한 하우스에서 창을 여닫으면 b를 찾아간다
static void test_estimator_finds_b() {
    TmParams p;
    TempEstimator e;
    e.begin(p, 25, 15, 0);
    double T = 25, a = 0.8, b = 0.036, out = 15, S = 0.8;    // b: 바람 없는 값(0.02)의 약 2배
    for (int k = 0; k < 6 * 180; k++) {                       // 10초 × 3시간
        double u = (k / 60) % 2 ? 0.3 : 0.1;                   // 10분마다 0.1 ↔ 0.3
        for (int s = 0; s < 10; s++) T += (a * S - (0.018 + b * u) * (T - out)) / 60.0;
        e.step(1.0f / 6, (float)T, (float)u, (float)S, 12);
    }
    CHECK(e.healthy());
    CHECK(fabsf(e.T() - (float)T) < 0.2f);
    CHECK(e.b() > 0.027f && e.b() < 0.045f);
}

struct Rig {
    TempRegulator r;
    TempRegulator::WinView v[2];
    uint32_t now = 0;
    Job last = {};
    Rig(float setC) {
        TmParams ep; TrParams rp;
        r.setSetpoint((int16_t)lroundf(setC * 10));
        r.begin(ep, rp);
        for (int i = 0; i < 2; i++) { v[i].eligible = true; v[i].posState = PosState::VALID; v[i].pos = 1000; v[i].home = 1000; v[i].limit = 15000; }
    }
    // 1초 간격으로 secs초. 온도는 T0에서 분당 rate씩. 만든 잡을 그대로 위치에 반영하고 잡 수를 센다
    unsigned run(uint32_t clk0, uint32_t secs, float T0, float rate = 0, bool valid = true) {
        unsigned n = 0;
        for (uint32_t s = 0; s < secs; s++, now += 1000) {
            Job j[2];
            float T = T0 + rate * s / 60.0f;
            uint8_t k = r.tick(now, clk0 ? clk0 + now / 1000 : 0, valid, (int16_t)lroundf(T * 10), false, v, j);
            for (uint8_t q = 0; q < k; q++) {
                auto& w = v[j[q].window];
                if (j[q].type == JobType::CLOSE) { w.pos = 0; w.posState = PosState::CLOSED; }
                else { w.pos = j[q].target; w.posState = PosState::VALID; }
                last = j[q];
            }
            n += k;
        }
        return n;
    }
};

static const uint32_t NOON = 0;   // 시계 없음: 밤 규칙 없이 ①~④만 (아래에서 낮 시각이 필요하면 at()으로)

static void test_night_closes() {
    Rig g(25);
    g.v[0].pos = g.v[1].pos = 5000;
    g.run(at(2026, 4, 20, 23, 0), 30, 20);                    // 밤은 6분을 기다리지 않는다
    CHECK(g.last.type == JobType::CLOSE);
    CHECK(g.v[0].posState == PosState::CLOSED && g.v[1].posState == PosState::CLOSED);
    TempRec m;
    CHECK(g.r.takeRec(m) && (m.flags & 8) && !(m.flags & 1));
}

// 10초 값이 6분 모이기 전에는 판단하지 않는다. 모이면 설정+0.5 넘는 예측에 5초 연다 (v = 0이면 최소 5초)
static void test_waits_6min_then_opens_5s() {
    Rig g(25);
    CHECK(g.run(NOON, 350, 30) == 0);
    CHECK(!g.r.ready());
    CHECK(g.run(NOON, 20, 30) == 2);
    CHECK(g.v[0].pos == 1000 + 500 && g.v[1].pos == 1000 + 500);
}

// 이미 넘쳤고(T > H) 반응이 없으면 3분 뒤 다시 연다 (상한 3분). 그 안에는 열지 않는다
static void test_open_cap_over() {
    Rig g(25);
    g.run(NOON, 370, 30);
    cs_t first = g.v[0].pos;
    CHECK(g.run(NOON, 170, 30) == 0 && g.v[0].pos == first);
    CHECK(g.run(NOON, 20, 30) == 2 && g.v[0].pos == first + 500);
    TempRec m;
    CHECK(g.r.takeRec(m) && (m.b & 0xFF) == 0 && (m.b >> 8) == 1);    // 지금 단계는 동작 없음, 연 뒤 기다림
}

// 빨리 오를수록 크게 연다: 분당 0.3도면 15초 (최대)
static void test_open_scales_with_speed() {
    Rig g(25);
    g.run(NOON, 370, 25.0f, 0.3f);
    CHECK(g.v[0].pos == 1000 + 1500);
    TempRec m;
    g.r.takeRec(m);
    CHECK(m.uCmd == 150 && m.alpha > 280 && m.alpha < 320);
}

// 설정보다 낮으면 예측이 높아도 열지 않는다. 설정에 닿으면 연다
static void test_no_open_below_set() {
    Rig g(25);
    for (int i = 0; i < 2; i++) { g.v[i].pos = 0; g.v[i].posState = PosState::CLOSED; }
    CHECK(g.run(NOON, 600, 23.0f, 0.19f) == 0);              // 600초 뒤 약 24.9도
    CHECK(g.run(NOON, 60, 24.9f + 0.0f, 0.19f) > 0);           // 25도를 넘으면 연다
}

// 떨어지는 중이면 예측이 높아도 더 열지 않는다
static void test_no_open_while_falling() {
    Rig g(25);
    CHECK(g.run(NOON, 900, 28.0f, -0.05f) == 0);
}

// ① 열려 있는데 설정−0.5 아래면 home까지 한 번에, 가는 동안 다시 넣지 않는다. home에 닿으면 ④ CLOSE
static void test_cold_home_then_close() {
    Rig g(25);
    g.v[0].pos = g.v[1].pos = 5000;
    // 위치를 바로 바꾸지 않고 잡만 센다 (가는 중)
    unsigned n = 0;
    for (uint32_t s = 0; s < 470; s++, g.now += 1000) {
        Job j[2];
        n += g.r.tick(g.now, 0, true, 240, false, g.v, j);
        if (n == 2) { CHECK(j[0].type == JobType::MOVE && j[0].target == 1000); }
    }
    CHECK(n == 2);                                              // 가는 동안 120초 안에는 다시 넣지 않음
    g.v[0].pos = g.v[1].pos = 1000;
    g.run(NOON, 20, 24.0f);
    CHECK(g.v[0].posState == PosState::CLOSED && g.v[1].posState == PosState::CLOSED);
}

// ② 예측이 설정−0.5 아래면 10초 닫고, 반응이 없으면 상한(6분)까지 더 닫지 않는다
static void test_close_10s_and_wait() {
    Rig g(25);
    g.v[0].pos = g.v[1].pos = 8000;
    unsigned k = g.run(NOON, 370, 25.5f, -0.12f);              // 6분 뒤 약 24.8도, 예측 약 24.4
    CHECK(k == 2 && g.v[0].pos == 7000);
    CHECK(g.run(NOON, 60, 24.78f, -0.12f) == 0);               // 같은 속도로 떨어짐: 반응도 나빠짐도 아직 없음
    CHECK(g.v[0].pos == 7000);
}

// 긴급 닫기: 30초에 0.5도 넘게 떨어지면 닫은 뒤 기다림을 보지 않고 바로 닫는다
static void test_emergency_close() {
    Rig g(25);
    g.v[0].pos = g.v[1].pos = 8000;
    g.run(NOON, 370, 25.3f);                                   // 불감대 안, 움직이지 않음
    cs_t before = g.v[0].pos;
    unsigned n = 0;
    bool emg = false;
    for (int k = 0; k < 8 && !n; k++) {
        n += g.run(NOON, 10, 25.3f - 0.25f * (k + 1));         // 10초에 0.25도씩: 예측이 24.5 아래로 갈 때 지금 온도는 아직 위
        TempRec m;
        if (g.r.takeRec(m)) emg = (m.flags & 16) && (m.b & 0xFF) == (uint8_t)TrWhy::EMERGENCY;
    }
    CHECK(emg && n > 0 && g.v[0].pos < before);
}

static void test_invalid_no_jobs() {
    Rig g(25);
    CHECK(g.run(at(2026, 4, 20, 12, 0), 600, 35, 0, false) == 0);
}

// 센서가 끊겼다 돌아오면 처음부터 6분 모은다
static void test_sensor_gap_restarts() {
    Rig g(25);
    g.run(NOON, 370, 25);
    CHECK(g.r.ready());
    g.run(NOON, 60, 25, 0, false);
    g.run(NOON, 20, 25);
    CHECK(!g.r.ready());
}

// 불감대 안이면 그대로 둔다
static void test_deadband_holds() {
    for (int k = 0; k < 2; k++) {
        Rig g(25);
        for (int i = 0; i < 2; i++) g.v[i].pos = 5000;
        CHECK(g.run(NOON, 900, k ? 25.4f : 24.6f) == 0);
    }
}

// 10초 기록(TempRec): 밤
static void test_record() {
    Rig g(25);
    TempRec m;
    CHECK(!g.r.takeRec(m));                                    // 아직 돌지 않음
    g.run(at(2026, 4, 20, 23, 0), 120, 20);
    CHECK(g.r.takeRec(m));
    CHECK(m.flags & 8);                                        // 밤
    CHECK(m.flags & 32);                                       // 시계 있음
    CHECK(!(m.flags & 1) && m.alpha == 0);                     // 6분 전: 속도 없음
    CHECK(m.d == 2000 && m.beta == 2000);
    CHECK(m.dtMs == 10000 && fabsf(m.Tm - 20.0f) < 1e-4f);
    CHECK(m.time == at(2026, 4, 20, 23, 0) + m.ms / 1000);
    CHECK((m.mode >> 4) == TEMP_STEP_VERSION);
}

// 기록만으로 다시 돌리면 같은 판단이 나온다 (test/sim/replay_raw.cpp가 하는 일)
static void test_replay_same() {
    Rig g(24);
    uint32_t clk0 = at(2026, 4, 20, 9, 0);
    std::vector<TempRec> recs;
    // 3시간: 해가 오르며 더워지다가 구름(급히 식음), 중간에 설정 바꿈, 멈춤, 센서 끊김
    for (uint32_t s = 0; s < 3 * 3600; s++, g.now += 1000) {
        float T = 22.0f + s / 900.0f;
        if (s > 5400) T -= (s < 5700 ? s - 5400 : 300) / 50.0f;      // 5분에 6도
        if (s == 7200) g.r.setSetpoint(260);
        bool valid = !(s > 8000 && s < 8100);
        Job j[2];
        uint8_t k = g.r.tick(g.now, clk0 + g.now / 1000, valid, (int16_t)lroundf(T * 10), s > 9000 && s < 9300, g.v, j);
        for (uint8_t q = 0; q < k; q++) {
            auto& w = g.v[j[q].window];
            if (j[q].type == JobType::CLOSE) { w.pos = 0; w.posState = PosState::CLOSED; }
            else { w.pos = j[q].target; w.posState = PosState::VALID; }
        }
        TempRec r;
        if (g.r.takeRec(r)) recs.push_back(r);
    }
    CHECK(recs.size() >= 1060 && recs.size() <= 1080);
    unsigned moved = 0, opened = 0, closed = 0;
    for (auto& r : recs) {
        if (r.flags & 64) moved++;
        uint8_t w = r.b & 0xFF;
        if (w >= (uint8_t)TrWhy::OPEN && w <= (uint8_t)TrWhy::OPEN_CAP) opened++;
        if (w >= (uint8_t)TrWhy::HOME && w <= (uint8_t)TrWhy::CLOSE_CAP) closed++;
    }
    CHECK(moved > 5 && opened > 3 && closed > 0);

    TempRegulator p;
    p.setSetpoint(recs[0].setT);
    p.begin(TmParams(), TrParams());
    int16_t set = recs[0].setT;
    bool same = true;
    for (auto& r : recs) {
        if (r.setT != set) { set = r.setT; p.setSetpoint(set); }
        TempRegulator::WinView v[2];
        for (int i = 0; i < 2; i++) {
            v[i].eligible = r.win[i] & 1;
            v[i].posState = (PosState)((r.win[i] >> 1) & 3);
            v[i].pos = r.pos[i]; v[i].home = r.home[i]; v[i].limit = r.limit[i];
        }
        Job j[2];
        p.step10(r.ms, r.dtMs, (r.flags & 32) ? r.time : 0, r.Tm, r.uAvg, (r.flags & 128) != 0, v, j);
        TempRec q;
        if (!p.takeRec(q) || std::memcmp(&q, &r, sizeof(TempRec)) != 0) { same = false; break; }
    }
    CHECK(same);
}

// 10초 단계 3개를 30초 기록으로: 평균, 합, 그 30초에 있었던 동작과 그 이유 (2026-12-12, 이유는 2026-12-20)
static void test_packed_record() {
    TempRecPack m;
    TempRec r = {}, o = {};
    CHECK(!m.flush(o));
    for (int k = 0; k < 3; k++) {
        r.time = 1000 + k * 10; r.ms = k * 10000; r.dtMs = 10010;
        r.Tm = 20.0f + k; r.uAvg = 0.1f * k; r.innov = (int16_t)(k * 10);
        r.b = (uint16_t)((k == 1 ? (uint8_t)TrWhy::OPEN : 0) | (k == 2 ? 0x100 : 0));
        r.pos[0] = k * 100;
        r.flags = (uint8_t)(1 | 32 | (k == 1 ? 64 | 16 : 0));
        r.win[0] = (uint8_t)(1 | (k == 1 ? 8 : 0));
        r.win[1] = (uint8_t)(1 | (k == 0 ? 16 : 0));
        r.mode = (uint8_t)((TEMP_STEP_VERSION << 4) | 4);
        CHECK(m.add(r, o) == (k == 2));
    }
    CHECK(fabsf(o.Tm - 21.0f) < 1e-4f && fabsf(o.uAvg - 0.1f) < 1e-4f && o.innov == 20 && o.dtMs == 30030 && o.b == (0x100 | (uint8_t)TrWhy::OPEN));
    CHECK(o.time == 1020 && o.pos[0] == 200 && o.flags == (1 | 32 | 64 | 16) && o.win[0] == (1 | 8) && o.win[1] == (1 | 16));
    CHECK((o.mode >> 4) == TEMP_REC_VERSION && (o.mode & 15) == 4);
    CHECK(!m.add(r, o) && m.flush(o) && o.Tm == 22.0f && !(o.flags & 64) && o.win[0] == 1 && !m.flush(o));   // 앞 것이 남지 않음
    r.dtMs = 65535;
    CHECK(m.add(r, o) && o.dtMs == 65535);                  // 센서가 끊겼다 돌아온 긴 단계
}

int main() {
    RUN(test_record);
    RUN(test_replay_same);
    RUN(test_packed_record);
    RUN(test_sun_shift);
    RUN(test_sun);
    RUN(test_estimator_finds_b);
    RUN(test_night_closes);
    RUN(test_waits_6min_then_opens_5s);
    RUN(test_open_cap_over);
    RUN(test_open_scales_with_speed);
    RUN(test_no_open_below_set);
    RUN(test_no_open_while_falling);
    RUN(test_cold_home_then_close);
    RUN(test_close_10s_and_wait);
    RUN(test_emergency_close);
    RUN(test_invalid_no_jobs);
    RUN(test_sensor_gap_restarts);
    RUN(test_deadband_holds);
    return finish();
}
