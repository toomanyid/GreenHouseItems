#include "io_NetRules.h"
#include "io_Json.h"
#include <string.h>
#include <ctype.h>

namespace NetRules {

static bool endsWithBin(const char* s) {
    size_t n = strlen(s);
    if (n < 4) return false;
    const char* e = s + n - 4;
    return e[0] == '.' && tolower((unsigned char)e[1]) == 'b' && tolower((unsigned char)e[2]) == 'i'
        && tolower((unsigned char)e[3]) == 'n';
}

static bool startsWithNoCase(const char* s, const char* pre) {
    for (; *pre; s++, pre++)
        if (tolower((unsigned char)*s) != tolower((unsigned char)*pre)) return false;
    return true;
}

TgAct decide(const TgMsg& m, int64_t owner, uint32_t maxSize) {
    if (m.chat == 0) return TgAct::IGNORE;
    if (owner == 0) return TgAct::TELL_ID;
    if (m.chat != owner) return TgAct::IGNORE;
    if (m.hasFile) {
        if (!endsWithBin(m.fileName) || m.fileSize < MIN_FW) return TgAct::BAD_FILE;
        if (!startsWithNoCase(m.fileName, FW_PREFIX)) return TgAct::WRONG_FW;
        if (m.fileSize > maxSize) return TgAct::TOO_BIG;
        return TgAct::OTA;
    }
    char line[sizeof(m.text)];
    toCommand(m.text, line, sizeof(line));
    char w[8] = {};
    size_t k = 0;
    while (line[k] && line[k] != ' ' && k < sizeof(w) - 1) { w[k] = line[k]; k++; }
    bool args = line[k] != 0;
    const char* a = line + k;
    while (*a == ' ') a++;
    bool ask = strcmp(a, "?") == 0;                   // 쓰는 법 (2026-12-15)
    if (strcmp(w, "?") == 0 || strcmp(w, "help") == 0) return TgAct::HELP;
    if (strcmp(w, "status") == 0) return ask ? TgAct::COMMAND : TgAct::STATUS;
    if (strcmp(w, "time") == 0 || strcmp(w, "raw") == 0 || strcmp(w, "log") == 0 || strcmp(w, "err") == 0
        || strcmp(w, "set") == 0 || strcmp(w, "mode") == 0 || strcmp(w, "wx") == 0) return TgAct::COMMAND;
    if (strcmp(w, "wifi") == 0 || strcmp(w, "tg") == 0) return args && !ask ? TgAct::SERIAL_ONLY : TgAct::COMMAND;
    if (strcmp(w, "wps") == 0) return ask ? TgAct::COMMAND : TgAct::SERIAL_ONLY;
    if (w[0] == 'd' && (w[1] == 0 || ((w[1] == '?' || (w[1] >= '1' && w[1] <= '3')) && w[2] == 0))) return TgAct::SERIAL_ONLY;
    return TgAct::HELP;
}

void toCommand(const char* text, char* line, size_t n) {
    if (n == 0) return;
    const char* p = text;
    while (*p == ' ') p++;
    if (*p == '/') p++;
    size_t o = 0;
    bool first = true, skip = false;
    for (; *p && o < n - 1; p++) {
        if (*p == ' ') first = skip = false;
        else if (first && *p == '@') skip = true;
        if (skip) continue;
        line[o++] = first ? (char)tolower((unsigned char)*p) : *p;
    }
    while (o && line[o - 1] == ' ') o--;
    line[o] = 0;
}

bool parseUpdate(const char* body, TgMsg& m) {
    memset(&m, 0, sizeof(m));
    bool ok = false;
    if (!Json::toBool(Json::get(body, "ok"), ok) || !ok) return false;
    const char* u = Json::first(Json::get(body, "result"));
    if (!u || !Json::toInt(Json::get(u, "update_id"), m.updateId)) return false;
    const char* msg = Json::get(u, "message");
    if (!msg) return true;
    Json::toInt(Json::get(msg, "chat.id"), m.chat);
    Json::toStr(Json::get(msg, "text"), m.text, sizeof(m.text));
    const char* doc = Json::get(msg, "document");
    if (doc) {
        int64_t sz = 0;
        m.hasFile = Json::toStr(Json::get(doc, "file_id"), m.fileId, sizeof(m.fileId));
        Json::toStr(Json::get(doc, "file_name"), m.fileName, sizeof(m.fileName));
        if (Json::toInt(Json::get(doc, "file_size"), sz) && sz > 0) m.fileSize = sz > 0xFFFFFFFF ? 0xFFFFFFFFu : (uint32_t)sz;
    }
    return true;
}

bool parseFilePath(const char* body, char* out, size_t n) {
    bool ok = false;
    if (!Json::toBool(Json::get(body, "ok"), ok) || !ok) return false;
    return Json::toStr(Json::get(body, "result.file_path"), out, n) && out[0];
}

bool parseInt(const char* s, int32_t& v) {
    const char* p = s;
    bool neg = *p == '-';
    if (*p == '-' || *p == '+') p++;
    if (!isdigit((unsigned char)*p)) return false;
    int32_t n = 0;
    for (; isdigit((unsigned char)*p); p++) {
        if (n > 100000000) return false;
        n = n * 10 + (*p - '0');
    }
    if (*p) return false;
    v = neg ? -n : n;
    return true;
}

bool parseTenths(const char* s, int32_t& v) {
    const char* p = s;
    bool neg = *p == '-';
    if (*p == '-' || *p == '+') p++;
    if (!isdigit((unsigned char)*p)) return false;
    int32_t n = 0;
    for (; isdigit((unsigned char)*p); p++) {
        if (n > 10000000) return false;
        n = n * 10 + (*p - '0');
    }
    n *= 10;
    if (*p == '.') {
        p++;
        if (!isdigit((unsigned char)*p)) return false;
        n += *p - '0';
        p++;
        while (*p == '0') p++;                       // "20.50"은 되지만 "20.55"는 안 됨
    }
    if (*p) return false;
    v = neg ? -n : n;
    return true;
}

bool parseOnOff(const char* s, int32_t& v) {
    char b[8] = {};
    size_t i = 0;
    for (; s[i] && i < sizeof(b) - 1; i++) b[i] = (char)tolower((unsigned char)s[i]);
    if (s[i]) return false;
    if (!strcmp(b, "on") || !strcmp(b, "1") || !strcmp(s, "켬")) { v = 1; return true; }
    if (!strcmp(b, "off") || !strcmp(b, "0") || !strcmp(s, "끔")) { v = 0; return true; }
    return false;
}

bool urlEncode(const char* in, char* out, size_t n) {
    static const char* H = "0123456789ABCDEF";
    size_t k = 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        bool plain = isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~';
        if (plain) { if (k + 1 >= n) { out[k] = 0; return false; } out[k++] = (char)c; }
        else { if (k + 3 >= n) { out[k] = 0; return false; } out[k++] = '%'; out[k++] = H[c >> 4]; out[k++] = H[c & 15]; }
    }
    out[k] = 0;
    return true;
}

}  // namespace NetRules
