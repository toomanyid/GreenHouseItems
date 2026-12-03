// 30초 원본의 플래시 저장 (Store::raw*) PC 시험: 메모리 LittleFS로 (2026-12-03)
#include "../minitest.h"
#include "Store.h"
#include <LittleFS.h>

static uint32_t g_seen[200];
static uint32_t g_n = 0;
static void collect(const StatRaw& r, void*) { if (g_n < 200) g_seen[g_n] = r.time; g_n++; }

static void add(uint32_t from, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) { StatRaw r = {}; r.time = from + i; Store::rawAppend(r); }
}

static void test_batch_and_order() {
    g_fs.files.clear();
    g_fs.files["/st.bin"].resize(10);                         // 옛 10분 요약은 지운다
    Store::rawBegin();
    CHECK(!LittleFS.exists("/st.bin"));
    add(0, 19);
    CHECK(Store::rawCount() == 19 && g_fs.writes == 0);       // 20건이 모이기 전에는 쓰지 않는다
    add(19, 1);
    CHECK(Store::rawCount() == 20 && g_fs.writes == 20 * sizeof(StatRaw));
    add(20, 5);
    g_n = 0; Store::rawEach(10, collect, nullptr);            // 최근 10건, 아직 안 쓴 것까지, 오래된 것부터
    CHECK(g_n == 10 && g_seen[0] == 15 && g_seen[9] == 24);
    // 플래시에는 쓴 20건만 있다 (전원이 꺼지면 모아 둔 5건은 잃는다)
    CHECK(g_fs.files["/r0.bin"].size() == 20 * sizeof(StatRaw));
}

static void test_wrap_deletes_oldest_file() {
    g_fs.files.clear();
    g_fs.writes = 0; g_fs.maxWriteAt = 0;
    Store::rawBegin();
    Store::rawFlush();
    uint32_t total = Store::RAW_CAP + Store::RAW_CHUNK * 2 + 100;   // 30일 + 12시간 남짓
    add(1000, total);
    Store::rawFlush();
    CHECK(Store::rawCount() <= Store::RAW_CAP && Store::rawCount() > Store::RAW_CAP - Store::RAW_CHUNK);
    unsigned chunks = 0;
    for (auto& f : g_fs.files) if (f.first[1] == 'r' && f.first != "/raw.idx") chunks++;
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

int main() {
    RUN(test_batch_and_order);
    RUN(test_wrap_deletes_oldest_file);
    return finish();
}
