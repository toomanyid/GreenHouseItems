#include <Arduino.h>
#include <Preferences.h>
#include <LittleFS.h>
#include "Store.h"
#include "Settings.h"
#include "Clock.h"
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

// ---------------- 온도제어 30초 기록 ----------------
static bool     s_fsOk = false;
static uint32_t s_first = 0, s_last = 0;          // 남아 있는 파일 번호 (s_first ~ s_last)
static uint32_t s_lastN = 0;                       // 마지막 파일의 건수
static TempRec  s_pend[RAW_BATCH];
static uint8_t  s_pendN = 0;
static const char* RAW_IDX = "/m.idx";

static void chunkName(uint32_t k, char* out) { snprintf(out, 16, "/m%lu.bin", (unsigned long)k); }

static bool saveRange(const char* name, uint32_t first, uint32_t last) {
    File x = LittleFS.open(name, "w");
    if (!x) return false;
    uint32_t v[2] = { first, last };
    bool ok = x.write((const uint8_t*)v, sizeof(v)) == sizeof(v);
    x.close();
    return ok;
}

static bool saveIdx() { return saveRange(RAW_IDX, s_first, s_last); }

static bool loadRange(const char* name, uint32_t maxFiles, uint32_t& first, uint32_t& last) {
    File f = LittleFS.open(name, "r");
    if (!f) return false;
    uint32_t v[2];
    bool ok = f.read((uint8_t*)v, sizeof(v)) == sizeof(v) && v[0] <= v[1] && v[1] - v[0] < maxFiles;
    f.close();
    if (ok) { first = v[0]; last = v[1]; }
    return ok;
}

// 옛 모양의 기록 파일들을 지운다 (번호 목록 idx, 이름 모양 fmt). 목록이 없으면(아직 한 파일) 0번만
static void removeOld(const char* idx, const char* prefix, const char* what) {
    uint32_t a = 0, b = 0;
    loadRange(idx, 1000, a, b);
    bool any = false;
    for (uint32_t k = a; k <= b; k++) {
        char nm[16];
        snprintf(nm, sizeof(nm), "/%s%lu.bin", prefix, (unsigned long)k);
        if (LittleFS.exists(nm)) { LittleFS.remove(nm); any = true; }
    }
    if (LittleFS.exists(idx)) LittleFS.remove(idx);
    if (any) Serial.printf("[raw] old %s records removed\n", what);
}

bool rawBegin() {
    s_fsOk = LittleFS.begin(true);          // 처음이면 포맷
    if (!s_fsOk) { Serial.println("[raw] flash FS mount FAILED: records not saved"); return false; }
    // 옛 기록 (10분 요약 2026-11-28 ~ 12-03)
    if (LittleFS.exists("/st.bin")) LittleFS.remove("/st.bin");
    if (LittleFS.exists("/st.idx")) LittleFS.remove("/st.idx");
    removeOld("/raw.idx", "r", "30 s");            // 2026-12-03 ~ 12-04
    removeOld("/t.idx", "t", "10 s");              // 2026-12-04 ~ 12-12
    s_first = s_last = 0; s_lastN = 0;
    loadRange(RAW_IDX, RAW_CHUNKS, s_first, s_last);
    char nm[16];
    chunkName(s_last, nm);
    File c = LittleFS.open(nm, "r");
    if (c) { s_lastN = (uint32_t)(c.size() / sizeof(TempRec)); c.close(); }
    Serial.printf("[raw] flash records %lu (cap %lu = %lu days, 30 s each), FS used %lu/%lu bytes\n",
                  (unsigned long)rawCount(), (unsigned long)RAW_CAP, (unsigned long)(RAW_CAP / (RAW_PER_HOUR * 24)),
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

// ---------------- 동작 로그 (2026-12-12) ----------------
static uint32_t s_lf = 0, s_ll = 0;                // 남아 있는 파일 번호
static uint32_t s_lBytes = 0;                      // 마지막 파일의 크기
static const char* LOG_IDX = "/l.idx";

static void logName(uint32_t k, char* out) { snprintf(out, 16, "/l%lu.txt", (unsigned long)k); }

bool logBegin() {
    s_lf = s_ll = 0;
    s_lBytes = 0;
    if (!s_fsOk) return false;
    loadRange(LOG_IDX, LOG_CHUNKS, s_lf, s_ll);
    char nm[16];
    logName(s_ll, nm);
    File f = LittleFS.open(nm, "r");
    if (f) { s_lBytes = (uint32_t)f.size(); f.close(); }
    Serial.printf("[log] action log %lu bytes in %lu files (max %lu)\n", (unsigned long)logBytes(),
                  (unsigned long)(s_ll - s_lf + 1), (unsigned long)LOG_CHUNKS);
    return true;
}

bool logAppend(const char* s, size_t n) {
    if (!s_fsOk) return false;
    if (n == 0) return true;
    char nm[16];
    if (s_lBytes && s_lBytes + n > LOG_CHUNK) {
        s_ll++;
        s_lBytes = 0;
        logName(s_ll, nm);
        if (LittleFS.exists(nm)) LittleFS.remove(nm);     // 목록을 못 쓴 채 꺼졌던 흔적
        if (s_ll - s_lf >= LOG_CHUNKS) {
            logName(s_lf, nm);
            LittleFS.remove(nm);
            s_lf++;
        }
        if (!saveRange(LOG_IDX, s_lf, s_ll)) return false;
    }
    logName(s_ll, nm);
    File f = LittleFS.open(nm, "a");
    if (!f) return false;
    size_t w = f.write((const uint8_t*)s, n);
    f.close();
    s_lBytes += (uint32_t)w;
    return w == n;
}

uint32_t logBytes() { return (s_ll - s_lf) * LOG_CHUNK + s_lBytes; }

static bool dated(const char* l) { return l[0] >= '0' && l[0] <= '9'; }

void logEach(const char* from, const char* until, void (*fn)(const char* line, size_t n, void*), void* ctx) {
    if (!s_fsOk) return;
    size_t nf = strlen(from), nu = strlen(until);
    char nm[16];
    // 시작할 파일: 뒤에서부터 첫 줄이 from보다 앞선 파일을 찾는다 (전부 읽지 않게)
    uint32_t k = s_ll;
    while (nf && k > s_lf) {
        char head[24] = {};
        logName(k, nm);
        File f = LittleFS.open(nm, "r");
        if (f) { f.read((uint8_t*)head, sizeof(head) - 1); f.close(); }
        if (dated(head) && strncmp(head, from, nf) < 0) break;
        k--;
    }
    if (!nf) k = s_lf;
    bool on = nf == 0;
    static char line[LOG_LINE];
    static uint8_t buf[512];
    for (; k <= s_ll; k++) {
        logName(k, nm);
        File f = LittleFS.open(nm, "r");
        if (!f) continue;
        size_t len = 0, r;
        while ((r = f.read(buf, sizeof(buf))) > 0) {
            for (size_t i = 0; i < r; i++) {
                if (buf[i] != '\n') { if (len < sizeof(line) - 2) line[len++] = (char)buf[i]; continue; }
                line[len++] = '\n';
                line[len] = 0;
                if (dated(line)) on = (!nf || strncmp(line, from, nf) >= 0) && (!nu || strncmp(line, until, nu) <= 0);
                if (on) fn(line, len, ctx);
                len = 0;
            }
        }
        f.close();
    }
}

// ---------------- 기상 기록 (2026-12-22) ----------------
static WxRec    s_wxLast = {};
static bool     s_wxHave = false;
static uint32_t s_wxCount = 0;

static uint32_t monthKey(uint32_t t) { DateTime d = Clock::fromSeconds(t); return (uint32_t)d.year * 12 + (d.month - 1); }
static void wxName(uint32_t key, char* out) { snprintf(out, 16, "/w%04lu%02lu.bin", (unsigned long)(key / 12), (unsigned long)(key % 12 + 1)); }
static uint32_t s_wxFirst = 0, s_wxEnd = 0;          // 남아 있는 달 (s_wxFirst ~ s_wxEnd, 0이면 없음)
static const char* WX_IDX = "/w.idx";

bool wxBegin() {
    s_wxHave = false; s_wxCount = 0; s_wxFirst = s_wxEnd = 0;
    if (!s_fsOk) return false;
    uint32_t a = 0, b = 0;
    if (loadRange(WX_IDX, WX_MONTHS + 1, a, b) && a >= 2024u * 12) {
        s_wxFirst = a; s_wxEnd = b;
        for (uint32_t k = a; k <= b; k++) {
            char nm[16];
            wxName(k, nm);
            File f = LittleFS.open(nm, "r");
            if (!f) continue;
            uint32_t n = (uint32_t)(f.size() / sizeof(WxRec));
            s_wxCount += n;
            if (n && f.seek((n - 1) * sizeof(WxRec)) && f.read((uint8_t*)&s_wxLast, sizeof(WxRec)) == sizeof(WxRec)) s_wxHave = true;
            f.close();
        }
    }
    Serial.printf("[wx] weather records %lu\n", (unsigned long)s_wxCount);
    return true;
}

bool wxAppend(const WxRec& r) {
    if (!s_fsOk) return false;
    if (s_wxHave && r.time <= s_wxLast.time) return false;
    uint32_t key = monthKey(r.time);
    char nm[16];
    wxName(key, nm);
    if (key != s_wxEnd) {                              // 새 달: 12달보다 오래된 파일을 지운다
        if (!s_wxFirst) s_wxFirst = key;
        while (key - s_wxFirst >= WX_MONTHS) {
            char old[16];
            wxName(s_wxFirst, old);
            File f = LittleFS.open(old, "r");
            if (f) { uint32_t n = (uint32_t)(f.size() / sizeof(WxRec)); s_wxCount = s_wxCount > n ? s_wxCount - n : 0; f.close(); }
            LittleFS.remove(old);
            s_wxFirst++;
        }
        s_wxEnd = key;
        if (!saveRange(WX_IDX, s_wxFirst, s_wxEnd)) return false;
    }
    File f = LittleFS.open(nm, "a");
    if (!f) return false;
    bool ok = f.write((const uint8_t*)&r, sizeof(r)) == sizeof(r);
    f.close();
    if (ok) { s_wxLast = r; s_wxHave = true; s_wxCount++; }
    return ok;
}

bool wxLast(WxRec& r) { if (s_wxHave) r = s_wxLast; return s_wxHave; }
uint32_t wxCount() { return s_wxCount; }

void wxEach(uint32_t from, uint32_t until, void (*fn)(const WxRec&, void*), void* ctx) {
    if (!s_fsOk || !s_wxHave) return;
    uint32_t k0 = monthKey(from), k1 = monthKey(until);
    if (k0 < s_wxFirst) k0 = s_wxFirst;
    if (k1 > s_wxEnd) k1 = s_wxEnd;
    for (uint32_t k = k0; k <= k1; k++) {
        char nm[16];
        wxName(k, nm);
        File f = LittleFS.open(nm, "r");
        if (!f) continue;
        WxRec r;
        while (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r))
            if (r.time >= from && r.time <= until) fn(r, ctx);
        f.close();
    }
}

}  // namespace Store
