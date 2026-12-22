// 온도제어 PC 시험: 해 고도, (시뮬용) 추정기, "모형 예측" 제어기(2026-12-22), 10초 기록과 다시 돌리기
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
                                  v[i].pos = 3000; v[i].home = 500; v[i].limit = 7000; v[i].moving = false; }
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
    CHECK(TEMP_STEP_VERSION == 5 && TEMP_REC_VERSION == 5);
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
    cs_t tgt[2];
    bool travel = false;      // true면 창이 1초에 1초만큼 움직이고 그동안 moving
    uint32_t now = 0;
    Job last = {};
    std::vector<uint8_t> whys;   // 10초 단계마다 이유
    Rig(float setC, int16_t ventExp = 0) {
        TmParams ep; TrParams rp;
        rp.ventExp = ventExp;
        r.setSetpoint((int16_t)lroundf(setC * 10));
        r.begin(ep, rp);
        for (int i = 0; i < 2; i++) { v[i].eligible = true; v[i].posState = PosState::VALID; v[i].pos = 1000; v[i].home = 1000;
                                      v[i].limit = 15000; v[i].moving = false; tgt[i] = 1000; }
    }
    void place(cs_t p) { for (int i = 0; i < 2; i++) v[i].pos = tgt[i] = p; }
    // 1초 간격으로 secs초. 온도는 T0에서 분당 rate씩. 만든 잡을 위치에 반영하고 잡 수를 센다
    unsigned run(uint32_t clk0, uint32_t secs, float T0, float rate = 0, bool valid = true) {
        unsigned n = 0;
        for (uint32_t s = 0; s < secs; s++, now += 1000) {
            Job j[2];
            float T = T0 + rate * s / 60.0f;
            uint8_t k = r.tick(now, clk0 ? clk0 + now / 1000 : 0, valid, (int16_t)lroundf(T * 10), false, v, j);
            for (uint8_t q = 0; q < k; q++) {
                int i = j[q].window;
                auto& w = v[i];
                if (j[q].type == JobType::CLOSE) { tgt[i] = 0; if (!travel) { w.pos = 0; w.posState = PosState::CLOSED; } }
                else { tgt[i] = j[q].target; if (!travel) w.pos = j[q].target; w.posState = PosState::VALID; }
                last = j[q];
            }
            if (travel) for (int i = 0; i < 2; i++) {
                cs_t d = tgt[i] - v[i].pos;
                v[i].moving = d != 0;
                v[i].pos += d > 100 ? 100 : (d < -100 ? -100 : d);
                if (v[i].pos == 0 && tgt[i] == 0) v[i].posState = PosState::CLOSED;
            }
            TempRec m;
            if (r.takeRec(m)) whys.push_back((uint8_t)(m.b & 0xFF));
            n += k;
        }
        return n;
    }
    unsigned count(TrWhy w) const { unsigned c = 0; for (uint8_t x : whys) if (x == (uint8_t)w) c++; return c; }
};

static const uint32_t NOON = 0;   // 시계 없음: 밤 규칙과 해 모양 없이 (아래에서 낮 시각이 필요하면 at()으로)

static void test_night_closes() {
    Rig g(25);
    g.place(5000);
    g.run(at(2026, 4, 20, 23, 0), 30, 20);                    // 밤은 6분을 기다리지 않는다
    CHECK(g.last.type == JobType::CLOSE);
    CHECK(g.v[0].posState == PosState::CLOSED && g.v[1].posState == PosState::CLOSED);
    CHECK(g.count(TrWhy::NIGHT) > 0);
}

// 10초 값이 6분 모이기 전에는 판단하지 않는다. 모이면 더운 하우스(30도, 그대로)에서 환기량을 늘린다
static void test_waits_6min_then_opens() {
    Rig g(25);
    CHECK(g.run(NOON, 350, 30) == 0);
    CHECK(!g.r.ready());
    CHECK(g.run(NOON, 20, 30) == 2);
    CHECK(g.count(TrWhy::PRED_OPEN) == 1);
    CHECK(g.v[0].pos > 1000 + 2000 && g.v[1].pos == g.v[0].pos);   // 30%: home + 0.3 × 140초
    TempRec m = g.r.lastRec();
    CHECK(m.uCmd > 250 && m.uCmd <= 300 && m.beta >= 2990);       // 그대로 두면 30도 그대로
}

// 창이 움직이는 동안과 선 뒤 60초는 판단하지 않는다. 연 효과가 아직 오지 않았으니 온도가 그대로여도 더 열지 않는다
static void test_waits_after_move() {
    Rig g(25);
    g.travel = true;
    g.run(NOON, 370, 30);
    CHECK(g.count(TrWhy::PRED_OPEN) == 1);
    unsigned w0 = (unsigned)g.whys.size();
    bool sawMoving = false, sawGap = false;
    for (int k = 0; k < 6; k++) {                              // 선 뒤 기다림까지
        g.run(NOON, 10, 30);
        uint8_t wb = (uint8_t)(g.r.lastRec().b >> 8);
        if (wb & 2) sawMoving = true;
        if (wb & 1) sawGap = true;
    }
    g.run(NOON, 60, 30);
    CHECK(sawMoving && sawGap);
    unsigned opens = 0;
    for (size_t k = w0; k < g.whys.size(); k++) if (g.whys[k] == (uint8_t)TrWhy::PRED_OPEN) opens++;
    CHECK(opens == 0);
}

// 열린 채 떨어지는 중: 설정−0.5에 닿기 전에 미리 환기량을 줄인다
static void test_closes_before_cold() {
    Rig g(25);
    g.place(8000);
    g.run(NOON, 370, 26.6f, -0.3f);                            // 6분 뒤 약 24.8도, 분당 0.3도씩 (아직 설정−0.5 위)
    CHECK(g.count(TrWhy::PRED_CLOSE) >= 1);
    CHECK(g.v[0].pos < 8000 && g.v[0].pos >= 1000);
}

// VENT EXP: 환기량 ↔ 개도 (0이면 그대로, 53이면 개도 30%에 약 80%)
static void test_vent_shape() {
    CHECK(fabsf(Vent::of(0.4f, 0) - 0.4f) < 1e-6f);
    float a = Vent::of(0.3f, 53);
    CHECK(a > 0.77f && a < 0.83f);
    CHECK(fabsf(Vent::openingOf(a, 53) - 0.3f) < 1e-3f);
    CHECK(fabsf(Vent::openingOf(Vent::of(0.6f, -40), -40) - 0.6f) < 1e-3f);
    CHECK(Vent::of(0, 53) == 0 && fabsf(Vent::of(1, 53) - 1) < 1e-5f);
    // 같은 환기량을 고르면 VENT EXP가 클수록 덜 연다
    Rig g0(25), g1(25, 53);
    g0.run(NOON, 370, 30); g1.run(NOON, 370, 30);
    CHECK(g1.v[0].pos < g0.v[0].pos && g1.v[0].pos > 1000);
}

// ① 열려 있는데 설정−0.5 아래면 home까지 한 번에, 가는 동안 다시 넣지 않는다. home에 닿으면 ② CLOSE
static void test_cold_home_then_close() {
    Rig g(25);
    g.place(5000);
    // 위치를 바로 바꾸지 않고 잡만 센다 (가는 중)
    unsigned n = 0;
    for (uint32_t s = 0; s < 470; s++, g.now += 1000) {
        Job j[2];
        n += g.r.tick(g.now, 0, true, 240, false, g.v, j);
        if (n == 2) { CHECK(j[0].type == JobType::MOVE && j[0].target == 1000); }
    }
    CHECK(n == 2);                                              // 가는 동안 120초 안에는 다시 넣지 않음
    g.place(1000);
    g.run(NOON, 20, 24.0f);
    CHECK(g.v[0].posState == PosState::CLOSED && g.v[1].posState == PosState::CLOSED);
}

// 긴급: 30초에 0.5도 넘게 떨어지면 선 뒤 기다림을 보지 않고 바로 줄인다
static void test_emergency_close() {
    Rig g(25);
    g.travel = true;
    g.place(8000);
    g.tgt[0] = g.tgt[1] = 8300;                                // 처음에 3초 움직여 선 때를 만든다
    g.run(NOON, 365, 25.3f);
    cs_t before = g.v[0].pos;
    bool emg = false;
    for (int k = 0; k < 5 && !emg; k++) {
        g.run(NOON, 10, 25.3f - 0.25f * (k + 1));             // 10초에 0.25도씩
        TempRec m = g.r.lastRec();
        emg = (m.flags & 16) && (m.b & 0xFF) == (uint8_t)TrWhy::EMERGENCY;
    }
    g.run(NOON, 30, 24.0f);
    CHECK(emg && g.v[0].pos < before);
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
        g.place(5000);
        CHECK(g.run(NOON, 900, k ? 25.4f : 24.6f) == 0);
    }
}

// 10초 기록(TempRec): 밤
static void test_record() {
    Rig g(25);
    TempRec m;
    CHECK(!g.r.takeRec(m));                                    // 아직 돌지 않음
    g.run(at(2026, 4, 20, 23, 0), 120, 20);
    m = g.r.lastRec();
    CHECK(!g.whys.empty());
    CHECK(m.flags & 8);                                        // 밤
    CHECK(m.flags & 32);                                       // 시계 있음
    CHECK(!(m.flags & 1) && m.alpha == 0);                     // 6분 전: 속도 없음
    CHECK(m.d == 2000 && m.beta == 0);                         // 6분 전: 예측 없음
    CHECK(m.dtMs == 10000 && fabsf(m.Tm - 20.0f) < 1e-4f);
    CHECK(m.time == at(2026, 4, 20, 23, 0) + m.ms / 1000);
    CHECK((m.mode >> 4) == TEMP_STEP_VERSION);
}

// 기록만으로 다시 돌리면 같은 판단이 나온다 (test/sim/replay_raw.cpp가 하는 일)
static void test_replay_same() {
    Rig g(24);
    g.travel = true;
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
            int i = j[q].window;
            g.tgt[i] = j[q].type == JobType::CLOSE ? 0 : j[q].target;
            g.v[i].posState = PosState::VALID;
        }
        for (int i = 0; i < 2; i++) {                          // 1초에 1초만큼 움직인다 (움직이는 중도 기록에)
            cs_t d = g.tgt[i] - g.v[i].pos;
            g.v[i].moving = d != 0;
            g.v[i].pos += d > 100 ? 100 : (d < -100 ? -100 : d);
            if (g.v[i].pos == 0 && g.tgt[i] == 0) g.v[i].posState = PosState::CLOSED;
        }
        TempRec r;
        if (g.r.takeRec(r)) recs.push_back(r);
    }
    CHECK(recs.size() >= 1060 && recs.size() <= 1080);
    unsigned moved = 0, opened = 0, closed = 0;
    for (auto& r : recs) {
        if (r.flags & 64) moved++;
        uint8_t w = r.b & 0xFF;
        if (w == (uint8_t)TrWhy::PRED_OPEN) opened++;
        if (w == (uint8_t)TrWhy::PRED_CLOSE || w == (uint8_t)TrWhy::HOME || w == (uint8_t)TrWhy::EMERGENCY) closed++;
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
            v[i].moving = (r.win[i] & 32) != 0;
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
    RUN(test_waits_6min_then_opens);
    RUN(test_waits_after_move);
    RUN(test_closes_before_cold);
    RUN(test_vent_shape);
    RUN(test_cold_home_then_close);
    RUN(test_emergency_close);
    RUN(test_invalid_no_jobs);
    RUN(test_sensor_gap_restarts);
    RUN(test_deadband_holds);
    return finish();
}
