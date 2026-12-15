// 동작 로그 (2026-12-12): 이벤트 글, 시각, 넘침 막기, 현장 구성(MC·원점 센서 없음)에서 한 동작의 시도·중간·끝이 남는지
//   인자 -v를 주면 만든 로그를 모두 찍는다
#include <cstring>
#include <string>
#include <vector>
#include "../minitest.h"
#include "../../io_Log.h"
#include "../../io_ActText.h"
#include "../../app_Dispatcher.h"
#include "../../dev_Sim.h"
#include "../../Settings.h"
#include "../../Clock.h"

static bool g_verbose = false;

static std::string popAll() {
    std::string all;
    char b[ActLog::OUT_MAX];
    size_t n;
    while ((n = ActLog::pop(b, sizeof(b))) > 0) all.append(b, n);
    return all;
}

static void test_stamp() {
    DateTime t = { 2026, 12, 12, 13, 36, 30 };
    ActLog::begin();
    ActLog::addAt(1500, ActLog::SYS, "처음 %d", 1);
    CHECK(popAll() == "up+1.5s SYS  처음 1\n");             // 시계 모름
    ActLog::setClock(Clock::toSeconds(t), 10000);
    ActLog::addAt(12340, ActLog::WIN1, "둘\n셋");            // 줄바꿈은 빈칸으로 (한 이벤트 = 한 줄)
    ActLog::addAt(9900, ActLog::NET, "앞");                   // 시계를 읽기 조금 전
    CHECK(popAll() == "2026-12-12 13:36:32.3 W1   둘 셋\n2026-12-12 13:36:29.9 NET  앞\n");
    std::string lng;
    for (int i = 0; i < 100; i++) lng += "가";
    ActLog::addAt(10000, ActLog::SYS, "%s", lng.c_str());    // 길면 글자 중간에서 자르지 않는다
    std::string s = popAll();
    size_t body = s.size() - strlen("2026-12-12 13:36:30.0 SYS  ") - 1;
    CHECK(body % 3 == 0 && body > 180 && body < ActLog::LINE_MAX_);
}

static void test_flood() {
    ActLog::begin();
    std::string all;
    for (uint32_t ms = 0; ms < 60000; ms += 50) {            // 1분 동안 초당 20줄 (비상정지 선 떨림)
        ActLog::addAt(ms, ActLog::INPUT_, "떨림");
        if (ms == 30000) ActLog::addAt(ms, ActLog::WIN1, "다른 갈래");
        all += popAll();
    }
    size_t lines = 0;
    for (char c : all) if (c == '\n') lines++;
    CHECK(lines >= ActLog::BURST && lines < ActLog::BURST + 6);
    CHECK(all.find("다른 갈래") != std::string::npos);
    for (uint32_t i = 0; i < 20; i++) ActLog::addAt(600000, ActLog::INPUT_, "잠잠해짐");
    all = popAll();
    CHECK(all.find("줄을 남기지 않음)") != std::string::npos);
    CHECK(all.find("줄을 남기지 않음)") == all.rfind("줄을 남기지 않음)"));
    ActLog::begin();
    for (uint32_t i = 0; i < ActLog::RING + 5u; i++) ActLog::addAt(0, ActLog::USER, "%u", (unsigned)i);
    CHECK(popAll().find("5줄을 남기지 못함") != std::string::npos);
}

// 현장과 같은 구성: MC 없음, 원점 센서 없음, 리밋 스위치로 전류가 끊김
struct Rig {
    Dispatcher d;
    int32_t u[2] = { 3500 * 1000, 1000 * 1000 };             // 실제 위치 (cs/1000)
    int32_t ma[2] = { 400, 400 };
    ControlOutputs out = {};
    uint32_t now = 0, clockS = 0;
    int32_t estopMv = 24000, tempUa = 12000;
    std::vector<std::string> lines;
    void step() {
        ControlInputs in = {};
        in.now = now;
        in.clockS = clockS ? clockS + now / 1000 : 0;
        for (int i = 0; i < 2; i++) {
            bool run = out.dir[i] && out.duty[i] && !(out.dir[i] > 0 && u[i] >= 7000 * 1000) && !(out.dir[i] < 0 && u[i] <= 0);
            in.currentMa[i] = run ? ma[i] : 0;
            in.sensor[i] = SensorState::ABSENT;
        }
        in.estopMv = estopMv;
        in.tempUa = tempUa;
        out = d.step(in);
        for (int i = 0; i < 2; i++) {
            u[i] += out.dir[i] * (int32_t)out.duty[i];
            if (u[i] < 0) u[i] = 0;
            if (u[i] > 7000 * 1000) u[i] = 7000 * 1000;
        }
        ActEvent e;
        while (d.acts().pop(e)) {
            char t[260], l[300];
            ActText::format(e, t, sizeof(t));
            CHECK(strcmp(t, "?") != 0 && strlen(t) < ActLog::LINE_MAX_);
            snprintf(l, sizeof(l), "%lu.%02lu %s %s", (unsigned long)(e.ms / 1000), (unsigned long)(e.ms % 1000 / 10),
                     e.win < 2 ? (e.win ? "W2" : "W1") : "--", t);
            if (g_verbose) printf("    %s\n", l);
            lines.push_back(l);
        }
        now += CONTROL_PERIOD_MS;
    }
    void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += CONTROL_PERIOD_MS) step(); }
    // 그 글이 차례대로 나오는지. 찾은 뒤부터 이어 찾는다
    size_t at = 0;
    bool next(const char* a, const char* b = "") {
        for (size_t i = at; i < lines.size(); i++)
            if (lines[i].find(a) != std::string::npos && lines[i].find(b) != std::string::npos) { at = i + 1; return true; }
        printf("    not found after line %u: %s %s\n", (unsigned)at, a, b);
        return false;
    }
    size_t count(const char* a) const { size_t n = 0; for (auto& l : lines) if (l.find(a) != std::string::npos) n++; return n; }
    void mark(const char* s) { if (g_verbose) printf("  -- %s\n", s); at = lines.size(); }
};

static Settings siteSettings() {
    Settings s;
    SettingsRules::defaults(s);
    for (int i = 0; i < 2; i++) {
        WindowSettings& w = s.win[i];
        w.upTime = 7000; w.downTime = 7000; w.homeTime = 500; w.iMaxUp = w.iMaxDn = 1000;
    }
    s.temp.sensorAuto = true;
    s.temp.setT = 250;
    return s;
}

static void test_flow() {
    Rig r;
    Settings st = siteSettings();
    DateTime t = { 2026, 12, 12, 13, 0, 0 };
    r.clockS = Clock::toSeconds(t);
    r.d.begin(Model::W50, st, 0);
    r.mark("켜짐: 위치 찾기");
    Alert man = { AlertType::MODE_MANUAL, 0xFF, Cause::NONE };
    r.d.alert(man, 0);
    r.run(90000);
    CHECK(r.next("점검 끝", "온도 센서 있음"));
    r.at = 0;
    CHECK(r.next("W1", "시도: 위치를 몰라") && r.next("W1", "모터 하강 시작: 원점 잡기, 하한까지, 위치 모름") && r.next("W1", "모터 하강 중"));
    CHECK(r.next("W1", "위치 찾음: 34.99초") && r.next("W1", "하한에 닿음(전류 끊김)") && r.next("W1", "모터 상승 시작: 목표로"));
    CHECK(r.next("W1", "모터 상승 끊음: 목표 도착") && r.next("W1", "끝: 쉼"));

    r.mark("사용자 이동, 움직이는 중 목표 바꿈, 정지");
    Job j = {};
    j.type = JobType::MOVE; j.source = JobSource::ENCODER; j.window = 0; j.target = 6000;
    r.d.job(j, r.now);
    r.run(5000);
    j.target = 2000;
    r.d.job(j, r.now);
    r.run(5000);
    Alert stop = { AlertType::STOP_ALL, 0xFF, Cause::NONE };
    r.d.alert(stop, r.now);
    r.run(1000);
    CHECK(r.next("시도: 사용자", "-> 84.7%(60.00초)") && r.next("모터 상승 시작") && r.next("모터 상승 중: 2초 뒤 전류 400mA"));
    CHECK(r.next("목표 바뀜: 사용자") && r.next("모터 상승 끊음: 방향 전환") && r.next("모터 하강 시작"));
    CHECK(r.next("모터 하강 끊음: 사용자 정지") && r.next("끝: 쉼", "마지막 사용자 정지"));

    r.mark("가만히 있으면 남지 않음");
    size_t n = r.lines.size();
    r.run(600000);
    CHECK(r.lines.size() == n);

    r.mark("비상정지");
    j.window = 1; j.target = 5000;
    r.d.job(j, r.now);
    r.run(4000);
    r.estopMv = 0;
    r.run(1000);
    r.d.job(j, r.now);
    r.run(1000);
    r.estopMv = 24000;
    r.run(1500);
    CHECK(r.next("W2", "시도: 사용자") && r.next("비상정지 눌림") && r.next("W2", "끊음: 비상정지") && r.next("W2", "끝: 비상정지로 멈춤"));
    CHECK(r.next("W2", "거절: 사용자의 이동, 비상정지로 멈춤") && r.next("비상정지 풀림"));

    r.mark("과부하");
    r.ma[1] = 2500;
    j.target = 6500;
    r.d.job(j, r.now);
    r.run(10000);
    CHECK(r.next("W2 판정 과부하: 상승 중", "(경계 1000mA)"));
    CHECK(r.next("끊음: 과부하") && r.next("W2", "끝: 고장으로 멈춤") && r.next("모터 하강 시작: 과부하 되돌림") && r.next("되돌림 끝"));
    r.ma[1] = 400;
    Alert clr = { AlertType::CLEAR_FAULT, 1, Cause::NONE };
    r.d.alert(clr, r.now);
    r.run(1000);
    CHECK(r.next("고장 해제: 과부하"));

    r.mark("무전류: 모터 선 빠짐");
    r.ma[0] = 0;
    j.window = 0; j.target = 6000;
    r.d.job(j, r.now);
    r.run(3000);
    CHECK(r.next("W1", "시도") && r.next("판정 전류 없음: 상승 중 전류 0mA (경계 100mA)") && r.next("끊음: 전류 없음") && r.next("끝: 쉼"));
    r.ma[0] = 400;

    r.mark("자동: 더움 → 판단과 이동");
    Alert aut = { AlertType::MODE_AUTO, 0xFF, Cause::NONE };
    r.tempUa = 13600;                                         // 30도
    r.d.alert(aut, r.now);
    r.run(150000);
    CHECK(r.next("판단: W1,W2 이동,", "목표 25.0도") && r.next("시도: 온도제어"));   // 판단 온도는 추정값에 2분 기울기를 더한 값이라 30도와 다르다
    r.mark("온도 센서 끊김, 돌아옴");
    r.tempUa = 0;
    r.run(5000);
    r.tempUa = 12800;
    r.run(2000);
    CHECK(r.next("온도 센서 끊김: 0") && r.next("온도 센서 돌아옴"));

    r.mark("측정");
    r.d.alert(man, r.now);
    r.run(20000);
    Job c = {};
    c.type = JobType::CALIBRATE; c.source = JobSource::ENCODER; c.window = 0;
    r.d.job(c, r.now);
    r.run(420000);
    CHECK(r.next("시도: 이동 시간 측정") && r.next("측정 1") && r.next("측정 2") && r.next("측정 3") && r.next("측정 4"));
    CHECK(r.next("측정 5 끊으며 내림 1구간") && r.next("흘러내림 재기, 쉼") && r.next("측정 5 끊으며 내림 11구간"));
    CHECK(r.next("측정 완료: 상승 69.99초") && r.next("측정 흘러내림") && r.next("끝: 쉼"));
    CHECK(r.d.acts().dropped() == 0);
}

static void test_flow_var() {
    Rig r;
    Settings st = siteSettings();
    st.temp.setT = 200;
    DateTime t = { 2026, 12, 12, 7, 0, 0 };
    r.clockS = Clock::toSeconds(t);
    r.tempUa = 8000;                                          // 12.5도
    r.mark("변온관리 아침부터");
    r.d.begin(Model::W50, st, 0);
    Alert var = { AlertType::MODE_VAR, 0xFF, Cause::NONE };
    r.d.alert(var, 0);
    r.run(3600000 + 1800000);                                 // 08:30
    CHECK(r.next("변온관리 단계 --- -> NGT") && r.next("변온관리 단계 NGT -> MOR"));
    r.tempUa = 10600;                                         // 20.6도: 오전 환기
    r.run(600000);
    CHECK(r.next("오전 환기 시도") && r.next("시도: 온도제어") && r.next("오전 환기 다 열림") && r.next("오전 환기 끝, 창을 닫음: 정한 시간이 지남"));
    CHECK(r.next("변온관리 단계 AMV -> DAY"));
    CHECK(r.count("오전 환기 시도") == 1);
}

// 모든 이벤트의 글이 가장 긴 값에서도 잘리지 않는지
static void test_lengths() {
    char t[300];
    for (int a = 0; a <= (int)Act::QUEUE_FULL; a++)
        for (int k = 0; k < 13; k++) {
            ActEvent e = { 0, (Act)a, 0, (uint8_t)k, (uint8_t)k, (uint8_t)(k & 1), { 118000, 999, 118000, 999, 118000, 10000 } };
            ActText::format(e, t, sizeof(t));
            if (strlen(t) >= ActLog::LINE_MAX_) printf("    %u bytes: %s\n", (unsigned)strlen(t), t);
            CHECK(strlen(t) > 0 && strlen(t) < ActLog::LINE_MAX_ && strcmp(t, "?") != 0);
        }
}

int main(int argc, char** argv) {
    g_verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    RUN(test_stamp);
    RUN(test_flood);
    RUN(test_flow);
    RUN(test_flow_var);
    RUN(test_lengths);
    return finish();
}
