// 하우스 모형 온도제어 시뮬레이터 (새 온도제어 사양 6절, 2026-12-03). 펌웨어에 들어가지 않는다.
//   g++ -std=c++11 -O2 -I. test/sim/house_model.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp \
//       app_TempControl.cpp Settings.cpp -o /tmp/hm && /tmp/hm
//   /tmp/hm csv 4 1 > out.csv   : 시나리오 4, 씨앗 1의 30초 기록 (그래프용)
// "실제 하우스"는 사양 2장 모형에 섞임 지연(창 → 효과)과 센서 지연을 더했다. 참값은 제어기에 숨긴다.
// 그래프: test/sim/plot_model.py
// 2026-12-03 결과 (시나리오 1~5, 씨앗 5개, 지연 20초/20초, 날마다):
//   새 제어: 밴드 안 79%, 저온 39분(창이 열린 채 0분), 동작 57번, 모터 498초
//   dev(fb423d4): 밴드 안 65%, 저온 81분(창이 열린 채 24분), 동작 67번, 모터 674초
//   남은 저온은 거의 구름 때 창을 다 닫은 채 생긴 것 (창으로 막을 수 없음)
//   값 고르기: 여유 0.5→1.0, Kp 0.3→0.2, 불감대 0.01→0.015, 적분 한계 0.3→1.0, qBeta 0.01→0.001, qB 0.01→0.03
//   이 모형에서는 두 창 효과가 평균 개도로만 정해져서 한 창 기능의 이득이 보이지 않는다.
//   C, UA 하루 보정은 이 모형에서 동작하지 않았다 (보고 참고).
#include <cstdio>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include "app_TempRegulator.h"
#include "app_TempControl.h"
#include "Settings.h"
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
};
static const int NSC = sizeof(SC) / sizeof(SC[0]);

struct Res {
    double segMin = 0, inBand = 0, lowMin = 0, lowOpenMin = 0, highMin = 0, worst = 0;
    unsigned moves = 0; double motorS = 0;
    double cEst[8] = {}; double uaEst[8] = {}; int nDays = 0;
};

// 두 제어기를 같은 모양으로 부르기
struct NewCtl {
    TempRegulator r;
    void begin(const Scenario& s, double gamma) {
        TmParams ep; TrParams rp;
        // 시험용: 환경 변수로 값 바꾸기 (예: P_Kp=0.2)
#define ENVF(st, f) if (getenv("P_" #f)) st.f = (float)atof(getenv("P_" #f));
        ENVF(rp, setMargin) ENVF(rp, Kp) ENVF(rp, Ki) ENVF(rp, asym) ENVF(rp, kSigma) ENVF(rp, openRate) ENVF(rp, closeRate)
        ENVF(rp, duMin) ENVF(rp, bOneOn) ENVF(rp, bOneOff) ENVF(rp, emgDrop) ENVF(rp, iMax)
        ENVF(ep, qT) ENVF(ep, qAlpha) ENVF(ep, qB) ENVF(ep, qBeta) ENVF(ep, qD) ENVF(ep, rMeas) ENVF(ep, uMinB) ENVF(ep, betaVar0) ENVF(ep, C) ENVF(ep, UA) ENVF(ep, CMin) ENVF(ep, CMax) ENVF(ep, UAMin) ENVF(ep, UAMax)
        if (getenv("P_ctlS")) rp.ctlMs = (uint32_t)(atof(getenv("P_ctlS")) * 1000);
        r.setSetpoint((int16_t)lround(s.Tset * 10));
        r.begin(ep, rp, (float)s.betaGuess, (float)gamma);
    }
    uint8_t tick(uint32_t now, uint32_t clk, int16_t t, const TempRegulator::WinView v[2], Job j[2]) {
        return r.tick(now, clk, true, t, false, v, j);
    }
    const TempRegulator* reg() const { return &r; }
};
struct OldCtl {
    TempControl tc;
    void begin(const Scenario& s, double) {
        TempSettings t; SettingsRules::defaultsTemp(t); t.sensorAuto = true; t.setT = (int16_t)lround(s.Tset * 10);
        tc.setSettings(t); tc.begin(0);
    }
    uint8_t tick(uint32_t now, uint32_t, int16_t t, const TempRegulator::WinView v[2], Job j[2]) {
        TempControl::WinView w[2];
        for (int i = 0; i < 2; i++) { w[i].eligible = v[i].eligible; w[i].posState = v[i].posState; w[i].pos = v[i].pos; w[i].home = v[i].home; w[i].limit = v[i].limit; }
        return tc.tick(now, true, t, false, w, j);
    }
    const TempRegulator* reg() const { return nullptr; }
};

static double mixLagS = 20, sensLagS = 20;   // 섞임 지연(창 → 효과), 센서 지연 (1차, 초)

template <class Ctl>
Res run(const Scenario& sc, unsigned seed, FILE* csv) {
    Rng rng(seed * 7919 + (unsigned)(&sc - SC));
    Ctl ctl; ctl.begin(sc, sc.gamma);
    TempRegulator::WinView v[2];
    cs_t tgt[2];
    for (int i = 0; i < 2; i++) { v[i].eligible = true; v[i].posState = PosState::CLOSED; v[i].pos = 0; v[i].home = 1000; v[i].limit = 15000; tgt[i] = 0; }
    const uint32_t t0 = Clock::toSeconds(sc.start);
    const uint32_t total = sc.days * 86400u;
    double C = 1.0, UA = 0.06;
    double beta = sc.beta, toutN = 0;
    double alpha = sc.clouds ? 1.0 : 1.0, alphaTgt = 1.0; double dwell = 0;
    double bN = 0, uMix = 0;
    double T = sc.beta + 3, Ts = T;
    Res res;
    bool segOn = false; uint32_t segDay = 0xFFFFFFFF;
    // 날마다 날씨를 조금 바꾼다 (5일 시나리오)
    bool clouds = sc.clouds, windy = sc.windy; double bCalm = sc.bCalm;
    for (uint32_t e = 0; e < total; e++) {
        uint32_t clk = t0 + e;
        double h = (clk % 86400) / 3600.0;
        uint32_t day = e / 86400;
        if (sc.days > 1 && e % 86400 == 0) {
            clouds = rng.uni() < 0.6; windy = rng.uni() < 0.5; bCalm = 0.5 + 0.6 * rng.uni();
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
        double bMean = windy ? 1.5 + 1.5 * fmin(1.0, fmax(0.0, (h - 8) / 8)) : bCalm;
        bN += -bN / 120.0 + (windy ? 0.3 : 0.08) * sqrt(2 / 120.0) * rng.gauss();
        double b = fmin(4.0, fmax(0.2, bMean * (1 + bN)));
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
            uPhys += p <= v[i].home ? 0 : (double)(p - v[i].home) / (v[i].limit - v[i].home);
        }
        uPhys /= 2;
        uMix += (uPhys - uMix) / mixLagS;
        T += (alpha * S - (UA + b * uMix) * (T - tout) + d) / C / 60.0;
        Ts += (T - Ts) / sensLagS;
        int16_t meas = (int16_t)lround((Ts + 0.05 * rng.gauss()) * 10);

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
        segOn = tout + (alpha * S + d) / UA >= sc.Tset + 0.5;
        if (segOn) {
            double dv = T - sc.Tset;
            res.segMin += 1 / 60.0;
            if (dv >= -0.5 && dv <= 2.0) res.inBand += 1 / 60.0;
            if (dv < -0.5) { res.lowMin += 1 / 60.0; if (uPhys > 0) res.lowOpenMin += 1 / 60.0; }
            if (dv > 2.0) res.highMin += 1 / 60.0;
            if (dv + 0.5 < res.worst) res.worst = dv + 0.5;
        }
        const TempRegulator* r = ctl.reg();
        if (csv && e % 30 == 0) {
            fprintf(csv, "%.4f,%.2f,%.1f,%.3f,%.3f,%.3f,%.3f", e / 3600.0, T, sc.Tset, uPhys, alpha * S, b, tout);
            if (r) fprintf(csv, ",%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d", r->est().alpha() * S, r->est().b(), r->est().tout((float)h),
                           r->Q(), r->est().C(), r->est().UA(), r->last().fallback ? 1 : 0);
            fprintf(csv, "\n");
        }
        // 하루 보정은 날이 바뀐 뒤 첫 추정에서 한다. 0시 20분에 그 전날 결과를 본다
        if (r && day > 0 && e % 86400 == 1200 && res.nDays < 8) {
            res.cEst[res.nDays] = r->est().C(); res.uaEst[res.nDays] = r->est().UA(); res.nDays++;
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
    printf("%-22s %7s %8s %7s %8s %7s %7s %6s %7s\n", "시나리오", "구간(분)", "밴드안%", "저온분", "열린저온", "고온분", "최저", "동작", "모터초");
    for (int i = 0; i < NSC; i++) {
        if (only >= 0 && i != only) continue;
        Res a; double worst = 0;
        for (unsigned sd = 1; sd <= seeds; sd++) {
            Res r = run<Ctl>(SC[i], sd, nullptr);
            a.segMin += r.segMin; a.inBand += r.inBand; a.lowMin += r.lowMin; a.lowOpenMin += r.lowOpenMin;
            a.highMin += r.highMin; a.moves += r.moves; a.motorS += r.motorS;
            if (r.worst < worst) worst = r.worst;
            if (sd == 1) { a.nDays = r.nDays; for (int k = 0; k < 8; k++) { a.cEst[k] = r.cEst[k]; a.uaEst[k] = r.uaEst[k]; } }
        }
        double n = seeds, days = SC[i].days;
        if (i < 5) { tb += a.segMin > 0 ? 100 * a.inBand / a.segMin : 0; tl += a.lowMin / n; tlo += a.lowOpenMin / n; th += a.highMin / n; tm += a.motorS / n; tmv += a.moves / n; ns++; }
        if (!quiet) printf("%-22s %7.0f %7.1f%% %7.1f %8.1f %7.1f %+7.2f %6.0f %7.0f\n", SC[i].name, a.segMin / n / days,
               a.segMin > 0 ? 100 * a.inBand / a.segMin : 0, a.lowMin / n / days, a.lowOpenMin / n / days,
               a.highMin / n / days, worst, a.moves / n / days, a.motorS / n / days);
        if (!quiet && SC[i].days > 1 && a.nDays) {
            printf("    날마다 C 추정:"); for (int k = 0; k < a.nDays; k++) printf(" %.2f", a.cEst[k]);
            printf("   UA 추정:"); for (int k = 0; k < a.nDays; k++) printf(" %.3f", a.uaEst[k]); printf("\n");
        }
    }
    if (ns) printf("[%s] 1~5 평균: 밴드안 %.1f%% | 저온 %.0f분 (열린 채 %.1f분) | 고온 %.0f분 | 동작 %.0f번 | 모터 %.0f초\n",
                   who, tb / ns, tl / ns, tlo / ns, th / ns, tmv / ns, tm / ns);
}

int main(int argc, char** argv) {
    if (getenv("MIX")) mixLagS = atof(getenv("MIX"));
    if (getenv("SENS")) sensLagS = atof(getenv("SENS"));
    if (argc > 1 && !strcmp(argv[1], "csv")) {
        int i = argc > 2 ? atoi(argv[2]) - 1 : 3; unsigned sd = argc > 3 ? (unsigned)atoi(argv[3]) : 1;
        printf("h,T,Tset,u,aS,b,tout,aS_est,b_est,tout_est,Q,C_est,UA_est,fallback\n");
        run<NewCtl>(SC[i], sd, stdout);
        return 0;
    }
    int only = argc > 1 ? atoi(argv[1]) - 1 : -1;
    unsigned seeds = argc > 2 ? (unsigned)atoi(argv[2]) : 5;
    printf("밴드 = 설정 -0.5 ~ +2도. 구간 = 창을 닫았을 때 평형 온도가 설정+0.5 넘는 때(참값). 날마다 값 (섞임 지연 %.0f초, 센서 지연 %.0f초)\n", mixLagS, sensLagS);
    sweep<NewCtl>("새", only, seeds);
    if (!getenv("NOOLD")) sweep<OldCtl>("dev", only, seeds);
}
