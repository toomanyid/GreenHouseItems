// 하우스 모형 온도제어 시뮬레이터 (새 온도제어 사양 6절, 2026-12-03). 펌웨어에 들어가지 않는다.
// 2026-12-20부터 펌웨어 제어기는 "반응 보고 다시", 2026-12-22(01.09)부터 "모형 예측". 아래 수치는 그 전 제어기의 기록이다.
// 01.09를 정한 비교는 test/sim/gh_compare.cpp (기록에서 구한 하우스, 9일)
// 새 규칙을 정한 시뮬은 12/19, 12/20 기록 다시 돌리기(지연 무작위)였고, 이 파일은 그 규칙을 시나리오로 돌려 보는 데 쓴다.
//   g++ -std=c++11 -O2 -I. test/sim/house_model.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp -o /tmp/hm && /tmp/hm
//   /tmp/hm csv 4 1 > out.csv   : 시나리오 4, 씨앗 1의 30초 기록 (그래프용)
// "실제 하우스"는 사양 2장 모형에 섞임 지연(창 → 효과)과 센서 지연을 더했다. 참값은 제어기에 숨긴다.
// 그래프: test/sim/plot_model.py
// 2026-12-03 결과 (시나리오 1~5, 씨앗 5개, 지연 20초/20초, 날마다):
//   새 제어: 밴드 안 79%, 저온 39분(창이 열린 채 0분), 동작 57번, 모터 498초
//   dev(fb423d4): 밴드 안 65%, 저온 81분(창이 열린 채 24분), 동작 67번, 모터 674초
//   남은 저온은 거의 구름 때 창을 다 닫은 채 생긴 것 (창으로 막을 수 없음)
//   값 고르기: 여유 0.5→1.0, Kp 0.3→0.2, 불감대 0.01→0.015, 적분 한계 0.3→1.0, qBeta 0.01→0.001, qB 0.01→0.03
//   이 모형에서는 두 창 효과가 평균 개도로만 정해져서 한 창 기능의 이득이 보이지 않는다.
// 2026-12-04: 하우스 크기를 시험 하우스 기록에 맞춤 (BK, UA 0.02), 12월 시나리오 7, 8 추가.
//   이 크기에서는 4월(1~6) 낮에 창을 다 열어도 설정을 넘는다 (그 하우스가 측창만으로 식힐 수 있는 한계).
//   7 (12/04 같은 날): 새 밴드 안 82%, 저온 48분(열린 채 0), 동작 67, 모터 498초 / dev 78%, 60분(12), 17, 313초
//   8 (구름 + 바람): 설정까지 오르지 않아 둘 다 창을 열지 않음
//   목표 여유 0 (2026-12-04 사용자 결정, 펌웨어 기본): 7번 밴드 안 82%, 저온 48분, 동작 76, 모터 591초.
//   옛 제어(dev)는 같은 날 펌웨어에서 지웠다 (위 dev 수치는 그 전 비교)
//   C, UA 하루 보정은 이 모형에서 동작하지 않았고, 틀린 값이 들어가면 나빠져서 고정했다 (2026-12-03).
//   제어기의 C, UA를 틀리게 넣은 결과: C 2.5 → 밴드 안 70%, C 0.4 → 모터 1101초, UA 0.02 → 72%
// 2026-12-15: 크게 여는 문제. 12/13~12/15 raw로 재 보니 창 효과가 1~2.5분 늦게 나타나고(운반 지연),
//   창의 실제 b는 0.05~0.15인데 추정기 b̂는 0.02~0.05였다. 시나리오 9~11(그 날들)과 지연·끊김을 더했다:
//   DEAD=90 NOISE=0.005 QT=1 ./hm 10 8  (DEAD: 창 → 효과 운반 지연 초, NOISE: 측정 잡음 ℃, QT: 0.1도 버림)
//   큰출렁 = 30% 넘게 열었다가 2% 아래로 닫은 횟수. 구간은 그날 설정에 처음 닿은 뒤만 센다.
//   결과 (씨앗 8, RMS/저온분/열린저온/동작/모터초/큰출렁):
//     옛 제어   9: 0.83/55.5/1.7/146/6063/11.9  10: 0.57/79.8/23.5/178/7824/16.8  11: 1.03/73.4/0.9/80/3199/7.0
//     지금      9: 0.86/37.7/5.7/109/4073/8.6   10: 0.41/1.1/0.6/104/3155/4.5    11: 0.91/60.7/13.0/67/2663/5.4
//   지금 = qB 10배 + 더 연 뒤 3분 안 열기 + 2분 기울기로 앞당긴 온도로 판단 (사용자 결정). 시나리오 1~8은 거의 같음
#include <cstdio>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include "app_TempRegulator.h"
#include "Clock.h"
#include "Sun.h"

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 2654435761u + 1) {}
    double uni() { s = s * 6364136223846793005ULL + 1442695040888963407ULL; return ((s >> 11) & ((1ULL << 53) - 1)) / 9007199254740992.0; }
    double gauss() { double a = uni() + 1e-12, b = uni(); return sqrt(-2 * log(a)) * cos(6.283185307 * b); }
};

struct Scenario {
    const char* name;
    DateTime start;
    int days;
    double beta, gamma, Tset;
    bool clouds, windy;
    double bCalm;
    double betaGuess;        // 추정기 처음 값 (월별 평년값)
    int cChangeDay;          // 이날부터 참 C = 1.5 (-1 = 안 바꿈)
};

static const Scenario SC[] = {
    { "1 맑고 바람 약함",   { 2026, 4, 20, 0, 0, 0 }, 1, 14, 6, 25, false, false, 0.6, 12, -1 },
    { "2 구름 자주",        { 2026, 4, 20, 0, 0, 0 }, 1, 14, 6, 25, true,  false, 0.9, 12, -1 },
    { "3 바람 셈",          { 2026, 4, 20, 0, 0, 0 }, 1, 14, 6, 25, false, true,  0.9, 12, -1 },
    { "4 바람 + 구름",      { 2026, 4, 20, 0, 0, 0 }, 1, 14, 6, 25, true,  true,  0.9, 12, -1 },
    { "5 겨울",             { 2026, 1, 15, 0, 0, 0 }, 1,  1, 5, 10, true,  false, 0.9, -2, -1 },
    { "6 5일 (3일째 C×1.5)",{ 2026, 4, 20, 0, 0, 0 }, 5, 14, 6, 25, true,  true,  0.9, 12,  2 },
    { "7 12월 맑음 바람 없음",{ 2026, 12, 4, 0, 0, 0 }, 1,  4, 4, 25, false, false, 0.9, 0.2, -1 },
    { "8 12월 구름 + 바람",  { 2026, 12, 4, 0, 0, 0 }, 1,  4, 4, 25, true,  true,  0.9, 0.2, -1 },
    { "9 12/13 15도 구름",   { 2026, 12, 13, 0, 0, 0 }, 1, 5.5, 4, 15, true,  false, 3.6, 0.2, -1 },
    { "10 12/15 18.5 맑음",  { 2026, 12, 15, 0, 0, 0 }, 1, 6.5, 4, 18.5, false, false, 5.4, 0.2, -1 },
    { "11 12/15 18.5 구름",  { 2026, 12, 15, 0, 0, 0 }, 1, 6.5, 4, 18.5, true, false, 5.4, 0.2, -1 },
};
static const int NSC = sizeof(SC) / sizeof(SC[0]);

struct Res {
    double segMin = 0, inBand = 0, lowMin = 0, lowOpenMin = 0, highMin = 0, worst = 0;
    unsigned moves = 0; double motorS = 0; double sq = 0; unsigned swings = 0;
};

struct NewCtl {
    TempRegulator r;
    void begin(const Scenario& s, double gamma) {
        TmParams ep; TrParams rp;
        (void)gamma;
        // 시험용: 환경 변수로 값 바꾸기 (예: P_mB=0.3). 2026-12-22부터 "모형 예측"
#define ENVF(st, f) if (getenv("P_" #f)) st.f = (float)atof(getenv("P_" #f));
        ENVF(rp, band) ENVF(rp, mB) ENVF(rp, mDelayS) ENVF(rp, mTauS) ENVF(rp, mK) ENVF(rp, mG) ENVF(rp, tout)
        ENVF(rp, horizonMin) ENVF(rp, coldW) ENVF(rp, minGain) ENVF(rp, emgDrop)
        if (getenv("P_gapS")) rp.gapMs = (uint32_t)(atof(getenv("P_gapS")) * 1000);
        r.setSetpoint((int16_t)lround(s.Tset * 10));
        r.begin(ep, rp);
    }
    uint8_t tick(uint32_t now, uint32_t clk, int16_t t, const TempRegulator::WinView v[2], Job j[2]) {
        return r.tick(now, clk, true, t, false, v, j);
    }
    const TempRegulator* reg() const { return &r; }
};
static double mixLagS = 20, sensLagS = 20;   // 섞임 지연(창 → 효과), 센서 지연 (1차, 초)
static double deadS = 0, noiseC = 0.05;      // 창 → 효과 운반 지연(초), 측정 잡음(℃)
static bool quantTrunc = false;               // 측정을 0.1도로 버림 (펌웨어 TempConv처럼)
// 하우스 크기: 2026-12-04 시험 하우스 기록에 맞춤 (UA 0.018, 바람 없는 b 0.02). 사양 크기의 b 값에 BK를 곱한다.
// 참 UA는 제어기 값(0.018)보다 10% 크게 둔다 (전에 0.06 대 0.05)
static const double BK = 0.02 / 0.9;

template <class Ctl>
Res run(const Scenario& sc, unsigned seed, FILE* csv) {
    Rng rng(seed * 7919 + (unsigned)(&sc - SC));
    Ctl ctl; ctl.begin(sc, sc.gamma);
    TempRegulator::WinView v[2];
    cs_t tgt[2];
    for (int i = 0; i < 2; i++) { v[i].eligible = true; v[i].posState = PosState::CLOSED; v[i].pos = 0; v[i].home = 1000; v[i].limit = 15000; v[i].moving = false; tgt[i] = 0; }
    const uint32_t t0 = Clock::toSeconds(sc.start);
    const uint32_t total = sc.days * 86400u;
    double C = 1.0, UA = 0.02;
    double beta = sc.beta, toutN = 0;
    double alpha = sc.clouds ? 1.0 : 1.0, alphaTgt = 1.0; double dwell = 0;
    double bN = 0, uMix = 0;
    double T = sc.beta + 3, Ts = T;
    Res res;
    bool segOn = false; uint32_t segDay = 0xFFFFFFFF;
    bool reached = false, swingUp = false;
    static const unsigned DL = 1200;              // 운반 지연 고리 (초)
    static double dl[DL];
    for (unsigned q = 0; q < DL; q++) dl[q] = 0;
    unsigned dk = 0;
    // 날마다 날씨를 조금 바꾼다 (5일 시나리오)
    bool clouds = sc.clouds, windy = sc.windy; double bCalm = sc.bCalm * BK;
    for (uint32_t e = 0; e < total; e++) {
        uint32_t clk = t0 + e;
        double h = (clk % 86400) / 3600.0;
        uint32_t day = e / 86400;
        if (sc.days > 1 && e % 86400 == 0) {
            clouds = rng.uni() < 0.6; windy = rng.uni() < 0.5; bCalm = (0.5 + 0.6 * rng.uni()) * BK;
            beta = sc.beta + 4 * (rng.uni() - 0.5);
        }
        if (sc.cChangeDay >= 0 && (int)day >= sc.cChangeDay) C = 1.5;
        double S = Sun::pattern(clk, 36.5f, 127.5f, 9.0f);
        // 구름: 0.2 ↔ 1.0, 3~15분마다 바뀌고 1분 동안 옮겨 간다
        if (clouds) {
            if ((dwell -= 1) <= 0) { alphaTgt = alphaTgt > 0.6 ? 0.2 : 1.0; dwell = 180 + 720 * rng.uni(); }
            alpha += (alphaTgt - alpha) / 60.0;
        } else alpha = 1.0;
        // 바람: 평상시 bCalm, 센 날은 1.5 → 3.0 으로 오르고 2분 출렁임(±30%)
        double bMean = windy ? (1.5 + 1.5 * fmin(1.0, fmax(0.0, (h - 8) / 8))) * BK : bCalm;
        bN += -bN / 120.0 + (windy ? 0.3 : 0.08) * sqrt(2 / 120.0) * rng.gauss();
        double b = fmin(4.0 * BK, fmax(0.2 * BK, bMean * (1 + bN)));
        // 외기
        beta += 0.3 / sqrt(3600.0) * rng.gauss() / 60;   // 아주 느린 흐름
        toutN += -toutN / 600.0 + 0.5 * sqrt(2 / 600.0) * rng.gauss();
        double tout = beta + sc.gamma * cos(6.283185307 * (h - 15) / 24) + toutN;
        double d = 0.03 * sin(6.283185307 * (h - 20) / 24);
        // 창 (100cs/초로 움직임)
        double uPhys = 0;
        for (int i = 0; i < 2; i++) {
            cs_t& p = v[i].pos;
            if (p < tgt[i]) p = p + 100 > tgt[i] ? tgt[i] : p + 100;
            else if (p > tgt[i]) p = p - 100 < tgt[i] ? tgt[i] : p - 100;
            if (p == 0 && tgt[i] == 0) v[i].posState = PosState::CLOSED;
            else v[i].posState = PosState::VALID;
            v[i].moving = p != tgt[i];
            uPhys += p <= v[i].home ? 0 : (double)(p - v[i].home) / (v[i].limit - v[i].home);
        }
        uPhys /= 2;
        // 큰 출렁임: 30% 넘게 열었다가 2% 아래로 닫음
        if (uPhys > 0.3) swingUp = true;
        if (swingUp && uPhys < 0.02) { res.swings++; swingUp = false; }
        dl[dk % DL] = uPhys;
        double uDel = deadS > 0 ? dl[(dk + DL - (unsigned)deadS) % DL] : uPhys;
        dk++;
        uMix += (uDel - uMix) / mixLagS;
        T += (alpha * S - (UA + b * uMix) * (T - tout) + d) / C / 60.0;
        Ts += (T - Ts) / sensLagS;
        double mv = (Ts + noiseC * rng.gauss()) * 10;
        int16_t meas = quantTrunc ? (int16_t)floor(mv) : (int16_t)lround(mv);

        Job jobs[2] = {};
        uint8_t k = ctl.tick(e * 1000u, clk, meas, v, jobs);
        for (uint8_t q = 0; q < k; q++) {
            int i = jobs[q].window;
            cs_t to = jobs[q].type == JobType::CLOSE ? 0 : jobs[q].target;
            res.motorS += fabs((double)to - v[i].pos) / 100.0;
            tgt[i] = to;
            if (to > 0) v[i].posState = PosState::VALID;
        }
        if (k) res.moves++;

        // 지표: 환기 제어 구간 = 창을 다 닫았을 때의 평형 온도(참값)가 설정 + 0.5보다 높은 때 (환기가 필요한 때)
        (void)segDay;
        // 아침에 데우는 동안은 빼고, 그날 설정에 처음 닿은 뒤부터 센다 (2026-12-15)
        if (e % 86400 == 0) reached = false;
        if (T >= sc.Tset) reached = true;
        segOn = reached && S > 0.05 && tout + (alpha * S + d) / UA >= sc.Tset + 0.5;
        if (segOn) {
            double dv = T - sc.Tset;
            res.segMin += 1 / 60.0;
            res.sq += dv * dv / 60.0;
            if (dv >= -0.5 && dv <= 2.0) res.inBand += 1 / 60.0;
            if (dv < -0.5) { res.lowMin += 1 / 60.0; if (uPhys > 0) res.lowOpenMin += 1 / 60.0; }
            if (dv > 2.0) res.highMin += 1 / 60.0;
            if (dv + 0.5 < res.worst) res.worst = dv + 0.5;
        }
        const TempRegulator* r = ctl.reg();
        if (csv && e % 30 == 0) {
            fprintf(csv, "%.4f,%.2f,%.1f,%.3f,%.3f,%.3f,%.3f", e / 3600.0, T, sc.Tset, uPhys, alpha * S, b, tout);
            if (r) fprintf(csv, ",%.3f,%.3f,%u", r->v(), r->P(), (unsigned)(r->lastRec().b & 0xFF));
            fprintf(csv, "\n");
        }
    }
    return res;
}

template <class Ctl>
void sweep(const char* who, int only, unsigned seeds) {
    bool quiet = getenv("Q") != nullptr;
    double tb = 0, tl = 0, tlo = 0, th = 0, tm = 0, tmv = 0; int ns = 0;
    if (!quiet) printf("== %s (씨앗 %u개 평균) ==\n", who, seeds);
    if (!quiet)
    printf("%-22s %7s %8s %6s %7s %8s %7s %7s %6s %7s %5s\n", "시나리오", "구간(분)", "밴드안%", "RMS", "저온분", "열린저온", "고온분", "최저", "동작", "모터초", "큰출렁");
    for (int i = 0; i < NSC; i++) {
        if (only >= 0 && i != only) continue;
        Res a; double worst = 0;
        for (unsigned sd = 1; sd <= seeds; sd++) {
            Res r = run<Ctl>(SC[i], sd, nullptr);
            a.segMin += r.segMin; a.inBand += r.inBand; a.lowMin += r.lowMin; a.lowOpenMin += r.lowOpenMin;
            a.highMin += r.highMin; a.moves += r.moves; a.motorS += r.motorS; a.sq += r.sq; a.swings += r.swings;
            if (r.worst < worst) worst = r.worst;
        }
        double n = seeds, days = SC[i].days;
        if (i < 5) { tb += a.segMin > 0 ? 100 * a.inBand / a.segMin : 0; tl += a.lowMin / n; tlo += a.lowOpenMin / n; th += a.highMin / n; tm += a.motorS / n; tmv += a.moves / n; ns++; }
        if (!quiet) printf("%-22s %7.0f %7.1f%% %6.2f %7.1f %8.1f %7.1f %+7.2f %6.0f %7.0f %5.1f\n", SC[i].name, a.segMin / n / days,
               a.segMin > 0 ? 100 * a.inBand / a.segMin : 0, a.segMin > 0 ? sqrt(a.sq / a.segMin) : 0,
               a.lowMin / n / days, a.lowOpenMin / n / days,
               a.highMin / n / days, worst, a.moves / n / days, a.motorS / n / days, a.swings / n / days);
    }
    if (ns) printf("[%s] 1~5 평균: 밴드안 %.1f%% | 저온 %.0f분 (열린 채 %.1f분) | 고온 %.0f분 | 동작 %.0f번 | 모터 %.0f초\n",
                   who, tb / ns, tl / ns, tlo / ns, th / ns, tmv / ns, tm / ns);
}

int main(int argc, char** argv) {
    if (getenv("MIX")) mixLagS = atof(getenv("MIX"));
    if (getenv("SENS")) sensLagS = atof(getenv("SENS"));
    if (getenv("DEAD")) deadS = atof(getenv("DEAD"));
    if (getenv("NOISE")) noiseC = atof(getenv("NOISE"));
    if (getenv("QT")) quantTrunc = true;
    if (argc > 1 && !strcmp(argv[1], "csv")) {
        int i = argc > 2 ? atoi(argv[2]) - 1 : 3; unsigned sd = argc > 3 ? (unsigned)atoi(argv[3]) : 1;
        printf("h,T,Tset,u,aS,b,tout,aS_est,b_est,tout_est,Q,fallback\n");
        run<NewCtl>(SC[i], sd, stdout);
        return 0;
    }
    int only = argc > 1 ? atoi(argv[1]) - 1 : -1;
    unsigned seeds = argc > 2 ? (unsigned)atoi(argv[2]) : 5;
    printf("밴드 = 설정 -0.5 ~ +2도. 구간 = 창을 닫았을 때 평형 온도가 설정+0.5 넘는 때(참값). 날마다 값 (섞임 지연 %.0f초, 센서 지연 %.0f초)\n", mixLagS, sensLagS);
    sweep<NewCtl>("새", only, seeds);
}
