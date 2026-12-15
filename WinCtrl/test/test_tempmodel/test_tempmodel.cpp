// 하우스 모형 온도제어의 PC 시험: 해 고도, 추정기, 제어기, 10초 기록과 다시 돌리기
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
        reg.begin(TmParams(), rp, 2, 5);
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
    CHECK(TEMP_STEP_VERSION == 2 && TEMP_REC_VERSION == 3);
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
    Rig(float setC) {
        TmParams ep; TrParams rp;
        r.setSetpoint((int16_t)lroundf(setC * 10));
        r.begin(ep, rp, 15, 5);
        for (int i = 0; i < 2; i++) { v[i].eligible = true; v[i].posState = PosState::VALID; v[i].pos = 1000; v[i].home = 1000; v[i].limit = 15000; }
    }
    // 1초 간격으로 secs초 동안 같은 온도. 만든 잡을 그대로 위치에 반영하고 잡 수를 센다
    unsigned run(uint32_t clk0, uint32_t secs, float tempC, bool valid = true, Job* last = nullptr) {
        unsigned n = 0;
        for (uint32_t s = 0; s < secs; s++, now += 1000) {
            Job j[2];
            uint8_t k = r.tick(now, clk0 ? clk0 + now / 1000 : 0, valid, (int16_t)lroundf(tempC * 10), false, v, j);
            for (uint8_t q = 0; q < k; q++) {
                auto& w = v[j[q].window];
                if (j[q].type == JobType::CLOSE) { w.pos = 0; w.posState = PosState::CLOSED; }
                else { w.pos = j[q].target; w.posState = PosState::VALID; }
                if (last) *last = j[q];
            }
            n += k;
        }
        return n;
    }
};

static void test_night_closes() {
    Rig g(25);
    g.v[0].pos = g.v[1].pos = 5000;
    Job last = {};
    g.run(at(2026, 4, 20, 23, 0), 120, 20, true, &last);
    CHECK(last.type == JobType::CLOSE);
    CHECK(g.v[0].posState == PosState::CLOSED && g.v[1].posState == PosState::CLOSED);
}

static void test_hot_day_opens_slowly() {
    Rig g(25);
    uint32_t noon = at(2026, 4, 20, 12, 0);
    g.run(noon, 120, 30);
    CHECK(g.v[0].pos > 1000 && g.v[1].pos > 1000);
    // 열기는 1분에 최대 0.1 (14000cs의 10% = 1400cs)
    CHECK(g.v[0].pos <= 1000 + 2 * 1400 + 10);
}

// 더 연 뒤 3분(openHoldMs)은 더 열지 않는다 (2026-12-15, 창 효과가 1~2.5분 늦게 보여 지나치게 열던 문제)
static void test_open_hold() {
    Rig g(25);
    uint32_t noon = at(2026, 4, 20, 12, 0);
    g.run(noon, 90, 30);                                       // 첫 판단은 약 70초에
    cs_t first = g.v[0].pos;
    CHECK(first > 1000 && first <= 1000 + 1400 + 10);         // 한 번 엶 (분당 10%)
    g.run(noon + 90, 150, 30);                                 // 연 지 3분이 안 됨 (판단 두 번)
    CHECK(g.v[0].pos == first);
    g.run(noon + 240, 120, 30);
    CHECK(g.v[0].pos > first);                                 // 3분 뒤 다시 엶
}

static void test_cold_closes_fast_and_hard() {
    Rig g(25);
    g.v[0].pos = g.v[1].pos = 1000 + 7000;                     // 반쯤 열림
    uint32_t noon = at(2026, 4, 20, 12, 0);
    g.run(noon, 180, 22);                                      // 설정보다 3도 낮음
    CHECK(g.v[0].pos < 1000 + 7000 - 2 * 7000 / 2 + 100 || g.v[0].posState == PosState::CLOSED);
    g.run(noon + 180, 240, 22);
    CHECK(g.v[0].posState == PosState::CLOSED);                // home을 지나 완전히 닫음
}

static void test_emergency_close() {
    Rig g(25);
    uint32_t noon = at(2026, 4, 20, 12, 0);
    g.v[0].pos = g.v[1].pos = 1000 + 3000;
    g.run(noon, 125, 26.5f);                                   // 제어 판단을 막 지난 뒤
    cs_t before = g.v[0].pos;
    Job last = {};
    unsigned n = g.run(noon + 125, 35, 25.0f, true, &last);    // 30초 안에 1.5도 떨어짐
    CHECK(n > 0);
    CHECK(g.v[0].pos < before);
}

static void test_invalid_no_jobs() {
    Rig g(25);
    CHECK(g.run(at(2026, 4, 20, 12, 0), 300, 35, false) == 0);
}

static void test_no_clock_fallback() {
    Rig g(25);
    g.run(0, 120, 28);                                         // 시계 없음: 설정+2 넘으면 단순 규칙으로 연다
    CHECK(g.v[0].pos > 1000);
    CHECK(g.r.last().fallback);
}

// 불감대 (0.3도, 2026-12-06): 안이면 창을 그대로, 밖이면 움직인다 (시계 없음 = 단순 규칙으로 본다)
static void test_deadband_holds() {
    Rig g(25);
    for (int i = 0; i < 2; i++) g.v[i].pos = 5000;            // 열린 창
    CHECK(g.run(0, 300, 24.8f) == 0);                          // 설정 −0.2도: 전에는 20% 닫았다
    CHECK(g.r.last().hold && g.v[0].pos == 5000);
    CHECK(g.run(0, 120, 24.6f) > 0);                           // 설정 −0.4도: 닫는다
    CHECK(!g.r.last().hold && g.v[0].pos < 5000);
}

// 10초 기록(TempRec)과 월별 평년값
static void test_record_and_climate() {
    float b0, g0;
    TempClimate::normal(1, b0, g0);
    CHECK(b0 < 0 && g0 > 3);
    TempClimate::normal(13, b0, g0);                           // 잘못된 달은 4월
    CHECK(b0 > 12 && b0 < 13);
    Rig g(25);
    TempRec m;
    CHECK(!g.r.takeRec(m));                                    // 아직 돌지 않음
    g.run(at(2026, 4, 20, 23, 0), 120, 20);
    CHECK(g.r.takeRec(m));
    CHECK(m.flags & 1);
    CHECK(m.flags & 8);                                        // 밤
    CHECK(m.flags & 32);                                       // 시계 있음
    CHECK(m.b == 200 && m.alpha == 0);                         // 밤에는 α = 0, b는 처음 값(0.02 × 10000) 그대로
    CHECK(m.uCmd == 0);
    CHECK(m.dtMs == 10000 && fabsf(m.Tm - 20.0f) < 1e-4f);
    CHECK(m.time == at(2026, 4, 20, 23, 0) + m.ms / 1000);
}

// 기록만으로 다시 돌리면 같은 판단이 나온다 (test/sim/replay_raw.cpp가 하는 일)
static void test_replay_same() {
    Rig g(24);
    uint32_t clk0 = at(2026, 4, 20, 9, 0);
    std::vector<TempRec> recs;
    // 3시간: 해가 오르며 더워지다가 구름(급히 식음), 중간에 설정 바꿈
    for (uint32_t s = 0; s < 3 * 3600; s++, g.now += 1000) {
        float T = 22.0f + s / 900.0f;
        if (s > 5400 && s < 5700) T -= (s - 5400) / 120.0f;
        if (s == 7200) g.r.setSetpoint(260), g.r.decideNow();
        Job j[2];
        uint8_t k = g.r.tick(g.now, clk0 + g.now / 1000, true, (int16_t)lroundf(T * 10), s > 9000 && s < 9300, g.v, j);
        for (uint8_t q = 0; q < k; q++) {
            auto& w = g.v[j[q].window];
            if (j[q].type == JobType::CLOSE) { w.pos = 0; w.posState = PosState::CLOSED; }
            else { w.pos = j[q].target; w.posState = PosState::VALID; }
        }
        TempRec r;
        if (g.r.takeRec(r)) recs.push_back(r);
    }
    CHECK(recs.size() >= 1070 && recs.size() <= 1080);
    unsigned decided = 0, moved = 0;
    for (auto& r : recs) { if (r.flags & 64) decided++; if ((r.win[0] | r.win[1]) & 24) moved++; }
    CHECK(decided > 150 && moved > 5);

    TempRegulator p;
    p.setSetpoint(recs[0].setT);
    p.begin(TmParams(), TrParams(), 15, 5);
    int16_t set = recs[0].setT;
    bool same = true;
    for (auto& r : recs) {
        if (r.setT != set) { set = r.setT; p.setSetpoint(set); p.decideNow(); }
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

// 10초 단계 3개를 30초 기록으로: 평균, 합, 그 30초에 있었던 판단과 이동 (2026-12-12)
static void test_packed_record() {
    TempRecPack m;
    TempRec r = {}, o = {};
    CHECK(!m.flush(o));
    for (int k = 0; k < 3; k++) {
        r.time = 1000 + k * 10; r.ms = k * 10000; r.dtMs = 10010;
        r.Tm = 20.0f + k; r.uAvg = 0.1f * k; r.innov = (int16_t)(k * 10);
        r.pos[0] = k * 100;
        r.flags = (uint8_t)(1 | 32 | (k == 1 ? 64 | 16 : 0));
        r.win[0] = (uint8_t)(1 | (k == 1 ? 8 : 0));
        r.win[1] = (uint8_t)(1 | (k == 0 ? 16 : 0));
        r.mode = (uint8_t)((TEMP_STEP_VERSION << 4) | 4);
        CHECK(m.add(r, o) == (k == 2));
    }
    CHECK(fabsf(o.Tm - 21.0f) < 1e-4f && fabsf(o.uAvg - 0.1f) < 1e-4f && o.innov == 10 && o.dtMs == 30030);
    CHECK(o.time == 1020 && o.pos[0] == 200 && o.flags == (1 | 32 | 64 | 16) && o.win[0] == (1 | 8) && o.win[1] == (1 | 16));
    CHECK((o.mode >> 4) == TEMP_REC_VERSION && (o.mode & 15) == 4);
    CHECK(!m.add(r, o) && m.flush(o) && o.Tm == 22.0f && !(o.flags & 64) && o.win[0] == 1 && !m.flush(o));   // 앞 것이 남지 않음
    r.dtMs = 65535;
    CHECK(m.add(r, o) && o.dtMs == 65535);                  // 센서가 끊겼다 돌아온 긴 단계
}

int main() {
    RUN(test_record_and_climate);
    RUN(test_replay_same);
    RUN(test_packed_record);
    RUN(test_sun_shift);
    RUN(test_sun);
    RUN(test_estimator_finds_b);
    RUN(test_night_closes);
    RUN(test_hot_day_opens_slowly);
    RUN(test_open_hold);
    RUN(test_cold_closes_fast_and_hard);
    RUN(test_emergency_close);
    RUN(test_invalid_no_jobs);
    RUN(test_no_clock_fallback);
    RUN(test_deadband_holds);
    return finish();
}
