// 보드의 온도제어 기록(`raw` 출력)을 PC에서 다시 돌린다 (2026-12-04). 펌웨어에 들어가지 않는다.
// 2026-12-12부터 보드는 30초 기록(모양 3)을 남긴다. 10초 단계로 나누고 온도는 앞뒤 기록의 평균 사이를 곧게 이어 넣으므로
// 보드와 똑같지는 않고 가깝다 (개도 명령의 평균 차이를 찍는다). 옛 10초 기록(모양 1, 2)은 전처럼 똑같이 다시 돈다.
//   g++ -std=c++11 -O2 -I. test/sim/replay_raw.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp -o /tmp/rr
//   /tmp/rr raw.txt                      : 보드와 같은 값으로 다시 돌려 보드 기록과 같은지 확인 (요약)
//   /tmp/rr raw.txt setMargin=0.5 qB=... : 값을 바꿔 그때 개도 명령이 어떻게 달라졌을지 (qB, UA, bOneOn, bOneOff, setMargin, Kp, Ki)
//   /tmp/rr raw.txt ... csv              : 기록마다 한 줄 (time,T,set,uReal%,uBoard%,uReplay%,alpha,b,sigmaB,beta,d,Q,flags)
//   rise=30 set=30                       : 일출·일몰 보정 분 (변온관리 설정, 2026-12-06). 기록에 없으므로 보드 설정과
//                                          같게 넣는다. 기본은 기록 모양 2 이상이면 30/30(기본값), 1이면 0/0
// 10초 기록에는 추정기와 판단에 들어간 입력(10초 평균 온도와 개도, 창 위치, 설정, 멈춤, 시각, ms)이 그대로 있다.
// 그래서 같은 값이면 보드와 똑같은 결과가 나온다 (test_tempmodel test_replay_same).
// 창은 기록된 실제 위치를 쓰므로 값을 바꾼 결과는 "그 순간 무엇을 명령했을지"다 (창이 달리 움직인 뒤까지는 아님).
// 다시 켜짐(ms가 줄어듦)마다 Dispatcher처럼 처음부터 시작하고, 시계를 알게 되거나 달이 바뀌면 그달 평년값을 넣는다.
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <vector>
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
    r.alpha = (int16_t)lround(atof(f[14]) * 1000);
    r.b = (uint16_t)lround(atof(f[15]) * 10000);
    r.sigmaB = (uint16_t)lround(atof(f[16]) * 10000);
    r.beta = (int16_t)lround(atof(f[17]) * 100);
    r.d = (int16_t)lround(atof(f[18]) * 10000);
    r.innov = (int16_t)lround(atof(f[19]) * 1000);
    r.q = (int16_t)lround(atof(f[20]) * 1000);
    r.uCmd = (uint16_t)lround(atof(f[21]) * 10);
    r.flags = (uint8_t)atoi(f[22]);
    r.mode = (uint8_t)atoi(f[23]);
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: rr raw.txt [name=value ...] [csv]\n"); return 1; }
    bool csv = false, changed = false;
    TmParams ep; TrParams rp;
    int riseMin = -1, setMin = -1;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "csv")) { csv = true; continue; }
        const char* eq = strchr(argv[i], '=');
        if (!eq) { fprintf(stderr, "unknown %s\n", argv[i]); return 1; }
        float v = (float)atof(eq + 1); size_t n = eq - argv[i];
        bool model = !(n == 4 && !strncmp(argv[i], "rise", n)) && !(n == 3 && !strncmp(argv[i], "set", n));
        if (model) changed = true;                         // 보정 분은 보드 설정을 맞추는 것이라 바꾼 값으로 보지 않는다
        if (!strncmp(argv[i], "qB", n)) ep.qB = v;
        else if (!strncmp(argv[i], "UA", n)) ep.UA = v;
        else if (!strncmp(argv[i], "bOneOn", n)) rp.bOneOn = v;
        else if (!strncmp(argv[i], "bOneOff", n)) rp.bOneOff = v;
        else if (!strncmp(argv[i], "setMargin", n)) rp.setMargin = v;
        else if (!strncmp(argv[i], "Kp", n)) rp.Kp = v;
        else if (!strncmp(argv[i], "Ki", n)) rp.Ki = v;
        else if (n == 4 && !strncmp(argv[i], "rise", n)) riseMin = (int)v;
        else if (n == 3 && !strncmp(argv[i], "set", n)) setMin = (int)v;
        else { fprintf(stderr, "unknown %s\n", argv[i]); return 1; }
    }
    FILE* f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    std::vector<TempRec> R; char line[512]; TempRec r;
    while (fgets(line, sizeof line, f)) if (parse(line, r)) R.push_back(r);
    fclose(f);
    if (R.empty()) { fprintf(stderr, "no records (30 s record format, version %u)\n", (unsigned)TEMP_REC_VERSION); return 1; }
    bool v2 = (R[0].mode >> 4) >= 2, v3 = (R[0].mode >> 4) >= 3;
    double sumDiff = 0;
    if (riseMin < 0) riseMin = v2 ? 30 : 0;
    if (setMin < 0) setMin = v2 ? 30 : 0;
    rp.riseShiftMin = (uint16_t)riseMin;
    rp.setShiftMin = (uint16_t)setMin;

    TempRegulator reg;
    uint8_t month = 0;
    int16_t set = 0;
    uint32_t lastMs = 0;
    unsigned boots = 0, n = 0, nDay = 0, decided = 0, same = 0, sameU = 0;
    double sumReal = 0, sumBoard = 0, sumNew = 0;
    if (csv) printf("time,T,set,uReal%%,uBoard%%,uReplay%%,alpha,b,sigmaB,beta,d,Q,flags\n");
    for (size_t k = 0; k < R.size(); k++) {
        const TempRec& a = R[k];
        if (k == 0 || a.ms < lastMs) {                       // 처음, 다시 켜짐: Dispatcher::begin과 같게
            float beta, gamma;
            TempClimate::normal(0, beta, gamma);
            reg = TempRegulator();
            reg.begin(ep, rp, beta, gamma);
            reg.setSetpoint(a.setT);
            set = a.setT; month = 0; boots++;
        }
        lastMs = a.ms;
        uint32_t clockS = (a.flags & 32) ? a.time : 0;
        if (clockS) {
            uint8_t m = Clock::fromSeconds(clockS).month;
            if (m != month) { float beta, gamma; TempClimate::normal(m, beta, gamma); reg.setClimate(beta, gamma); month = m; }
        }
        if (a.setT != set) { set = a.setT; reg.setSetpoint(set); reg.decideNow(); }
        TempRegulator::WinView v[2];
        for (int i = 0; i < 2; i++) {
            v[i].eligible = a.win[i] & 1;
            v[i].posState = (PosState)((a.win[i] >> 1) & 3);
            v[i].pos = a.pos[i]; v[i].home = a.home[i]; v[i].limit = a.limit[i];
        }
        Job jobs[2];
        TempRec b;
        if (v3) {
            // 이 기록의 평균(가운데 시각)에서 앞뒤 기록의 평균으로 이어지는 직선 위의 온도
            float Tp = a.Tm, Tn = a.Tm;
            if (k > 0 && R[k - 1].ms < a.ms && a.ms - R[k - 1].ms < 90000) Tp = R[k - 1].Tm;
            if (k + 1 < R.size() && R[k + 1].ms > a.ms && R[k + 1].ms - a.ms < 90000) Tn = R[k + 1].Tm;
            uint8_t flags = 0, w0 = 0, w1 = 0;
            int nq = (a.dtMs + 5000) / 10000;                // 보통 3
            if (nq < 1) nq = 1;
            for (int q = 0; q < nq; q++) {
                float x = (q - (nq - 1) / 2.0f) / nq;
                float T = a.Tm + (x < 0 ? (a.Tm - Tp) : (Tn - a.Tm)) * x;
                uint32_t back = (uint32_t)a.dtMs * (nq - 1 - q) / nq;
                reg.step10(a.ms - back, a.dtMs / nq, clockS ? clockS - back / 1000 : 0, T, a.uAvg, (a.flags & 128) != 0, v, jobs);
                reg.takeRec(b);
                flags |= b.flags & (64 | 16); w0 |= b.win[0] & 24; w1 |= b.win[1] & 24;
            }
            b.flags |= flags; b.win[0] |= w0; b.win[1] |= w1;
            sumDiff += fabs((double)b.uCmd - a.uCmd) / 10;
        } else {
            reg.step10(a.ms, a.dtMs, clockS, a.Tm, a.uAvg, (a.flags & 128) != 0, v, jobs);
            reg.takeRec(b);
        }
        n++;
        if (b.flags & 64) decided++;
        // 출력 칸은 정수로 남은 값끼리 비교 (보드와 같으면 같아야 함)
        bool eqAll = b.alpha == a.alpha && b.b == a.b && b.sigmaB == a.sigmaB && b.beta == a.beta && b.d == a.d
                  && b.q == a.q && b.uCmd == a.uCmd && b.flags == a.flags
                  && (b.win[0] & 24) == (a.win[0] & 24) && (b.win[1] & 24) == (a.win[1] & 24);
        if (eqAll) same++;
        if (b.uCmd == a.uCmd) sameU++;
        if (!(a.flags & 8)) { nDay++; sumReal += a.uAvg * 100; sumBoard += a.uCmd / 10.0; sumNew += b.uCmd / 10.0; }
        if (csv) {
            if (clockS) { DateTime d = Clock::fromSeconds(clockS); printf("%04u-%02u-%02u %02u:%02u:%02u", d.year, d.month, d.day, d.hour, d.minute, d.second); }
            else printf("up+%lu", (unsigned long)(a.time & ~TEMP_REC_UPTIME));
            printf(",%.3f,%.1f,%.1f,%.1f,%.1f,%.3f,%.4f,%.4f,%.2f,%.4f,%.3f,%u\n", a.Tm, a.setT / 10.0, a.uAvg * 100,
                   a.uCmd / 10.0, b.uCmd / 10.0, b.alpha / 1000.0, b.b / 10000.0, b.sigmaB / 10000.0, b.beta / 100.0,
                   b.d / 10000.0, b.q / 1000.0, b.flags);
        }
    }
    if (!csv) {
        printf("%u records, %u boots, %u decisions\n", n, boots, decided);
        if (!changed && v3) printf("  30 s records: opening command differs from board by %.1f%% on average\n", n ? sumDiff / n : 0);
        else if (!changed) printf("  same as board: %u/%u records (opening command %u/%u)\n", same, n, sameU, n);
        else printf("  (values changed: compare opening commands)\n");
        printf("  daytime avg opening  real %.1f%%  board command %.1f%%  replay command %.1f%%\n",
               nDay ? sumReal / nDay : 0, nDay ? sumBoard / nDay : 0, nDay ? sumNew / nDay : 0);
    }
    return 0;
}
