#include "io_Wx.h"
#include "io_Json.h"
#include "Clock.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static_assert(sizeof(WxRec) == 32, "WxRec은 32바이트");

namespace Wx {

void clear(WxRec& r, uint32_t time) {
    memset(&r, 0, sizeof(r));
    r.time = time;
    r.ta = r.hm = r.ws = r.wd = r.rn = r.ss = r.si = WX_NONE;
    r.ca = WX_NONE8;
    r.fcDh = WX_NONE8; r.ft = WX_NONE8;
    r.sky = 0; r.pty = r.pop = r.reh = 255;
    r.wsd = r.vec = WX_NONE;
    r.ver = WX_VERSION;
}

uint32_t parseStamp(const char* s, size_t n) {
    if (n < 12) return 0;
    for (uint8_t i = 0; i < 12; i++) if (s[i] < '0' || s[i] > '9') return 0;
    auto num = [&](uint8_t a, uint8_t k) { int v = 0; for (uint8_t i = 0; i < k; i++) v = v * 10 + (s[a + i] - '0'); return v; };
    DateTime t = { (uint16_t)num(0, 4), (uint8_t)num(4, 2), (uint8_t)num(6, 2), (uint8_t)num(8, 2), (uint8_t)num(10, 2), 0 };
    if (t.year < Clock::YEAR_MIN || t.year > Clock::YEAR_MAX || !Clock::valid(t) || t.hour > 23 || t.minute > 59) return 0;
    return Clock::toSeconds(t);
}

// "-2.4" 같은 소수를 scale배 정수로 (float를 쓰지 않는다). 숫자가 아니면 false
static bool scaled(const char* s, size_t n, int32_t scale, int32_t& out) {
    size_t i = 0;
    bool neg = false;
    if (i < n && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; i++; }
    if (i >= n) return false;
    int64_t v = 0;
    bool any = false;
    for (; i < n && s[i] >= '0' && s[i] <= '9'; i++) { v = v * 10 + (s[i] - '0'); any = true; if (v > 1000000) return false; }
    v *= scale;
    if (i < n && s[i] == '.') {
        i++;
        int32_t d = scale;
        for (; i < n && s[i] >= '0' && s[i] <= '9'; i++) {   // scale보다 작은 자리는 버린다
            any = true;
            if (d > 1) { d /= 10; v += (s[i] - '0') * d; }
        }
    }
    if (!any || i != n) return false;
    out = (int32_t)(neg ? -v : v);
    return true;
}

static int16_t clamp16(int32_t v) { return v > 32767 ? 32767 : (v < -32767 ? -32767 : (int16_t)v); }

// 기상청 빈 값(-9, -9.0, -99.0 …): 음수를 빈 값으로 보는 칸
static int16_t nonNeg(const char* s, size_t n, int32_t scale) {
    int32_t v;
    if (!scaled(s, n, scale, v) || v < 0) return WX_NONE;
    return clamp16(v);
}

bool parseKma(const char* text, WxRec& r) {
    // 자료 줄: 맨 앞이 12자리 시각. '#'으로 시작하는 줄은 설명. 마지막 자료 줄을 쓴다
    const char* best = nullptr;
    size_t bestLen = 0;
    for (const char* p = text; p && *p;) {
        const char* e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        const char* q = p;
        while (q < p + len && *q == ' ') q++;
        if (parseStamp(q, (size_t)(p + len - q))) { best = q; bestLen = (size_t)(p + len - q); }
        p = e ? e + 1 : nullptr;
    }
    if (!best) return false;
    // 빈칸으로 나눈 칸들
    const uint8_t MAXT = 64;
    const char* tok[MAXT];
    size_t tl[MAXT];
    uint8_t nt = 0;
    for (size_t i = 0; i < bestLen && nt < MAXT;) {
        while (i < bestLen && (best[i] == ' ' || best[i] == '\t' || best[i] == '\r')) i++;
        if (i >= bestLen) break;
        size_t a = i;
        while (i < bestLen && best[i] != ' ' && best[i] != '\t' && best[i] != '\r') i++;
        tok[nt] = best + a; tl[nt] = i - a; nt++;
    }
    if (nt < 16) return false;
    uint32_t t = parseStamp(tok[0], tl[0]);
    if (!t) return false;
    r.time = t;
    // 앞에서: TM 0, STN 1, WD 2, WS 3, GST 4~6, PA 7, PS 8, PT 9, PR 10, TA 11, TD 12, HM 13, PV 14, RN 15
    int32_t v;
    r.wd = nonNeg(tok[2], tl[2], 1);
    r.ws = nonNeg(tok[3], tl[3], 10);
    r.ta = scaled(tok[11], tl[11], 10, v) && v > -900 ? clamp16(v) : WX_NONE;   // 기온은 -99.0이 빈 값
    r.hm = nonNeg(tok[13], tl[13], 10);
    r.rn = nonNeg(tok[15], tl[15], 10);
    if (r.rn == WX_NONE) r.rn = 0;                                         // 비가 없으면 기상청은 빈 값(-9.0)
    // 뒤에서 (모두 46칸): CA_TOT −21, SS −13, SI −12
    if (nt >= 46) {
        r.ca = (int8_t)(nonNeg(tok[nt - 21], tl[nt - 21], 1) == WX_NONE ? WX_NONE8 : nonNeg(tok[nt - 21], tl[nt - 21], 1));
        if (r.ca != WX_NONE8 && r.ca > 10) r.ca = WX_NONE8;
        r.ss = nonNeg(tok[nt - 13], tl[nt - 13], 100);
        r.si = nonNeg(tok[nt - 12], tl[nt - 12], 100);
    }
    r.flags |= 1;
    return true;
}

static bool strField(const char* obj, const char* key, char* out, size_t n) {
    const char* v = Json::get(obj, key);
    return v && Json::toStr(v, out, n);
}

bool parseForecast(const char* json, WxRec& r) {
    const char* p = json;
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    if (*p != '[') return false;
    const char* best = nullptr;
    int32_t bestD = 0;
    uint32_t bestT = 0;
    for (const char* it = Json::first(p); it; it = Json::next(it)) {
        char cd[16];
        if (!strField(it, "calldate", cd, sizeof(cd))) continue;
        uint32_t t = parseStamp(cd, strlen(cd));
        if (!t) continue;
        int32_t d = (int32_t)(t - r.time);
        int32_t ad = d < 0 ? -d : d;
        if (ad > 3 * 3600) continue;
        if (!best || ad < (bestD < 0 ? -bestD : bestD)) { best = it; bestD = d; bestT = t; }
    }
    if (!best) return false;
    (void)bestT;
    r.fcDh = (int8_t)(bestD / 3600);
    char s[24];
    int32_t v;
    if (strField(best, "t3h", s, sizeof(s)) && scaled(s, strlen(s), 1, v) && v > -100 && v < 100) r.ft = (int8_t)v;
    if (strField(best, "sky", s, sizeof(s)) && scaled(s, strlen(s), 1, v) && v >= 0 && v < 10) r.sky = (uint8_t)v;
    if (strField(best, "pty", s, sizeof(s)) && scaled(s, strlen(s), 1, v) && v >= 0 && v < 10) r.pty = (uint8_t)v;
    if (strField(best, "pop", s, sizeof(s)) && scaled(s, strlen(s), 1, v) && v >= 0 && v <= 100) r.pop = (uint8_t)v;
    if (strField(best, "reh", s, sizeof(s)) && scaled(s, strlen(s), 1, v) && v >= 0 && v <= 100) r.reh = (uint8_t)v;
    if (strField(best, "wsd", s, sizeof(s)) && scaled(s, strlen(s), 10, v) && v >= 0) r.wsd = clamp16(v);
    if (strField(best, "vec", s, sizeof(s)) && scaled(s, strlen(s), 1, v) && v >= 0 && v <= 360) r.vec = (int16_t)v;
    r.flags |= 2;
    return true;
}

const char* csvHeader() {
    return "time,ta,hm,ws,wd,rn,ss,si,ca,fc_dh,fc_t,fc_sky,fc_pty,fc_pop,fc_reh,fc_wsd,fc_vec\n";
}

// 빈 값은 빈칸, 소수는 정수로 (float를 쓰지 않는다)
static int fx(char* o, size_t n, int32_t v, int32_t div, bool none) {
    if (none) return snprintf(o, n, ",");
    int32_t a = v < 0 ? -v : v;
    if (div == 1) return snprintf(o, n, ",%ld", (long)v);
    int w = div == 10 ? 1 : 2;
    return snprintf(o, n, ",%s%ld.%0*ld", v < 0 ? "-" : "", (long)(a / div), w, (long)(a % div));
}

int csvLine(const WxRec& r, char* out, size_t n) {
    DateTime t = Clock::fromSeconds(r.time);
    int k = snprintf(out, n, "%04u-%02u-%02u %02u:%02u", t.year, t.month, t.day, t.hour, t.minute);
    bool ob = r.flags & 1, fc = r.flags & 2;
    struct C { int32_t v; int32_t div; bool none; };
    const C c[] = {
        { r.ta, 10, !ob || r.ta == WX_NONE }, { r.hm, 10, !ob || r.hm == WX_NONE }, { r.ws, 10, !ob || r.ws == WX_NONE },
        { r.wd, 1, !ob || r.wd == WX_NONE }, { r.rn, 10, !ob || r.rn == WX_NONE }, { r.ss, 100, !ob || r.ss == WX_NONE },
        { r.si, 100, !ob || r.si == WX_NONE }, { r.ca, 1, !ob || r.ca == WX_NONE8 },
        { r.fcDh, 1, !fc }, { r.ft, 1, !fc || r.ft == WX_NONE8 }, { r.sky, 1, !fc || r.sky == 0 },
        { r.pty, 1, !fc || r.pty == 255 }, { r.pop, 1, !fc || r.pop == 255 }, { r.reh, 1, !fc || r.reh == 255 },
        { r.wsd, 10, !fc || r.wsd == WX_NONE }, { r.vec, 1, !fc || r.vec == WX_NONE },
    };
    for (const C& x : c) {
        if (k < 0 || (size_t)k >= n) return k;
        k += fx(out + k, n - (size_t)k, x.v, x.div, x.none);
    }
    if (k > 0 && (size_t)k + 1 < n) { out[k++] = '\n'; out[k] = 0; }
    return k;
}

static const char* skyName(uint8_t sky, uint8_t pty) {
    if (pty == 1 || pty == 4) return "비";
    if (pty == 2) return "비/눈";
    if (pty == 3) return "눈";
    return sky == 1 ? "맑음" : (sky == 3 ? "구름 많음" : (sky == 4 ? "흐림" : "?"));
}

int shortText(const WxRec& r, char* out, size_t n) {
    DateTime t = Clock::fromSeconds(r.time);
    int k = snprintf(out, n, "%02u-%02u %02u시", t.month, t.day, t.hour);
    if ((r.flags & 1) && k > 0 && (size_t)k < n) {
        char a[12] = "--", b[12] = "--";
        if (r.ta != WX_NONE) { int32_t x = r.ta < 0 ? -r.ta : r.ta; snprintf(a, sizeof(a), "%s%ld.%ld", r.ta < 0 ? "-" : "", (long)(x / 10), (long)(x % 10)); }
        if (r.ws != WX_NONE) snprintf(b, sizeof(b), "%d.%d", r.ws / 10, r.ws % 10);
        k += snprintf(out + k, n - (size_t)k, " 거창 %s도 습도 %d%% 바람 %sm/s", a, r.hm == WX_NONE ? -1 : r.hm / 10, b);
        if (r.rn > 0 && k > 0 && (size_t)k < n) k += snprintf(out + k, n - (size_t)k, " 비 %d.%dmm", r.rn / 10, r.rn % 10);
    }
    if ((r.flags & 2) && k > 0 && (size_t)k < n)
        k += snprintf(out + k, n - (size_t)k, ", 예보 %s %d도", skyName(r.sky, r.pty), (int)r.ft);
    return k;
}

}  // namespace Wx
