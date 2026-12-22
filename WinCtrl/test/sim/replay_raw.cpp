// 보드의 온도제어 기록(`raw` 출력)을 PC에서 다시 돌린다 (2026-12-04). 펌웨어에 들어가지 않는다.
// 2026-12-22부터 온도제어는 "모형 예측"(기록 모양 5, 01.09). 보드는 30초 기록을 남기므로 10초 단계로 나누고 온도는 앞뒤 기록의
// 평균 사이를 곧게 이어 넣는다: 보드와 똑같지는 않고 가깝다 (동작 횟수와 이유를 견준다).
// 옛 기록(모양 1~3)도 입력 칸(온도, 창, 설정, 시각)은 같으므로 새 규칙으로 다시 돌려 볼 수 있다 (보드 쪽 판단 칸은 견주지 않음).
//   g++ -std=c++11 -O2 -I. test/sim/replay_raw.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp -o /tmp/rr
//   /tmp/rr raw.txt                      : 보드와 같은 값으로 다시 돌려 동작 횟수와 이유를 견준다 (요약)
//   /tmp/rr raw.txt b=0.3 ...            : 값을 바꿔 그때 어떤 동작이 나왔을지 (band, b, D, tau, k, g, tout, H, cold, gain, gapS)
//   ventexp=53                           : 보드의 VENT EXP 설정 (기록에 없으므로 보드 설정과 같게 넣는다, 기본 0)
//   /tmp/rr raw.txt ... csv              : 기록마다 한 줄 (time,T,set,u%,v,P,boardWhy,replayWhy,replayWait)
//   rise=30 set=30                       : 일출·일몰 보정 분 (변온관리 설정). 기록에 없으므로 보드 설정과 같게 넣는다 (기본 30/30)
// 창은 기록된 실제 위치를 쓰므로 값을 바꾼 결과는 "그 순간 무엇을 했을지"다 (창이 달리 움직인 뒤까지는 아님).
// 다시 켜짐(ms가 줄어듦)마다 Dispatcher처럼 처음부터 시작한다.
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <string>
#include "app_TempRegulator.h"
#include "Clock.h"

static bool parse(const char* line, TempRec& r) {
    if (line[0] != '2' && strncmp(line, "up+", 3) != 0) return false;
    const char* f[26]; int n = 0; f[n++] = line;
    for (const char* c = line; *c && n < 26; c++) if (*c == ',') f[n++] = c + 1;
    if (n != 24) return false;
    r = TempRec();
    if (line[0] == 'u') r.time = (uint32_t)strtoul(line + 3, nullptr, 10) | TEMP_REC_UPTIME;
    else {
        int Y, M, D, h, m, s;
        if (sscanf(line, "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &m, &s) != 6) return false;
        DateTime dt = { (uint16_t)Y, (uint8_t)M, (uint8_t)D, (uint8_t)h, (uint8_t)m, (uint8_t)s };
        r.time = Clock::toSeconds(dt);
    }
    r.ms = (uint32_t)strtoul(f[1], nullptr, 10);
    r.dtMs = (uint16_t)atoi(f[2]);
    r.Tm = strtof(f[3], nullptr);
    r.uAvg = strtof(f[4], nullptr);
    r.setT = (int16_t)lround(atof(f[5]) * 10);
    for (int i = 0; i < 2; i++) {
        r.pos[i] = atol(f[6 + 4 * i]); r.home[i] = atol(f[7 + 4 * i]); r.limit[i] = atol(f[8 + 4 * i]);
        r.win[i] = (uint8_t)atoi(f[9 + 4 * i]);
    }
    // 기록 모양 5의 판단 칸 (v, why, sinceS, P, Tnow, vent, Pact, uCmd). 옛 모양이면 쓰지 않는다
    r.alpha = (int16_t)lround(atof(f[14]) * 1000);
    r.b = (uint16_t)atol(f[15]);
    r.sigmaB = (uint16_t)atol(f[16]);
    r.beta = (int16_t)lround(atof(f[17]) * 100);
    r.d = (int16_t)lround(atof(f[18]) * 100);
    r.innov = (int16_t)lround(atof(f[19]) * 1000);
    r.q = (int16_t)lround(atof(f[20]) * 100);
    r.uCmd = (uint16_t)lround(atof(f[21]) * 1000);
    r.flags = (uint8_t)atoi(f[22]);
    r.mode = (uint8_t)atoi(f[23]);
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: rr raw.txt [name=value ...] [csv]\n"); return 1; }
    bool csv = false, changed = false;
    TmParams ep; TrParams rp;
    int riseMin = 30, setMin = 30;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "csv")) { csv = true; continue; }
        const char* eq = strchr(argv[i], '=');
        if (!eq) { fprintf(stderr, "unknown %s\n", argv[i]); return 1; }
        float v = (float)atof(eq + 1); std::string k(argv[i], eq - argv[i]);
        if (k == "rise") { riseMin = (int)v; continue; }
        if (k == "set") { setMin = (int)v; continue; }
        if (k == "ventexp") { rp.ventExp = (int16_t)v; continue; }
        changed = true;                                   // 보정 분과 VENT EXP는 보드 설정을 맞추는 것이라 바꾼 값으로 보지 않는다
        if (k == "band") rp.band = v;
        else if (k == "b") rp.mB = v;
        else if (k == "D") rp.mDelayS = v;
        else if (k == "tau") rp.mTauS = v;
        else if (k == "k") rp.mK = v;
        else if (k == "g") rp.mG = v;
        else if (k == "tout") rp.tout = v;
        else if (k == "H") rp.horizonMin = v;
        else if (k == "cold") rp.coldW = v;
        else if (k == "gain") rp.minGain = v;
        else if (k == "gapS") rp.gapMs = (uint32_t)(v * 1000);
        else { fprintf(stderr, "unknown %s\n", argv[i]); return 1; }
    }
    FILE* f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    std::vector<TempRec> R; char line[512]; TempRec r;
    while (fgets(line, sizeof line, f)) if (parse(line, r)) R.push_back(r);
    fclose(f);
    if (R.empty()) { fprintf(stderr, "no records (30 s record format, version %u)\n", (unsigned)TEMP_REC_VERSION); return 1; }
    bool v4 = (R[0].mode >> 4) >= 5;   // 보드가 같은 규칙(모양 5)일 때만 보드 동작과 견준다
    rp.riseShiftMin = (uint16_t)riseMin;
    rp.setShiftMin = (uint16_t)setMin;

    TempRegulator reg;
    int16_t set = 0;
    uint32_t lastMs = 0;
    unsigned boots = 0, n = 0, actB = 0, actR = 0, sameAct = 0;
    unsigned whyB[16] = {}, whyR[16] = {};
    if (csv) printf("time,T,set,u%%,v,P,boardWhy,replayWhy,replayWait\n");
    for (size_t k = 0; k < R.size(); k++) {
        const TempRec& a = R[k];
        if (k == 0 || a.ms < lastMs) {                       // 처음, 다시 켜짐: Dispatcher::begin과 같게
            reg = TempRegulator();
            reg.begin(ep, rp);
            reg.setSetpoint(a.setT);
            set = a.setT; boots++;
        }
        lastMs = a.ms;
        uint32_t clockS = (a.flags & 32) ? a.time : 0;
        if (a.setT != set) { set = a.setT; reg.setSetpoint(set); }
        TempRegulator::WinView v[2];
        for (int i = 0; i < 2; i++) {
            v[i].eligible = a.win[i] & 1;
            v[i].posState = (PosState)((a.win[i] >> 1) & 3);
            v[i].pos = a.pos[i]; v[i].home = a.home[i]; v[i].limit = a.limit[i];
            // 옛 기록에는 없다: 앞 기록과 위치가 다르면 움직이는 중으로 짐작한다
            v[i].moving = v4 ? (a.win[i] & 32) != 0 : (k > 0 && R[k - 1].pos[i] != a.pos[i]);
        }
        Job jobs[2];
        TempRec b;
        // 이 기록의 평균(가운데 시각)에서 앞뒤 기록의 평균으로 이어지는 직선 위의 온도
        float Tp = a.Tm, Tn = a.Tm;
        if (k > 0 && R[k - 1].ms < a.ms && a.ms - R[k - 1].ms < 90000) Tp = R[k - 1].Tm;
        if (k + 1 < R.size() && R[k + 1].ms > a.ms && R[k + 1].ms - a.ms < 90000) Tn = R[k + 1].Tm;
        uint8_t why = 0;
        int nq = (a.dtMs + 5000) / 10000;                    // 보통 3. 센서가 끊겼던 긴 기록은 1
        if (nq < 1 || a.dtMs > 45000) nq = 1;
        for (int q = 0; q < nq; q++) {
            float x = (q - (nq - 1) / 2.0f) / nq;
            float T = a.Tm + (x < 0 ? (a.Tm - Tp) : (Tn - a.Tm)) * x;
            uint32_t back = (uint32_t)a.dtMs * (nq - 1 - q) / nq;
            reg.step10(a.ms - back, a.dtMs / nq, clockS ? clockS - back / 1000 : 0, T, a.uAvg, (a.flags & 128) != 0, v, jobs);
            reg.takeRec(b);
            if (b.b & 0xFF) why = (uint8_t)(b.b & 0xFF);
        }
        n++;
        uint8_t wb = v4 ? (uint8_t)(a.b & 0xFF) : 0;
        if (wb) { actB++; whyB[wb & 15]++; }
        if (why) { actR++; whyR[why & 15]++; }
        if (v4 && ((wb != 0) == (why != 0))) sameAct++;
        if (csv) {
            if (clockS) { DateTime d = Clock::fromSeconds(clockS); printf("%04u-%02u-%02u %02u:%02u:%02u", d.year, d.month, d.day, d.hour, d.minute, d.second); }
            else printf("up+%lu", (unsigned long)(a.time & ~TEMP_REC_UPTIME));
            printf(",%.3f,%.1f,%.1f,%.3f,%.2f,%u,%u,%u\n", a.Tm, a.setT / 10.0, a.uAvg * 100, reg.v(), reg.P(), wb, why,
                   (unsigned)(b.b >> 8));
        }
    }
    if (!csv) {
        printf("%u records, %u boots\n", n, boots);
        if (v4) printf("  board actions %u, replay actions %u%s; records where both acted or both did not: %u/%u\n",
                       actB, actR, changed ? " (values changed)" : "", sameAct, n);
        else printf("  old record format (version %u): replay actions %u with the new rule\n", (unsigned)(R[0].mode >> 4), actR);
        printf("  %-16s %6s %6s\n", "reason", "board", "replay");
        for (int w = 1; w < 16; w++) if (whyB[w] || whyR[w]) printf("  %-16s %6u %6u\n", trWhyName((uint8_t)w), whyB[w], whyR[w]);
    }
    return 0;
}
