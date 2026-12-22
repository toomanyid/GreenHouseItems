// 온도제어 30초 기록(Store::raw*, 3일)과 동작 로그(Store::log*)의 플래시 저장 PC 시험: 메모리 LittleFS로 (2026-12-12)
#include "../minitest.h"
#include "Store.h"
#include <LittleFS.h>
#include <Preferences.h>

static uint32_t g_seen[200];
static uint32_t g_n = 0;
static void collect(const TempRec& r, void*) { if (g_n < 200) g_seen[g_n] = r.time; g_n++; }

static void add(uint32_t from, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) { TempRec r = {}; r.time = from + i; Store::rawAppend(r); }
}

static void test_order_and_old_files() {
    g_fs.files.clear();
    g_fs.files["/st.bin"].resize(10);                         // 옛 10분 요약은 지운다
    g_fs.files["/r3.bin"].resize(32);                         // 옛 30초 원본도 지운다
    g_fs.files["/r4.bin"].resize(32);
    { uint32_t v[2] = { 3, 4 }; auto& x = g_fs.files["/raw.idx"]; x.assign((const char*)v, (const char*)v + sizeof(v)); }
    g_fs.files["/t7.bin"].resize(64);                         // 옛 10초 기록도 지운다
    g_fs.files["/t8.bin"].resize(64);
    { uint32_t v[2] = { 7, 8 }; auto& x = g_fs.files["/t.idx"]; x.assign((const char*)v, (const char*)v + sizeof(v)); }
    Store::rawBegin();
    CHECK(g_fs.files.empty());
    g_fs.files["/t0.bin"].resize(64);                         // 첫 파일만 있어 목록이 없던 보드
    Store::rawBegin();
    CHECK(g_fs.files.empty());
    g_fs.writes = 0;
    add(0, 19);
    CHECK(Store::rawCount() == 19 && g_fs.writes == 0);       // 20건(10분)이 모이기 전에는 쓰지 않는다
    add(19, 1);
    CHECK(Store::rawCount() == 20 && g_fs.writes == 20 * sizeof(TempRec));
    add(20, 5);
    CHECK(Store::rawFlush() && g_fs.writes == 25 * sizeof(TempRec));          // 로그를 쓸 때 같이 쓴다
    CHECK(Store::rawFlush() && g_fs.writes == 25 * sizeof(TempRec));
    add(25, 40);
    CHECK(Store::rawCount() == 65);
    g_n = 0; Store::rawEach(10, collect, nullptr);            // 최근 10건, 오래된 것부터
    CHECK(g_n == 10 && g_seen[0] == 55 && g_seen[9] == 64);
    CHECK(g_fs.files["/m0.bin"].size() == 65 * sizeof(TempRec));
    CHECK(Store::RAW_CAP == 3 * 2880);
}

static void test_wrap_deletes_oldest_file() {
    g_fs.files.clear();
    g_fs.writes = 0; g_fs.maxWriteAt = 0;
    Store::rawBegin();
    Store::rawFlush();
    uint32_t total = Store::RAW_CAP + Store::RAW_CHUNK * 2 + 100;   // 3일 + 12시간 남짓
    add(1000, total);
    Store::rawFlush();
    CHECK(Store::rawCount() <= Store::RAW_CAP && Store::rawCount() > Store::RAW_CAP - Store::RAW_CHUNK);
    unsigned chunks = 0;
    for (auto& f : g_fs.files) if (f.first[1] == 'm' && f.first != "/m.idx") chunks++;
    CHECK(chunks <= Store::RAW_CHUNKS);
    CHECK(g_fs.maxWriteAt == 0);                              // 늘 파일 끝에만 썼다
    g_n = 0; Store::rawEach(3, collect, nullptr);
    CHECK(g_n == 3 && g_seen[2] == 1000 + total - 1 && g_seen[0] == 1000 + total - 3);
    // 다시 켜도 같은 건수와 같은 끝
    uint32_t c = Store::rawCount();
    Store::rawBegin();
    CHECK(Store::rawCount() == c);
    g_n = 0; Store::rawEach(150, collect, nullptr);           // 파일 경계를 넘는 읽기
    CHECK(g_n == 150 && g_seen[149] == 1000 + total - 1 && g_seen[0] == 1000 + total - 150);
    // 가장 오래된 것: 전부 읽으면 처음이 지운 파일 다음
    g_n = 0; Store::rawEach(Store::rawCount(), collect, nullptr);
    CHECK(g_n == c && g_seen[0] == 1000 + total - c);
}

// 에러 기록: 옛 모양(시각 없음, 12바이트)을 읽어 옮기고, 새 모양은 그대로 (2026-12-05)
static void test_error_log_migrate() {
    struct V1 { uint8_t window; Cause cause; bool acked; uint16_t bootCount; uint32_t uptimeS; };
    CHECK(sizeof(V1) == 12);
    V1 old[ERROR_LOG_SIZE] = {};
    old[0] = { 1, Cause::LIMIT_HIT, true, 12, 189 };
    old[1] = { 0, Cause::TEMP_LOST, false, 87, 468 };
    Preferences p;
    p.putBytes("elog", old, sizeof(old));
    p.putUChar("ecnt", 2);
    ErrorLog log;
    Store::loadErrors(log);
    CHECK(log.count() == 2);
    CHECK(log.at(0).window == 1 && log.at(0).cause == Cause::LIMIT_HIT && log.at(0).acked && log.at(0).bootCount == 12
          && log.at(0).uptimeS == 189 && log.at(0).time == 0);
    CHECK(log.at(1).cause == Cause::TEMP_LOST && !log.at(1).acked && log.at(1).bootCount == 87 && log.at(1).time == 0);
    CHECK(log.add(2, Cause::OVERLOAD, 96, 30, 123456789));
    CHECK(Store::saveErrors(log));
    CHECK(p.getBytesLength("elog") == ErrorLog::rawSize());
    ErrorLog back;
    Store::loadErrors(back);
    CHECK(back.count() == 3 && back.newest(0).time == 123456789 && back.newest(0).bootCount == 96);
    p.putBytes("elog", old, 5);                                  // 모르는 크기: 비운다
    Store::loadErrors(back);
    CHECK(back.count() == 0);
}

static std::string g_log;
static unsigned g_lines;
static void keep(const char* l, size_t n, void*) { g_log.append(l, n); g_lines++; }
static void readLog(const char* from, const char* until) { g_log.clear(); g_lines = 0; Store::logEach(from, until, keep, nullptr); }

// 동작 로그: 줄 단위, 시각으로 골라 읽기, 넘치면 오래된 파일부터 지움, 다시 켜도 이어 씀
static void test_log_files() {
    g_fs.files.clear();
    Store::rawBegin();
    CHECK(Store::logBegin() && Store::logBytes() == 0);
    const char* a = "2026-12-12 13:30:29.0 SYS  하나\n2026-12-12 13:36:33.5 SYS  둘\n";
    const char* b = "up+1.0s SYS  시계 없음\n2026-12-12 14:00:00.0 W1   셋\n2026-12-13 00:00:01.0 W1   넷\n";
    CHECK(Store::logAppend(a, strlen(a)) && Store::logAppend(b, strlen(b)));
    readLog("", "");
    CHECK(g_log == std::string(a) + b);
    readLog("2026-12-12 13:36", "");                          // 그때부터. 시각 없는 줄은 앞 줄을 따라감
    CHECK(g_lines == 4 && g_log.find("둘") != std::string::npos && g_log.find("하나") == std::string::npos);
    readLog("2026-12-12 14", "2026-12-12 14");                // 그 시만
    CHECK(g_lines == 1 && g_log.find("셋") != std::string::npos);
    readLog("2026-12-13", "2026-12-13");                      // 그 날만
    CHECK(g_lines == 1 && g_log.find("넷") != std::string::npos);
    CHECK(Store::logBegin() && Store::logBytes() == strlen(a) + strlen(b));

    // 가득 채우기: 파일 수와 크기가 넘지 않고, 줄이 잘리지 않고, 마지막 줄이 남는다
    char l[120];
    uint32_t n = Store::LOG_CHUNK * (Store::LOG_CHUNKS + 2) / 80;
    for (uint32_t i = 0; i < n; i++) {
        int k = snprintf(l, sizeof(l), "2027-01-%02u %02u:%02u:%02u.0 W1   %08u 0123456789012345678901234567890123456789\n",
                         (unsigned)(1 + i / 86400), (unsigned)(i / 3600 % 24), (unsigned)(i / 60 % 60), (unsigned)(i % 60), (unsigned)i);
        Store::logAppend(l, (size_t)k);
    }
    unsigned files = 0;
    for (auto& f : g_fs.files) if (f.first[1] == 'l' && f.first != "/l.idx") { files++; CHECK(f.second.size() <= Store::LOG_CHUNK); }
    CHECK(files == Store::LOG_CHUNKS);
    readLog("", "");
    CHECK(g_log.size() > (Store::LOG_CHUNKS - 1) * (Store::LOG_CHUNK - 200) && g_log.compare(0, 8, "2027-01-") == 0);
    CHECK(g_log.size() >= strlen(l) && g_log.compare(g_log.size() - strlen(l), strlen(l), l) == 0);
    std::string all = g_log;
    char from[24];
    memcpy(from, l, 16); from[16] = 0;                        // 마지막 1분만: 뒤 파일부터 찾는다
    readLog(from, "");
    CHECK(g_lines >= 1 && g_lines <= 60 && all.compare(all.size() - g_log.size(), g_log.size(), g_log) == 0);
    Store::logBegin();                                        // 다시 켜도 같은 내용
    readLog("", "");
    CHECK(g_log == all);
    // 30초 기록 3일과 함께 두어도 3.5MB 안
    CHECK(Store::LOG_CHUNK * Store::LOG_CHUNKS + Store::RAW_CAP * sizeof(TempRec) < 3538944u * 85 / 100);
}

// 기상 기록 (2026-12-22): 달마다 파일, 12달을 넘으면 오래된 달을 지움, 같은 시각은 한 번만, 다시 켜도 이어 감
#include "Clock.h"
static uint32_t g_wxN = 0, g_wxFirst = 0, g_wxLastT = 0;
static void wxCollect(const WxRec& r, void*) { if (!g_wxN) g_wxFirst = r.time; g_wxLastT = r.time; g_wxN++; }
static uint32_t hourOf(uint16_t y, uint8_t mo, uint8_t d, uint8_t h) { DateTime t = { y, mo, d, h, 0, 0 }; return Clock::toSeconds(t); }
static void test_weather_files() {
    g_fs.files.clear();
    Store::rawBegin();
    Store::wxBegin();
    WxRec r;
    CHECK(!Store::wxLast(r) && Store::wxCount() == 0);
    Wx::clear(r, hourOf(2026, 12, 22, 19));
    r.ta = 8; r.flags = 1;
    CHECK(Store::wxAppend(r));
    CHECK(!Store::wxAppend(r));                                // 같은 시각
    r.time += 3600;
    CHECK(Store::wxAppend(r) && Store::wxCount() == 2);
    CHECK(g_fs.files.count("/w202612.bin") && g_fs.files["/w202612.bin"].size() == 64);
    Store::wxBegin();                                          // 다시 켬
    WxRec l;
    CHECK(Store::wxLast(l) && l.time == r.time && l.ta == 8 && Store::wxCount() == 2);
    r.time -= 7200;
    CHECK(!Store::wxAppend(r));                                // 앞선 시각
    // 13달을 하루 한 건씩: 가장 오래된 달이 지워진다
    for (uint8_t k = 1; k <= 13; k++) {
        uint16_t y = (uint16_t)(2026 + (11 + k) / 12);
        uint8_t mo = (uint8_t)((11 + k) % 12 + 1);
        Wx::clear(r, hourOf(y, mo, 1, 0));
        CHECK(Store::wxAppend(r));
    }
    CHECK(!g_fs.files.count("/w202612.bin") && !g_fs.files.count("/w202701.bin"));
    CHECK(g_fs.files.count("/w202702.bin") && g_fs.files.count("/w202801.bin"));
    CHECK(Store::wxCount() == 12);
    g_wxN = 0;
    Store::wxEach(0, 0xFFFFFFFF, wxCollect, nullptr);
    CHECK(g_wxN == 12 && g_wxFirst == hourOf(2027, 2, 1, 0) && g_wxLastT == hourOf(2028, 1, 1, 0));
    g_wxN = 0;
    Store::wxEach(hourOf(2027, 6, 1, 0), hourOf(2027, 8, 1, 0), wxCollect, nullptr);
    CHECK(g_wxN == 3);
    Store::wxBegin();
    CHECK(Store::wxCount() == 12);
}

int main() {
    RUN(test_error_log_migrate);
    RUN(test_order_and_old_files);
    RUN(test_log_files);
    RUN(test_wrap_deletes_oldest_file);
    RUN(test_weather_files);
    return finish();
}
