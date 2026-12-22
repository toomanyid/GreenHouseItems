#include <Arduino.h>
#include <time.h>
#include <sys/time.h>
#include <esp_sntp.h>
#include "dev_SysClock.h"

namespace SysClock {

static volatile uint32_t s_ntpCount = 0, s_ntpMs = 0;

// 1970-01-01부터 2000-01-01까지 초
static const int64_t EPOCH_2000 = 946684800LL;

bool read(DateTime& t) {
    struct timeval tv;
    if (gettimeofday(&tv, nullptr) != 0) return false;
    int64_t local = (int64_t)tv.tv_sec + TZ_S - EPOCH_2000;
    if (local < (int64_t)Clock::toSeconds(DateTime{ Clock::YEAR_MIN, 1, 1, 0, 0, 0 }) || local > 0xFFFFFFFFLL) return false;
    t = Clock::fromSeconds((uint32_t)local);
    return true;
}

bool write(const DateTime& t) {
    if (!Clock::valid(t)) return false;
    struct timeval tv = {};
    tv.tv_sec = (time_t)((int64_t)Clock::toSeconds(t) + EPOCH_2000 - TZ_S);
    return settimeofday(&tv, nullptr) == 0;
}

static void onSync(struct timeval*) { s_ntpCount = s_ntpCount + 1; s_ntpMs = millis() | 1; }

void startNtp() {
    sntp_set_time_sync_notification_cb(onSync);
    configTime(0, 0, "pool.ntp.org", "time.google.com", "time.bora.net");   // UTC로 받고 KST는 read()에서 더한다
}

uint32_t ntpCount() { return s_ntpCount; }
uint32_t ntpLastMs() { return s_ntpMs; }

}  // namespace SysClock
