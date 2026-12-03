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

TgAct decide(const TgMsg& m, int64_t owner, uint32_t maxSize) {
    if (m.chat == 0) return TgAct::IGNORE;
    if (owner == 0) return TgAct::TELL_ID;
    if (m.chat != owner) return TgAct::IGNORE;
    if (m.hasFile) {
        if (!endsWithBin(m.fileName) || m.fileSize < MIN_FW) return TgAct::BAD_FILE;
        if (m.fileSize > maxSize) return TgAct::TOO_BIG;
        return TgAct::OTA;
    }
    if (strncmp(m.text, "/status", 7) == 0) return TgAct::STATUS;
    return TgAct::HELP;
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
