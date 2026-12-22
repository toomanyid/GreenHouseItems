// 온실 모형 (2026-12-22). 펌웨어에 들어가지 않는다.
// 사용자 결정 (2026-12-22):
//   알 수 있는 것은 넣어 가며 제어에 쓴다: 잰 온도 T, 그 변화량 v(최근 6분 가중 기울기, 반감기 2분), 두 창의 개도(우리 동작), 시각.
//   외부 요인은 셋으로 받는다: 해, 바깥 온도, 바람. 나중에 외부 센서가 한꺼번에 준다. 정보가 없으면 고정값으로 동작한다:
//     해 = 맑은 날 구름 없음(그 시각 해 고도), 바깥 온도 = 4도, 바람 = 기본값.
//   그 밖의 외부 요인(구름, 습도, 비 …)은 모두 바람으로 처리한다: 바람은 창과 틈으로 바뀌는 공기의 세기(b, UA)를 바꾼다.
//   하우스 자체의 값(창 세기 b, 효과가 늦게 오는 시간 D, 퍼지는 시간 tau, 흙·작물 덩어리 k, 해 세기 g)은 기록에 맞춘 고정값.
// 하우스 (1분 단위, 공기 열용량 1):
//   dT/dt  = q − (UA + b·ue)·W(바람)·(T − Tout) − k(T − Tm)
//   dTm/dt = (k/MASS)(T − Tm)                       흙·작물·구조물 (천천히 따라감)
//   due/dt = (u(t − D) − ue) / tau                  창 효과: D초 늦게 시작해 tau로 퍼짐
//   q: 예측을 시작하는 순간 모형의 dT/dt가 잰 v와 같도록 정하고(그때의 해, 난방 등 모두 여기에),
//      그 뒤는 해 모양(g × 해 × 고도 sin)만큼 바꾼다
// 이 파일은 보드 기록(raw)으로 "지금부터 H분 뒤 온도"를 모형이 얼마나 맞히는지 보고, 하우스 고정값을 고른다.
// 견주는 것: 그대로(T), 속도만(T + v·H, 01.08의 P), 모형.
//   g++ -std=c++11 -O2 -I. test/sim/greenhouse.cpp Sun.cpp Clock.cpp -o /tmp/gh
//   /tmp/gh raw1.csv raw2.csv ...            : 모든 날을 합쳐 고정값 고르기, 날마다 결과
//   /tmp/gh ... b=0.2 D=90 tau=240 k=0.5 g=0.6 : 그 값으로만 평가 (고르지 않음)
//   /tmp/gh ... vent=53                       : 환기량 모양 VENT EXP (−100~100, 0 = 개도에 곧게 비례, 기본 0)
//   /tmp/gh ... tout=asos.txt                 : 바깥 온도를 시간별 관측으로 (한 줄에 "YYYYMMDDHHMI 기온", 사이는 곧게 잇는다)
//                                               없는 시각은 고정값 4도
// 기록은 모양 1~4 모두 읽는다(앞 14칸만 씀). 같은 시각 기록은 하나만 쓴다. 기록이 75초 넘게 끊기면 따로 이어 본다.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
#include <map>
#include "Sun.h"
#include "Clock.h"

static const double LAT = 36.5, LON = 127.5, TZ = 9;
static const double UA = 0.018;     // 12/04 기록에 맞춘 값 (바람 없는 날), 고정
static const double MASS = 4.0;     // 흙·작물 덩어리 열용량 (공기의 배수), 고정

// 외부 요인. 센서가 없으면 이 고정값으로 동작한다 (2026-12-22 사용자 결정)
struct Outside {
    double sun  = 1.0;   // 맑음 비율 (1 = 구름 없음)
    double tout = 4.0;   // 바깥 온도 (도)
    double wind = 0.0;   // 바람 (기본값 0 = 하우스 고정값을 맞춘 보통 상태). 구름, 습도 등 나머지 외부 요인도 여기에
};
static Outside OUT;
// 바깥 온도 시간별 관측 (넣었을 때만). 2000-01-01부터 초 → 기온
static std::vector<std::pair<uint32_t, double>> TOUT_OBS;
static double toutAt(double t) {
    const auto& o = TOUT_OBS;
    if (o.empty()) return OUT.tout;
    auto it = std::lower_bound(o.begin(), o.end(), std::make_pair((uint32_t)t, -1e9));
    if (it == o.end() || it == o.begin()) return OUT.tout;
    auto lo = it - 1;
    if (it->first - lo->first > 3 * 3600) return OUT.tout;
    double a = (t - lo->first) / (double)(it->first - lo->first);
    return lo->second + (it->second - lo->second) * a;
}
// 바람이 공기 바뀜을 몇 배로 하는가. 기본값에서 1. 바람 센서가 생기면 기록으로 모양을 정한다 (지금은 1 고정)
static double windFactor(double /*wind*/) { return 1.0; }

struct Rec { uint32_t t; double T, u, S; int day; double x[2], xTop[2]; double set; int pos[2], home[2], limit[2]; };   // x: 창마다 home 위로 연 초

// 환기량 (2026-12-22 사용자 결정). 창마다 home~top 개도 p(0~1)에서 (1 − e^(−k·p)) ÷ (1 − e^(−k)), k = VENT EXP ÷ 10.
// VENT EXP는 설정 정수 −100~100, 0이면 개도 비례(기본). 양수는 처음 열 때 효과가 크고 포화, 음수는 반대.
// 사용자 말(home+40초에 약 80%)은 약 53이지만 9일 기록은 개도 비례가 더 맞아, 현장 시험 전까지 0으로 한다
static int VENT_EXP = 0;
static double ventOf(double x, double xTop) {
    if (x <= 0 || xTop <= 0) return 0;
    double p = x > xTop ? 1 : x / xTop;
    double k = VENT_EXP / 10.0;
    if (fabs(k) < 1e-6) return p;
    return (1 - exp(-k * p)) / (1 - exp(-k));
}
static void setVent(Rec& r) { r.u = (ventOf(r.x[0], r.xTop[0]) + ventOf(r.x[1], r.xTop[1])) / 2; }

static bool parseLine(const char* line, Rec& r) {
    if (line[0] != '2') return false;
    const char* f[30]; int n = 0; f[n++] = line;
    for (const char* c = line; *c && n < 30; c++) if (*c == ',') f[n++] = c + 1;
    if (n < 14) return false;
    DateTime dt;
    if (!Clock::parse(std::string(line, f[1] - 1 - line).c_str(), dt)) return false;
    r.t = Clock::toSeconds(dt);
    r.day = dt.month * 100 + dt.day;
    r.T = atof(f[3]);
    r.set = atof(f[5]);
    for (int i = 0; i < 2; i++) {
        double pos = atof(f[6 + i * 4]), home = atof(f[7 + i * 4]), lim = atof(f[8 + i * 4]);
        r.pos[i] = (int)pos; r.home[i] = (int)home; r.limit[i] = (int)lim;
        r.x[i] = (pos - home) / 100.0; r.xTop[i] = (lim - home) / 100.0;
    }
    setVent(r);
    r.S = Sun::pattern(r.t, LAT, LON, TZ);
    return true;
}

struct Params { double b, D, tau, k, g; };   // 하우스 고정값

// 한 구간을 10초 칸으로 펴 둔다 (해, 개도, 잰 온도). 기록 i는 칸 at[i]에 있다.
struct Seg {
    std::vector<Rec> r;
    std::vector<double> u, S, Tm;   // 칸마다: 개도(기록 사이 곧게), 맑은 날 해, 잰 온도(앞 기록 값)
    std::vector<int> at;
    std::vector<double> v;          // 기록마다 01.08과 같은 v
    std::vector<int> j3, j6;        // 기록마다 3분, 6분 뒤 기록 (없으면 -1)
    std::vector<char> moved3, moved6;
};
static std::vector<Seg> segs;
static const double DT = 10;

// 01.08과 같은 v: 최근 6분 가중 기울기(반감기 2분), 도/분
static double slopeAt(const std::vector<Rec>& r, size_t i) {
    double sw = 0, st = 0, sT = 0, stt = 0, stT = 0;
    for (size_t j = i + 1; j-- > 0;) {
        double age = (double)(r[i].t - r[j].t);
        if (age > 360) break;
        double w = pow(0.5, age / 120.0), x = -age / 60.0;
        sw += w; st += w * x; sT += w * r[j].T; stt += w * x * x; stT += w * x * r[j].T;
    }
    double den = sw * stt - st * st;
    return den > 1e-9 ? (sw * stT - st * sT) / den : 0;
}

static void prepare(Seg& g) {
    const std::vector<Rec>& r = g.r;
    int n = (int)((r.back().t - r[0].t) / DT) + 1;
    g.u.resize(n); g.S.resize(n); g.Tm.resize(n);
    size_t k = 0;
    for (int c = 0; c < n; c++) {
        double t = r[0].t + c * DT;
        while (k + 1 < r.size() && r[k + 1].t <= t) k++;
        double a = k + 1 < r.size() ? (t - r[k].t) / (double)(r[k + 1].t - r[k].t) : 0;
        g.u[c] = k + 1 < r.size() ? r[k].u + (r[k + 1].u - r[k].u) * a : r[k].u;
        g.Tm[c] = r[k].T;
        g.S[c] = Sun::pattern((uint32_t)t, LAT, LON, TZ);
    }
    for (size_t i = 0; i < r.size(); i++) {
        g.at.push_back((int)lround((r[i].t - r[0].t) / DT));
        g.v.push_back(slopeAt(r, i));
        for (int h = 0; h < 2; h++) {
            double tEnd = r[i].t + (h ? 360 : 180);
            size_t j = i;
            while (j < r.size() && r[j].t < tEnd - 5) j++;
            int jj = (j < r.size() && fabs((double)r[j].t - tEnd) <= 20) ? (int)j : -1;
            bool mv = false;
            for (size_t q = i; q-- > 0 && r[i].t - r[q].t <= 180;) if (fabs(r[q].u - r[i].u) > 0.01) mv = true;
            if (jj >= 0) for (int q = (int)i; q <= jj; q++) if (fabs(r[q].u - r[i].u) > 0.01) mv = true;
            (h ? g.j6 : g.j3).push_back(jj);
            (h ? g.moved6 : g.moved3).push_back(mv);
        }
    }
}

static const int NH = 2;
static const double HMIN[NH] = { 3, 6 };
enum { SUB_ALL, SUB_MOVE, SUB_STEADY, NSUB };
static const char* SUBNAME[NSUB] = { "낮 전체", "창 움직임 앞뒤", "창 그대로" };

struct Acc {
    double se[NH][3][NSUB]; long n[NH][NSUB];    // 방법: 0 그대로, 1 속도만, 2 모형
    Acc() { memset(this, 0, sizeof *this); }
    void add(const Acc& o) { for (int h = 0; h < NH; h++) for (int s = 0; s < NSUB; s++) { n[h][s] += o.n[h][s]; for (int m = 0; m < 3; m++) se[h][m][s] += o.se[h][m][s]; } }
    double rms(int h, int m, int s) const { return n[h][s] ? sqrt(se[h][m][s] / n[h][s]) : NAN; }
    double score() const { return rms(0, 2, SUB_MOVE) + rms(1, 2, SUB_MOVE); }
};

// 한 구간을 처음부터 돌며 매 기록에서 3분, 6분 뒤를 예측한다. 날마다 따로 모은다.
static void evalSeg(const Seg& g, const Params& p, std::map<int, Acc>& out) {
    const std::vector<Rec>& r = g.r;
    int dC = (int)lround(p.D / DT);
    double fa = 1 - exp(-DT / p.tau), km = p.k / MASS * DT / 60.0;
    auto uD = [&](int c) { int q = c - dC; return g.u[q < 0 ? 0 : q]; };
    double Tm = r[0].T, ue = uD(0);   // 관측기: 흙 온도와 창 효과는 기록된 개도와 잰 온도로 이어 간다
    int cSim = 0;
    for (size_t i = 0; i < r.size(); i++) {
        while (cSim < g.at[i]) { Tm += km * (g.Tm[cSim] - Tm); ue += (uD(cSim) - ue) * fa; cSim++; }
        if (r[i].S < 0.05 || r[i].t - r[0].t < 360) continue;   // 낮만, 기울기가 6분 모인 뒤
        int j3 = g.j3[i], j6 = g.j6[i];
        if (j3 < 0 && j6 < 0) continue;
        double v = g.v[i];
        double T = r[i].T, tm = Tm, e = ue;
        double W = windFactor(OUT.wind);
        double To = toutAt(r[i].t);   // 예측 6분 동안은 그대로
        double q0 = v + (UA + p.b * e) * W * (T - To) + p.k * (T - tm), S0 = g.S[g.at[i]];
        int cEnd = j6 >= 0 ? g.at[j6] : g.at[j3];
        double T3 = NAN, T6 = NAN;
        for (int c = g.at[i]; c < cEnd; c++) {
            double dT = q0 + p.g * OUT.sun * (g.S[c] - S0) - (UA + p.b * e) * W * (T - To) - p.k * (T - tm);
            tm += km * (T - tm);
            T += dT * DT / 60.0;
            e += (uD(c) - e) * fa;
            if (j3 >= 0 && c + 1 == g.at[j3]) T3 = T;
        }
        if (j6 >= 0) T6 = T;
        Acc& a = out[r[i].day];
        for (int h = 0; h < NH; h++) {
            int j = h ? j6 : j3; if (j < 0) continue;
            double H = (r[j].t - r[i].t) / 60.0, act = r[j].T;
            double pred[3] = { r[i].T, r[i].T + v * H, h ? T6 : T3 };
            int subs[2] = { SUB_ALL, (h ? g.moved6[i] : g.moved3[i]) ? SUB_MOVE : SUB_STEADY };
            for (int s : subs) { a.n[h][s]++; for (int m = 0; m < 3; m++) a.se[h][m][s] += (pred[m] - act) * (pred[m] - act); }
        }
    }
}

static Acc evalAll(const Params& p, std::map<int, Acc>* perDay = nullptr) {
    std::map<int, Acc> d;
    for (const Seg& s : segs) evalSeg(s, p, d);
    Acc all;
    for (auto& kv : d) all.add(kv.second);
    if (perDay) *perDay = d;
    return all;
}

// 한 번 훑어 모든 날 합친 것과 날마다 가장 맞는 값을 같이 찾는다
static Params searchBest(std::map<int, Params>& bestDay) {
    static const double B[] = { 0.05, 0.10, 0.15, 0.20, 0.30, 0.40, 0.60 };
    static const double Ds[] = { 0, 30, 60, 90, 120, 150, 180 };
    static const double TAU[] = { 30, 60, 120, 240, 480 };
    static const double K[] = { 0, 0.2, 0.5, 1.0 };
    static const double G[] = { 0.3, 0.6, 1.0, 1.5 };
    Params best = { 0.2, 90, 240, 0.5, 0.6 }; double bs = 1e9;
    std::map<int, double> bsDay;
    for (double b : B) for (double D : Ds) for (double tau : TAU) for (double k : K) for (double gs : G) {
        Params p = { b, D, tau, k, gs };
        std::map<int, Acc> d; Acc a = evalAll(p, &d);
        if (a.score() < bs) { bs = a.score(); best = p; }
        for (auto& kv : d) {
            double s = kv.second.score();
            if (kv.second.n[0][SUB_MOVE] < 10 || std::isnan(s)) continue;
            if (!bsDay.count(kv.first) || s < bsDay[kv.first]) { bsDay[kv.first] = s; bestDay[kv.first] = p; }
        }
    }
    return best;
}

static void printAcc(const char* name, const Acc& a) {
    printf("%s\n", name);
    printf("  %-16s %4s %7s %7s %7s %6s\n", "구간", "H분", "그대로", "속도만", "모형", "건수");
    for (int s = 0; s < NSUB; s++) for (int h = 0; h < NH; h++)
        printf("  %-16s %4.0f %7.3f %7.3f %7.3f %6ld\n", SUBNAME[s], HMIN[h], a.rms(h, 0, s), a.rms(h, 1, s), a.rms(h, 2, s), a.n[h][s]);
}

#ifndef GH_NO_MAIN
int main(int argc, char** argv) {
    std::vector<Rec> all;
    Params fixedP = { 0.2, 90, 240, 0.5, 0.6 }; bool fixed = false;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i]; const char* eq = strchr(a, '=');
        if (eq) {
            double v = atof(eq + 1); std::string k(a, eq - a); bool fixedSave = fixed; fixed = true;
            if (k == "b") fixedP.b = v; else if (k == "D") fixedP.D = v; else if (k == "tau") fixedP.tau = v;
            else if (k == "k") fixedP.k = v; else if (k == "g") fixedP.g = v;
            else if (k == "vent") { VENT_EXP = (int)lround(v); fixed = fixedSave; }
            else if (k == "tout") {
                FILE* f = fopen(eq + 1, "r");
                if (!f) { fprintf(stderr, "못 엶: %s\n", eq + 1); return 1; }
                char ln[256];
                while (fgets(ln, sizeof ln, f)) {
                    int Y, M, D, h, mi; double ta;
                    if (sscanf(ln, "%4d%2d%2d%2d%2d %lf", &Y, &M, &D, &h, &mi, &ta) != 6 || ta < -50) continue;
                    DateTime dt = { (uint16_t)Y, (uint8_t)M, (uint8_t)D, (uint8_t)h, (uint8_t)mi, 0 };
                    TOUT_OBS.push_back({ Clock::toSeconds(dt), ta });
                }
                fclose(f);
                std::sort(TOUT_OBS.begin(), TOUT_OBS.end());
                fixed = fixedSave;
            }
            else { fprintf(stderr, "모르는 값: %s\n", a); return 1; }
            continue;
        }
        FILE* f = fopen(a, "r");
        if (!f) { fprintf(stderr, "못 엶: %s\n", a); return 1; }
        char line[1024]; Rec r;
        while (fgets(line, sizeof line, f)) if (parseLine(line, r)) all.push_back(r);
        fclose(f);
    }
    if (all.empty()) { fprintf(stderr, "기록 없음\n"); return 1; }
    for (Rec& r : all) setVent(r);   // vent= 는 파일보다 뒤에 올 수 있다
    std::sort(all.begin(), all.end(), [](const Rec& x, const Rec& y) { return x.t < y.t; });
    std::vector<Rec> u;
    for (const Rec& r : all) if (u.empty() || r.t > u.back().t + 2) u.push_back(r);
    for (const Rec& r : u) {
        if (segs.empty() || r.t - segs.back().r.back().t > 75) segs.push_back(Seg());
        segs.back().r.push_back(r);
    }
    std::vector<Seg> keep;
    for (Seg& s : segs) if (s.r.size() > 30) { prepare(s); keep.push_back(s); }
    segs.swap(keep);
    printf("기록 %zu건, 이어진 구간 %zu개\n\n", u.size(), segs.size());

    std::map<int, Params> bestDay;
    Params p = fixed ? fixedP : searchBest(bestDay);
    std::map<int, Acc> d; Acc a = evalAll(p, &d);
    if (TOUT_OBS.empty()) printf("외부(고정): 해 맑음 %.1f, 바깥 %.0f도, 바람 %.0f\n", OUT.sun, OUT.tout, OUT.wind);
    else printf("외부: 해 맑음 %.1f(고정), 바깥 관측 %zu시간(없는 시각 %.0f도), 바람 %.0f(고정)\n", OUT.sun, TOUT_OBS.size(), OUT.tout, OUT.wind);
    printf("환기량 모양: VENT EXP %d (%s), 개도 30%%에서 환기량 %.0f%%\n", VENT_EXP, VENT_EXP ? "지수" : "개도 비례", 100 * ventOf(30, 100));
    printf("하우스 고정값%s: b %.2f, D %.0f초, tau %.0f초, k %.2f, 해 g %.1f (UA %.3f, 덩어리 %.0f배)\n\n",
           fixed ? "(넣은 값)" : "(모든 날에 가장 맞는 값)", p.b, p.D, p.tau, p.k, p.g, UA, MASS);
    printAcc("모든 날 (오차 RMS, 도)", a);
    printf("\n날마다: 창 움직임 앞뒤 RMS (H 3분 / 6분), 그 날에만 가장 맞는 값\n");
    printf("  %-6s %13s %13s %13s   %s\n", "날", "속도만", "모형(고정)", "모형(그날)", "그날 값 b D tau k g");
    for (auto& kv : d) {
        const Acc& x = kv.second;
        if (x.n[0][SUB_MOVE] < 10) continue;
        Params q = fixed || !bestDay.count(kv.first) ? p : bestDay[kv.first];
        std::map<int, Acc> dq; evalAll(q, &dq);
        const Acc& y = dq[kv.first];
        printf("  %2d/%02d  %6.3f/%6.3f %6.3f/%6.3f %6.3f/%6.3f   %.2f %3.0f %3.0f %.2f %.1f\n", kv.first / 100, kv.first % 100,
               x.rms(0, 1, SUB_MOVE), x.rms(1, 1, SUB_MOVE), x.rms(0, 2, SUB_MOVE), x.rms(1, 2, SUB_MOVE),
               y.rms(0, 2, SUB_MOVE), y.rms(1, 2, SUB_MOVE), q.b, q.D, q.tau, q.k, q.g);
    }
    return 0;
}
#endif
