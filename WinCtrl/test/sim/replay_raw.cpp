// 보드의 30초 원본(`raw` 출력)을 새 온도제어 그림자에 다시 넣어 본다 (2026-12-04). 펌웨어에 들어가지 않는다.
//   g++ -std=c++11 -O2 -I. test/sim/replay_raw.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp -o /tmp/rr
//   /tmp/rr raw.txt          : 지금 기본값
//   /tmp/rr raw.txt spec     : 2026-12-03 사양 값 (UA 0.05, b 0.9, 범위 0.2~4)
//   /tmp/rr raw.txt qB=0.000005 setMargin=0.5 : 값 바꿔 보기 (qB, UA, bOneOn, bOneOff, setMargin)
//   /tmp/rr raw.txt ... csv  : 30초마다 한 줄 (time,T,set,uReal%,uCmd%,alpha,b,sigmaB,betaC,d,Q,flags)
// 기록된 온도(0.1℃)를 30초 사이에서 직선으로 이어 1초마다 넣고, 창은 기록된 실제 위치(%)를 쓴다.
// 그림자는 창을 움직이지 않으므로 보드에서 돈 것과 같은 입력이다 (온도 측정 잡음만 다름).
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <vector>
#include "app_TempRegulator.h"
#include "Clock.h"

struct Rec { uint32_t s; float T, set, p1, p2; };

static bool parse(const char* line, Rec& r) {
    int Y, M, D, h, m, s;
    if (sscanf(line, "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &m, &s) != 6) return false;
    const char* f[15]; int n = 0; f[n++] = line;
    for (const char* c = line; *c && n < 15; c++) if (*c == ',') f[n++] = c + 1;
    if (n < 15 || f[1][0] == '-' || f[3][0] == '-' || f[4][0] == '-') return false;
    DateTime dt = { (uint16_t)Y, (uint8_t)M, (uint8_t)D, (uint8_t)h, (uint8_t)m, (uint8_t)s };
    r.s = Clock::toSeconds(dt);
    r.T = (float)atof(f[1]); r.set = (float)atof(f[2]); r.p1 = (float)atof(f[3]); r.p2 = (float)atof(f[4]);
    return true;
}

static void winView(float pct, TempRegulator::WinView& v) {
    // 표시 %: home 1.0, top 99.9 → pos = % × 100, home 100, limit 9990
    v.eligible = true;
    v.home = 100; v.limit = 9990;
    v.pos = (cs_t)(pct * 100 + 0.5f);
    v.posState = v.pos <= 0 ? PosState::CLOSED : PosState::VALID;
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: rr raw.txt [spec] [csv]\n"); return 1; }
    bool spec = false, csv = false;
    for (int i = 2; i < argc; i++) { if (!strcmp(argv[i], "spec")) spec = true; if (!strcmp(argv[i], "csv")) csv = true; }
    FILE* f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    std::vector<Rec> R; char line[512]; Rec r;
    while (fgets(line, sizeof line, f)) if (parse(line, r)) R.push_back(r);
    fclose(f);
    if (R.size() < 2) { fprintf(stderr, "no records\n"); return 1; }

    TmParams ep; TrParams rp;
    if (spec) {
        ep.UA = 0.05f; ep.b0 = 0.9f; ep.alpha0 = 0.5f; ep.bMin = 0.2f; ep.bMax = 4.0f; ep.qB = 0.03f; ep.bVar0 = 0.25f;
        rp.bOneOn = 1.8f; rp.bOneOff = 1.4f;   // (지금 기본 0.1 / 0.07)
    }
    // 값 바꿔 보기: qB=0.000005 bOneOn=0.06 bOneOff=0.045 setMargin=0.5 UA=0.018
    for (int i = 2; i < argc; i++) {
        const char* eq = strchr(argv[i], '=');
        if (!eq) continue;
        float val = (float)atof(eq + 1); size_t n = eq - argv[i];
        if (!strncmp(argv[i], "qB", n)) ep.qB = val;
        else if (!strncmp(argv[i], "UA", n)) ep.UA = val;
        else if (!strncmp(argv[i], "bOneOn", n)) rp.bOneOn = val;
        else if (!strncmp(argv[i], "bOneOff", n)) rp.bOneOff = val;
        else if (!strncmp(argv[i], "setMargin", n)) rp.setMargin = val;
        else { fprintf(stderr, "unknown %s\n", argv[i]); return 1; }
    }
    float beta, gamma;
    TempClimate::normal(Clock::fromSeconds(R[0].s).month, beta, gamma);
    TempRegulator reg;
    reg.begin(ep, rp, beta, gamma);

    double sumReal = 0, sumCmd = 0, sumAbs = 0; unsigned n = 0, nOne = 0, nEmg = 0;
    double sumB = 0; unsigned nB = 0;
    uint32_t ms = 0;
    if (csv) printf("time,T,set,uReal%%,uCmd%%,alpha,b,sigmaB,betaC,d,Q,flags\n");
    for (size_t i = 0; i + 1 < R.size(); i++) {
        const Rec& a = R[i]; const Rec& b = R[i + 1];
        uint32_t span = b.s - a.s;
        if (span == 0 || span > 120) continue;          // 기록이 끊긴 곳은 건너뜀
        TempRegulator::WinView v[2];
        winView(a.p1, v[0]); winView(a.p2, v[1]);
        reg.setSetpoint((int16_t)(a.set * 10 + 0.5f));
        for (uint32_t k = 0; k < span; k++) {
            float T = a.T + (b.T - a.T) * k / span;
            Job jobs[2];
            reg.tick(ms, a.s + k, true, (int16_t)(T * 10 + (T >= 0 ? 0.5f : -0.5f)), false, v, jobs);
            ms += 1000;
        }
        TempRegulator::Snap m = reg.snap();
        const TempEstimator& e = reg.est();
        float uReal = 50.0f * ((v[0].posState == PosState::VALID && v[0].pos > 100 ? (v[0].pos - 100) / 9890.0f : 0)
                             + (v[1].posState == PosState::VALID && v[1].pos > 100 ? (v[1].pos - 100) / 9890.0f : 0));
        float uCmd = m.uCmd / 10.0f;
        if (csv) {
            DateTime d = Clock::fromSeconds(b.s);
            printf("%02u:%02u:%02u,%.1f,%.1f,%.1f,%.1f,%.3f,%.4f,%.4f,%.2f,%.4f,%.3f,%u\n", d.hour, d.minute, d.second,
                   b.T, a.set, uReal, uCmd, e.alpha(), e.b(), e.sigmaB(), e.beta(), e.d(), reg.Q(), m.flags);
        }
        if (m.flags & 8) continue;
        sumReal += uReal; sumCmd += uCmd; sumAbs += fabsf(uCmd - uReal); n++;
        if (m.flags & 4) nOne++;
        if (m.flags & 16) nEmg++;
        if (uReal > 2) { sumB += e.b(); nB++; }
    }
    if (!csv) {
        const TempEstimator& e = reg.est();
        printf("%s: %zu records, day points %u\n", spec ? "spec values" : "current defaults", R.size(), n);
        printf("  open avg  real %.1f%%  shadow %.1f%%  |diff| %.1f%%\n", sumReal / n, sumCmd / n, sumAbs / n);
        printf("  b avg while open %.4f   end: alpha %.3f b %.4f sigmaB %.4f beta %.2f d %.4f\n",
               nB ? sumB / nB : 0, e.alpha(), e.b(), e.sigmaB(), e.beta(), e.d());
        printf("  one-window %u, emergency %u (of %u)\n", nOne, nEmg, n);
    }
    return 0;
}
