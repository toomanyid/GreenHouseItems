#include <Arduino.h>
#include <Preferences.h>
#include <LittleFS.h>
#include "Store.h"
#include "Settings.h"
#include <string.h>
#include <stdio.h>

static Preferences s_prefs;
static const char* NS = "winctrl";

namespace Store {

void begin() {
    s_prefs.begin(NS, false);
}

bool loadSettings(Settings& s) {
    // 옛 버전은 한 버전씩 옮겨 읽고 바로 다시 저장한다. 읽을 수 없으면 기본값 (스펙 8절, 2026-11-28)
    static uint8_t raw[SETTINGS_RAW_MAX];
    size_t n = s_prefs.getBytesLength("set");
    if (n > 0 && n <= sizeof(raw) && s_prefs.getBytes("set", raw, n) == n) {
        uint16_t ver = 0;
        memcpy(&ver, raw, n >= sizeof(ver) ? sizeof(ver) : 0);
        SettingsRules::LoadResult r = SettingsRules::load(raw, n, s);
        if (r == SettingsRules::LOAD_MIGRATED) saveSettings(s);
        if (r != SettingsRules::LOAD_NONE) {
            Serial.printf("[set] settings v%u%s, MC %s, home sens %s/%s, temp sens %s, notice %s\n",
                          (unsigned)SETTINGS_VERSION, r == SettingsRules::LOAD_MIGRATED ? " (migrated)" : "",
                          s.relayUse ? "USED" : "NONE", s.win[0].homeSensAuto ? "AUTO" : "OFF",
                          s.win[1].homeSensAuto ? "AUTO" : "OFF", s.temp.sensorAuto ? "AUTO" : "OFF",
                          s.basicAcked ? "acked" : "pending");
            if (r == SettingsRules::LOAD_MIGRATED) Serial.printf("[set] migrated from v%u\n", (unsigned)ver);
            return true;
        }
        Serial.printf("[set] stored settings unreadable (v%u, %u bytes): defaults\n", (unsigned)ver, (unsigned)n);
    } else {
        Serial.println("[set] no stored settings: defaults (basic config)");
    }
    SettingsRules::defaults(s);
    return false;
}

bool saveSettings(const Settings& s) {
    return s_prefs.putBytes("set", &s, sizeof(Settings)) == sizeof(Settings);
}

// 옛 에러 기록 모양 (2026-12-05 전, 시각 없음). 얼려 두고 옮긴다
struct ErrorEntryV1 {
    uint8_t  window;
    Cause    cause;
    bool     acked;
    uint16_t bootCount;
    uint32_t uptimeS;
};

void loadErrors(ErrorLog& log) {
    log.clear();
    size_t n = s_prefs.getBytesLength("elog");
    uint8_t cnt = s_prefs.getUChar("ecnt", 0);
    if (n == ErrorLog::rawSize()) {
        if (s_prefs.getBytes("elog", log.raw(), ErrorLog::rawSize()) != ErrorLog::rawSize()) { log.clear(); return; }
        log.setCount(cnt);
        return;
    }
    if (n == sizeof(ErrorEntryV1) * ERROR_LOG_SIZE) {
        ErrorEntryV1 old[ERROR_LOG_SIZE];
        if (s_prefs.getBytes("elog", old, sizeof(old)) != sizeof(old)) return;
        ErrorEntry* e = reinterpret_cast<ErrorEntry*>(log.raw());
        for (uint8_t i = 0; i < ERROR_LOG_SIZE; i++) {
            e[i].window = old[i].window;
            e[i].cause = old[i].cause;
            e[i].acked = old[i].acked;
            e[i].bootCount = old[i].bootCount;
            e[i].uptimeS = old[i].uptimeS;
            e[i].time = 0;                          // 그때 시각은 모른다
        }
        log.setCount(cnt);
    }
}

bool saveErrors(const ErrorLog& log) {
    ErrorLog& l = const_cast<ErrorLog&>(log);
    bool ok = s_prefs.putBytes("elog", l.raw(), ErrorLog::rawSize()) == ErrorLog::rawSize();
    ok = s_prefs.putUChar("ecnt", log.count()) == 1 && ok;
    return ok;
}

uint8_t loadUiItem(uint8_t dflt) {
    return s_prefs.getUChar("uiitem", dflt);
}

bool saveUiItem(uint8_t item) {
    return s_prefs.putUChar("uiitem", item) == 1;
}

void loadBot(char* token, size_t n, int64_t& owner) {
    size_t k = s_prefs.isKey("tgtok") ? s_prefs.getString("tgtok", token, n) : 0;   // 없을 때 읽으면 에러 로그가 난다
    if (k == 0) token[0] = 0;
    owner = s_prefs.getLong64("tgchat", 0);
}

bool saveBot(const char* token, int64_t owner) {
    bool ok = s_prefs.putString("tgtok", token) == strlen(token) || !token[0];
    return s_prefs.putLong64("tgchat", owner) == sizeof(int64_t) && ok;
}

uint16_t bumpBootCount() {
    uint16_t n = (uint16_t)(s_prefs.getUShort("boot", 0) + 1);
    s_prefs.putUShort("boot", n);
    return n;
}

// ---------------- 온도제어 10초 기록 ----------------
static bool     s_fsOk = false;
static uint32_t s_first = 0, s_last = 0;          // 남아 있는 파일 번호 (s_first ~ s_last)
static uint32_t s_lastN = 0;                       // 마지막 파일의 건수
static TempRec  s_pend[RAW_BATCH];
static uint8_t  s_pendN = 0;
static const char* RAW_IDX = "/t.idx";

static void chunkName(uint32_t k, char* out) { snprintf(out, 16, "/t%lu.bin", (unsigned long)k); }

static bool saveIdx() {
    File x = LittleFS.open(RAW_IDX, "w");
    if (!x) return false;
    uint32_t v[2] = { s_first, s_last };
    bool ok = x.write((const uint8_t*)v, sizeof(v)) == sizeof(v);
    x.close();
    return ok;
}

bool rawBegin() {
    s_fsOk = LittleFS.begin(true);          // 처음이면 포맷
    if (!s_fsOk) { Serial.println("[raw] flash FS mount FAILED: records not saved"); return false; }
    // 옛 기록 (10분 요약 2026-11-28 ~ 12-03)
    if (LittleFS.exists("/st.bin")) LittleFS.remove("/st.bin");
    if (LittleFS.exists("/st.idx")) LittleFS.remove("/st.idx");
    // 옛 30초 원본 (2026-12-03 ~ 12-04): /r<k>.bin, /raw.idx
    File o = LittleFS.open("/raw.idx", "r");
    if (o) {
        uint32_t v[2];
        bool ok = o.read((uint8_t*)v, sizeof(v)) == sizeof(v) && v[0] <= v[1] && v[1] - v[0] < 1000;
        o.close();
        if (ok) for (uint32_t k = v[0]; k <= v[1]; k++) {
            char nm[16];
            snprintf(nm, sizeof(nm), "/r%lu.bin", (unsigned long)k);
            if (LittleFS.exists(nm)) LittleFS.remove(nm);
        }
        LittleFS.remove("/raw.idx");
        Serial.println("[raw] old 30 s records removed");
    }
    s_first = s_last = 0; s_lastN = 0;
    File f = LittleFS.open(RAW_IDX, "r");
    if (f) {
        uint32_t v[2];
        if (f.read((uint8_t*)v, sizeof(v)) == sizeof(v) && v[0] <= v[1] && v[1] - v[0] < RAW_CHUNKS) { s_first = v[0]; s_last = v[1]; }
        f.close();
    }
    char nm[16];
    chunkName(s_last, nm);
    File c = LittleFS.open(nm, "r");
    if (c) { s_lastN = (uint32_t)(c.size() / sizeof(TempRec)); c.close(); }
    Serial.printf("[raw] flash records %lu (cap %lu = %lu days, 10 s each), FS used %lu/%lu bytes\n",
                  (unsigned long)rawCount(), (unsigned long)RAW_CAP, (unsigned long)(RAW_CAP / 8640),
                  (unsigned long)LittleFS.usedBytes(), (unsigned long)LittleFS.totalBytes());
    return true;
}

void rawAppend(const TempRec& r) {
    s_pend[s_pendN++] = r;
    if (s_pendN >= RAW_BATCH && !rawFlush()) s_pendN = 0;   // 못 쓰면 버리고 다시 모은다
}

bool rawFlush() {
    if (s_pendN == 0) return true;
    if (!s_fsOk) { s_pendN = 0; return false; }
    uint8_t i = 0;
    bool ok = true;
    while (i < s_pendN && ok) {
        if (s_lastN >= RAW_CHUNK) {                       // 새 파일, 넘치면 가장 오래된 파일을 지운다
            s_last++; s_lastN = 0;
            if (s_last - s_first >= RAW_CHUNKS) {
                char old[16];
                chunkName(s_first, old);
                LittleFS.remove(old);
                s_first++;
            }
            ok = saveIdx();
        }
        char nm[16];
        chunkName(s_last, nm);
        File f = LittleFS.open(nm, "a");
        if (!f) return false;
        uint32_t room = RAW_CHUNK - s_lastN, k = s_pendN - i;
        if (k > room) k = room;
        size_t bytes = k * sizeof(TempRec);
        ok = ok && f.write((const uint8_t*)&s_pend[i], bytes) == bytes;
        f.close();
        if (ok) { s_lastN += k; i = (uint8_t)(i + k); }
    }
    if (!ok) return false;
    s_pendN = 0;
    return true;
}

uint32_t rawCount() { return (s_last - s_first) * RAW_CHUNK + s_lastN + s_pendN; }

void rawEach(uint32_t n, void (*fn)(const TempRec&, void*), void* ctx) {
    if (n > rawCount()) n = rawCount();
    uint32_t fromFlash = n > s_pendN ? n - s_pendN : 0;
    if (fromFlash && s_fsOk) {
        uint32_t skip = (s_last - s_first) * RAW_CHUNK + s_lastN - fromFlash;   // 앞에서 건너뛸 건수
        for (uint32_t k = s_first + skip / RAW_CHUNK; k <= s_last; k++) {
            char nm[16];
            chunkName(k, nm);
            File f = LittleFS.open(nm, "r");
            if (!f) continue;
            uint32_t from = k == s_first + skip / RAW_CHUNK ? skip % RAW_CHUNK : 0;
            TempRec r;
            if (from == 0 || f.seek(from * sizeof(TempRec)))
                while (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r)) fn(r, ctx);
            f.close();
        }
    }
    for (uint8_t i = (uint8_t)(n < s_pendN ? s_pendN - n : 0); i < s_pendN; i++) fn(s_pend[i], ctx);
}

}  // namespace Store
