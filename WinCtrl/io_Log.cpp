#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "io_Log.h"
#include "Clock.h"

namespace ActLog {

struct Entry { uint32_t ms; uint8_t cat; char text[LINE_MAX_]; };
struct Bucket { uint8_t tokens; uint32_t ms; uint32_t lost; };

static SemaphoreHandle_t s_mx = nullptr;
static Entry    s_e[RING];
static uint8_t  s_head = 0, s_n = 0;
static uint32_t s_full = 0;                 // 고리가 차서 버린 줄
static Bucket   s_b[CAT_COUNT];
static uint32_t s_clockS = 0, s_clockMs = 0;

struct Lock {
    Lock() { if (s_mx) xSemaphoreTake(s_mx, portMAX_DELAY); }
    ~Lock() { if (s_mx) xSemaphoreGive(s_mx); }
};

void begin() {
    if (!s_mx) s_mx = xSemaphoreCreateMutex();
    s_head = s_n = 0;
    s_full = 0;
    s_clockS = s_clockMs = 0;
    for (uint8_t i = 0; i < CAT_COUNT; i++) { s_b[i].tokens = BURST; s_b[i].ms = 0; s_b[i].lost = 0; }
}

void setClock(uint32_t clockS, uint32_t ms) {
    Lock l;
    s_clockS = clockS;
    s_clockMs = ms;
}

static void put(uint32_t ms, Cat c, const char* text) {
    Entry& e = s_e[(s_head + s_n) % RING];
    e.ms = ms;
    e.cat = c;
    size_t n = strlen(text);
    if (n > sizeof(e.text) - 1) {
        n = sizeof(e.text) - 1;
        while (n && ((uint8_t)text[n] & 0xC0) == 0x80) n--;    // 한글 중간에서 자르지 않는다
    }
    memcpy(e.text, text, n);
    e.text[n] = 0;
    for (char* p = e.text; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
    s_n++;
}

static void vadd(uint32_t ms, Cat c, const char* fmt, va_list a) {
    char t[LINE_MAX_ + 8];
    vsnprintf(t, sizeof(t), fmt, a);
    Lock l;
    Bucket& b = s_b[c];
    uint32_t k = (int32_t)(ms - b.ms) > 0 ? (ms - b.ms) / REFILL_MS : 0;
    if (k) {
        b.ms += k * REFILL_MS;
        b.tokens = (uint8_t)(k >= (uint32_t)(BURST - b.tokens) ? BURST : b.tokens + k);
    }
    if (b.tokens == 0) { b.lost++; return; }
    if (s_n >= RING) { s_full++; return; }
    b.tokens--;
    // 막은 줄 수는 여유가 돌아온 뒤 한 번만 알린다 (알림이 또 줄을 늘리지 않게)
    if (b.lost && b.tokens >= 10 && s_n + 1 < RING) {
        char d[96];
        snprintf(d, sizeof(d), "(같은 갈래가 너무 잦아 %lu줄을 남기지 않음)", (unsigned long)b.lost);
        b.lost = 0;
        put(ms, c, d);
    }
    put(ms, c, t);
}

void add(Cat c, const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vadd(millis(), c, fmt, a);
    va_end(a);
}

void addAt(uint32_t ms, Cat c, const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vadd(ms, c, fmt, a);
    va_end(a);
}

size_t pop(char* out, size_t n) {
    static const char* const NAME[CAT_COUNT] = { "SYS ", "W1  ", "W2  ", "TEMP", "IN  ", "USER", "NET " };
    Lock l;
    if (n < OUT_MAX) return 0;
    if (s_n == 0) {
        if (!s_full) return 0;
        int k = snprintf(out, n, "(로그가 밀려 %lu줄을 남기지 못함)\n", (unsigned long)s_full);
        s_full = 0;
        return (size_t)k;
    }
    const Entry& e = s_e[s_head];
    char when[32];
    if (s_clockS) {
        int32_t d = (int32_t)(e.ms - s_clockMs);
        int32_t s = d >= 0 ? d / 1000 : -((-d + 999) / 1000);
        uint32_t tenth = (uint32_t)(d - s * 1000) / 100;
        DateTime t = Clock::fromSeconds(s_clockS + (uint32_t)s);
        snprintf(when, sizeof(when), "%04u-%02u-%02u %02u:%02u:%02u.%lu", (unsigned)t.year, (unsigned)t.month, (unsigned)t.day,
                 (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second, (unsigned long)tenth);
    } else {
        snprintf(when, sizeof(when), "up+%lu.%lus", (unsigned long)(e.ms / 1000), (unsigned long)(e.ms % 1000 / 100));
    }
    int k = snprintf(out, n, "%s %s %s\n", when, NAME[e.cat < CAT_COUNT ? e.cat : 0], e.text);
    s_head = (uint8_t)((s_head + 1) % RING);
    s_n--;
    return k > 0 ? (size_t)k : 0;
}

uint8_t count() { Lock l; return s_n; }

}  // namespace ActLog
