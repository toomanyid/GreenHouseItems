// 온실 모형으로 두 온도제어를 견준다 (2026-12-22). 펌웨어에 들어가지 않는다.
//   A: 01.08 "반응 보고 다시" (test/sim/v108에 얼려 둔 사본)
//   B: 01.09 "모형 예측" (펌웨어 app_TempRegulator 그대로): 매 판단에 모형으로 "환기량을 그대로 두면 / 바꾸면 몇 분 뒤
//      몇 도인가"를 계산해 목표(설정 ± 불감대)에 가장 가까워지는 환기량 변화를 고른다. 아직 오지 않은 효과도 모형이 안다.
// 하우스(닫힌 고리): 기록마다 그날 하우스 값(greenhouse.cpp가 그날에 가장 맞춘 b D tau k g)으로
//   "창 말고 들어온 열" q(t)를 기록에서 거꾸로 구한다 (해, 난방, 구름 모두 여기에). 기록된 창 그대로 돌리면 기록 온도가 그대로 나온다.
//   그 q(t)에 각 제어가 움직인 창을 넣어 온도를 다시 만든다. 환기량은 개도 비례(VENT EXP 0). 창은 1초에 1초만큼(0.01초 = 1) 움직인다.
// 제어 B가 쓰는 하우스 값은 모든 날 하나의 고정값(일반 값)이라, 그날 실제 하우스와 다르다 (알 수 없는 것은 고정).
//   g++ -std=c++11 -O2 -I. test/sim/gh_compare.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp -o /tmp/ghc
//   /tmp/ghc raw*.csv [tout=asos.txt] [plant=fixed] [H=12] [cold=2] [gain=0.003] [gap=60] [cb= cD= ctau=] [trace=1222,1200,1500]
//   tout= 는 하우스(기록에서 열 구하기)의 바깥 온도. 01.09 제어기는 바깥 온도를 모르므로 늘 4도 (cto=로 바꿈)
#define GH_NO_MAIN
#include "greenhouse.cpp"
#include "app_TempRegulator.h"
namespace v108 {
#include "v108/app_TempRegulator.h"
#include "v108/app_TempRegulator.cpp"
}

// 제어 B (01.09) 값. 기본은 펌웨어 TrParams 그대로
static TrParams RP;
static Params ctrlP() { Params p = { RP.mB, RP.mDelayS, RP.mTauS, RP.mK, RP.mG }; return p; }
static double BAND = 0.5;
static int TRACE_DAY = 0, TRACE_FROM = 0, TRACE_TO = 0;   // trace=1222,1200,1430: 그날 그 시각(시분) 1분마다 온도와 환기량
static std::map<int, std::string> TRACE[3];

struct Win { double pos; int home, limit; double target; bool closed; };
static double uOf(const Win w[2]) { return (ventOf(w[0].pos - w[0].home, w[0].limit - w[0].home) + ventOf(w[1].pos - w[1].home, w[1].limit - w[1].home)) / 2; }

struct Day {
    long n = 0, coldOpen = 0, hot = 0; double coldOpenDm = 0, seHot = 0, maxHot = 0, motorS = 0, repErr = 0; long moves = 0;
    void add(const Day& o) { n += o.n; coldOpen += o.coldOpen; hot += o.hot; coldOpenDm += o.coldOpenDm; seHot += o.seHot; maxHot = std::max(maxHot, o.maxHot); motorS += o.motorS; moves += o.moves; repErr = std::max(repErr, o.repErr); }
};

enum Ctl { REC, A108, BMPC, NCTL, REPLAY };
static const char* CTLNAME[NCTL] = { "기록(그때)", "01.08", "01.09 모형 예측" };

// 한 구간을 한 제어로. plant: 하우스 값
static void runSeg(const Seg& g, const Params& pl, Ctl ctl, std::map<int, Day>& out) {
    const std::vector<Rec>& r = g.r;
    int n = (int)g.u.size();
    // 10초 칸 기록 온도 (곧게), 설정
    std::vector<double> Tg(n), setG(n);
    for (size_t i = 0; i + 1 < r.size(); i++)
        for (int c = g.at[i]; c <= g.at[i + 1] && c < n; c++) {
            double a = g.at[i + 1] > g.at[i] ? (c - g.at[i]) / (double)(g.at[i + 1] - g.at[i]) : 0;
            Tg[c] = r[i].T + (r[i + 1].T - r[i].T) * a; setG[c] = r[i].set;
        }
    int dC = (int)lround(pl.D / DT);
    double fa = 1 - exp(-DT / pl.tau), km = pl.k / MASS * DT / 60.0;
    // q 구하기
    std::vector<double> q(n, 0);
    {
        double Tm = Tg[0], ue = g.u[0];
        for (int c = 0; c + 1 < n; c++) {
            double To = toutAt(r[0].t + c * DT);
            q[c] = (Tg[c + 1] - Tg[c]) * 60.0 / DT + (UA + pl.b * ue) * (Tg[c] - To) + pl.k * (Tg[c] - Tm);
            Tm += km * (Tg[c] - Tm);
            ue += (g.u[std::max(0, c - dC)] - ue) * fa;
        }
    }
    Win w[2];
    for (int i = 0; i < 2; i++) { w[i] = { (double)r[0].pos[i], r[0].home[i], r[0].limit[i], (double)r[0].pos[i], r[0].pos[i] <= 0 }; }
    v108::TempRegulator reg; reg.begin(TmParams(), v108::TrParams()); double regSet = -1;
    TempRegulator mpc; mpc.begin(TmParams(), RP); double mpcSet = -1;
    std::vector<double> uS(n);
    double T = Tg[0], Tm = Tg[0], ue = g.u[0];
    double prevPos[2] = { w[0].pos, w[1].pos }; bool prevMv[2] = { false, false };
    size_t k = 0;
    for (int c = 0; c < n; c++) {
        uint32_t t = r[0].t + (uint32_t)(c * DT);
        while (k + 1 < r.size() && g.at[k + 1] <= c) k++;
        double set = setG[c];
        double Tc = ctl == REC ? Tg[c] : T;   // 이 칸의 온도 (아래에서 다음 칸으로 넘어가기 전)
        if (ctl == REPLAY) { for (int i = 0; i < 2; i++) w[i].pos = w[i].target = r[k].pos[i]; }
        if (ctl == REC) {
            T = Tg[c]; uS[c] = g.u[c];
            for (int i = 0; i < 2; i++) w[i].pos = r[k].pos[i];
        } else {
            uS[c] = ctl == REPLAY ? g.u[c] : uOf(w);
            double tgt[2] = { -1, -1 };
            if (ctl == A108) {
                if (set != regSet) { regSet = set; reg.setSetpoint((int16_t)lround(set * 10)); }
                v108::TempRegulator::WinView v[2];
                for (int i = 0; i < 2; i++) v[i] = { true, w[i].closed ? PosState::CLOSED : PosState::VALID, (cs_t)lround(w[i].pos), (cs_t)w[i].home, (cs_t)w[i].limit };
                Job jobs[2];
                uint8_t nj = reg.step10(1000000u + (uint32_t)c * 10000u, 10000, t, (float)T, (float)uS[c], false, v, jobs);
                for (uint8_t j = 0; j < nj; j++) {
                    int i = jobs[j].window; if (i > 1) continue;
                    tgt[i] = jobs[j].type == JobType::CLOSE ? -2 : jobs[j].target;
                }
            } else if (ctl == BMPC) {
                if (set != mpcSet) { mpcSet = set; mpc.setSetpoint((int16_t)lround(set * 10)); }
                TempRegulator::WinView v[2];
                for (int i = 0; i < 2; i++) {
                    v[i].eligible = true; v[i].posState = w[i].closed ? PosState::CLOSED : PosState::VALID;
                    v[i].pos = (cs_t)lround(w[i].pos); v[i].home = w[i].home; v[i].limit = w[i].limit;
                    v[i].moving = fabs(w[i].target - w[i].pos) > 1;
                }
                Job jobs[2];
                uint8_t nj = mpc.step10(1000000u + (uint32_t)c * 10000u, 10000, t, (float)T, (float)uS[c], false, v, jobs);
                for (uint8_t j = 0; j < nj; j++) {
                    int i = jobs[j].window; if (i > 1) continue;
                    tgt[i] = jobs[j].type == JobType::CLOSE ? -2 : jobs[j].target;
                }
            }
            for (int i = 0; i < 2; i++) {
                if (tgt[i] == -2) w[i].target = 0;
                else if (tgt[i] >= 0) w[i].target = tgt[i];
                double d = w[i].target - w[i].pos, st = 1000;     // 10초에 10초
                w[i].pos += d > st ? st : d < -st ? -st : d;
                w[i].closed = w[i].pos <= 0.5;
            }
            if (ctl == REPLAY) for (int i = 0; i < 2; i++) w[i].pos = w[i].target = r[k].pos[i];
            // 하우스 한 칸
            double To = toutAt(t);
            double dT = q[c] - (UA + pl.b * ue) * (T - To) - pl.k * (T - Tm);
            Tm += km * (T - Tm);
            double Tnext = T + dT * DT / 60.0;
            ue += (uS[std::max(0, c - dC)] - ue) * fa;
            if (c + 1 < n) T = Tnext;
        }
        Day& d = out[r[k].day];
        if (TRACE_DAY == r[k].day && c % 6 == 0 && ctl < NCTL) {
            int hm = (int)((t % 86400) / 3600) * 100 + (int)((t % 3600) / 60);
            if (hm >= TRACE_FROM && hm <= TRACE_TO) { char b[64]; snprintf(b, sizeof b, " %5.1f %3.0f%%", Tc, uS[c] * 100); TRACE[ctl][hm] = b; }
        }
        if (ctl == REPLAY) d.repErr = std::max(d.repErr, fabs(Tc - Tg[c]));
        for (int i = 0; i < 2; i++) {
            double mv = fabs(w[i].pos - prevPos[i]);
            d.motorS += mv / 100;
            bool m = mv > 1;
            if (m && !prevMv[i]) d.moves++;
            prevMv[i] = m; prevPos[i] = w[i].pos;
        }
        double S = g.S[c];
        if (S < 0.05 || c < 36) continue;
        double L = set - BAND, H = set + BAND;
        d.n++;
        if (Tc < L && uS[c] > 0.005) { d.coldOpen++; d.coldOpenDm += (L - Tc) / 6.0; }
        if (Tc > H) { d.hot++; d.maxHot = std::max(d.maxHot, Tc - H); d.seHot += (Tc - H) * (Tc - H); }
    }
}

int main(int argc, char** argv) {
    std::vector<Rec> all;
    bool plantFixed = false;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i]; const char* eq = strchr(a, '=');
        if (eq) {
            std::string k(a, eq - a); double v = atof(eq + 1);
            if (k == "tout") {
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
            }
            else if (k == "plant") plantFixed = strcmp(eq + 1, "fixed") == 0;
            else if (k == "H") RP.horizonMin = (float)v;
            else if (k == "cold") RP.coldW = (float)v;
            else if (k == "gain") RP.minGain = (float)v;
            else if (k == "gap") RP.gapMs = (uint32_t)(v * 1000);
            else if (k == "trace") sscanf(eq + 1, "%d,%d,%d", &TRACE_DAY, &TRACE_FROM, &TRACE_TO);
            else if (k == "cb") RP.mB = (float)v;
            else if (k == "cD") RP.mDelayS = (float)v;
            else if (k == "ctau") RP.mTauS = (float)v;
            else if (k == "cto") RP.tout = (float)v;
            else if (k == "vent") { VENT_EXP = (int)lround(v); RP.ventExp = (int16_t)VENT_EXP; }   // 하우스와 제어기 모두
            else if (k == "cvent") RP.ventExp = (int16_t)lround(v);                               // 제어기만 (틀리게 알 때)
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

    std::map<int, Params> bestDay;
    if (!plantFixed) searchBest(bestDay);
    const Params CTRL_P = ctrlP();
    printf("기록 %zu건, 구간 %zu개. 하우스: %s, 환기량 모양 %d. 01.09 값 b %.2f D %.0f tau %.0f k %.1f g %.1f 바깥 %.0f도, 예측 %.0f분, 추운 쪽 ×%.0f, 문턱 %.3f, 선 뒤 %.0f초, VENT EXP %d\n\n",
           u.size(), segs.size(), plantFixed ? "모든 날 01.09와 같은 값" : "그날에 맞춘 값", VENT_EXP,
           CTRL_P.b, CTRL_P.D, CTRL_P.tau, CTRL_P.k, CTRL_P.g, RP.tout, RP.horizonMin, RP.coldW, RP.minGain, RP.gapMs / 1000.0, RP.ventExp);
    std::map<int, Day> res[NCTL];
    for (int ci = 0; ci < NCTL; ci++)
        for (const Seg& s : segs) {
            Params pl = plantFixed || !bestDay.count(s.r[0].day) ? CTRL_P : bestDay[s.r[0].day];
            runSeg(s, pl, (Ctl)ci, res[ci]);
        }
    std::map<int, Day> rep;
    for (const Seg& sg : segs) {
        Params pl = plantFixed || !bestDay.count(sg.r[0].day) ? CTRL_P : bestDay[sg.r[0].day];
        runSeg(sg, pl, REPLAY, rep);
    }
    double re = 0; for (auto& kv : rep) re = std::max(re, kv.second.repErr);
    printf("확인: 기록된 창 그대로 하우스를 돌리면 기록 온도와 최대 %.4f도 차이\n\n", re);
    printf("낮(해 있을 때)만. 열린채추움 = 설정-%.1f 아래인데 창 열림(분, 도·분), 더움 = 설정+%.1f 위(분, RMS는 낮 전체에 대한 넘친 거리), 모터(초), 동작(창마다 출발 수)\n", BAND, BAND);
    printf("%-6s %-14s %6s %7s %6s %7s %6s %6s %5s\n", "날", "제어", "열린채", "도·분", "더움", "RMS", "최고+", "모터", "동작");
    Day tot[NCTL];
    for (auto& kv : res[0]) {
        int day = kv.first;
        if (kv.second.n < 60) continue;
        for (int ci = 0; ci < NCTL; ci++) {
            const Day& d = res[ci][day];
            tot[ci].add(d);
            printf("%2d/%02d  %-14s %6.0f %7.1f %6.0f %7.2f %6.1f %6.0f %5ld\n", day / 100, day % 100, CTLNAME[ci],
                   d.coldOpen / 6.0, d.coldOpenDm, d.hot / 6.0, sqrt(d.seHot / d.n), d.maxHot, d.motorS, d.moves);
        }
    }
    if (TRACE_DAY) {
        printf("\n%d/%02d 1분마다: 시각, 설정, 온도와 환기량 (기록 / 01.08 / 모형 예측)\n", TRACE_DAY / 100, TRACE_DAY % 100);
        for (auto& kv : TRACE[0]) printf("  %02d:%02d %s |%s |%s\n", kv.first / 100, kv.first % 100, kv.second.c_str(), TRACE[1][kv.first].c_str(), TRACE[2][kv.first].c_str());
    }
    printf("\n모두\n");
    for (int ci = 0; ci < NCTL; ci++) {
        const Day& d = tot[ci];
        printf("       %-14s %6.0f %7.1f %6.0f %7.2f %6.1f %6.0f %5ld\n", CTLNAME[ci],
               d.coldOpen / 6.0, d.coldOpenDm, d.hot / 6.0, sqrt(d.seHot / d.n), d.maxHot, d.motorS, d.moves);
    }
    return 0;
}
