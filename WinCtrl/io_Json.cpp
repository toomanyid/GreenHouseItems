#include "io_Json.h"
#include <string.h>

namespace Json {

static const char* ws(const char* p) {
    while (p && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
    return p;
}

static const char* skipStr(const char* p) {          // p는 '"'
    for (p++; *p; p++) {
        if (*p == '\\') { if (!*++p) return nullptr; }
        else if (*p == '"') return p + 1;
    }
    return nullptr;
}

const char* skip(const char* p) {
    p = ws(p);
    if (!p || !*p) return nullptr;
    if (*p == '"') return skipStr(p);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        p = ws(p + 1);
        if (*p == close) return p + 1;
        while (p && *p) {
            if (close == '}') {
                if (*p != '"') return nullptr;
                p = ws(skipStr(p));
                if (!p || *p != ':') return nullptr;
                p++;
            }
            p = ws(skip(p));
            if (!p) return nullptr;
            if (*p == ',') { p = ws(p + 1); continue; }
            if (*p == close) return p + 1;
            return nullptr;
        }
        return nullptr;
    }
    // 숫자, true, false, null
    const char* s = p;
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    return p > s ? p : nullptr;
}

// 객체 안에서 키 하나 (len 글자)
static const char* key(const char* obj, const char* k, size_t len) {
    const char* p = ws(obj);
    if (!p || *p != '{') return nullptr;
    p = ws(p + 1);
    while (p && *p == '"') {
        const char* ks = p + 1;
        const char* ke = skipStr(p);
        if (!ke) return nullptr;
        p = ws(ke);
        if (*p != ':') return nullptr;
        const char* v = ws(p + 1);
        if ((size_t)(ke - 1 - ks) == len && strncmp(ks, k, len) == 0) return v;
        p = ws(skip(v));
        if (!p) return nullptr;
        if (*p == ',') p = ws(p + 1);
        else return nullptr;
    }
    return nullptr;
}

const char* get(const char* obj, const char* path) {
    const char* v = obj;
    while (v && *path) {
        const char* dot = strchr(path, '.');
        size_t len = dot ? (size_t)(dot - path) : strlen(path);
        v = key(v, path, len);
        path += len + (dot ? 1 : 0);
    }
    return v;
}

const char* first(const char* arr) {
    const char* p = ws(arr);
    if (!p || *p != '[') return nullptr;
    p = ws(p + 1);
    return *p == ']' || !*p ? nullptr : p;
}

const char* next(const char* item) {
    const char* p = ws(skip(item));
    if (!p || *p != ',') return nullptr;
    return ws(p + 1);
}

bool toInt(const char* v, int64_t& out) {
    v = ws(v);
    if (!v) return false;
    bool neg = *v == '-';
    if (neg) v++;
    if (*v < '0' || *v > '9') return false;
    int64_t r = 0;
    while (*v >= '0' && *v <= '9') r = r * 10 + (*v++ - '0');
    out = neg ? -r : r;
    return true;
}

bool toBool(const char* v, bool& out) {
    v = ws(v);
    if (v && strncmp(v, "true", 4) == 0) { out = true; return true; }
    if (v && strncmp(v, "false", 5) == 0) { out = false; return true; }
    return false;
}

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool toStr(const char* v, char* out, size_t n) {
    v = ws(v);
    if (!v || *v != '"' || n == 0) return false;
    size_t k = 0;
    bool fit = true;
    auto put = [&](char c) { if (k + 1 < n) out[k++] = c; else fit = false; };
    for (v++; *v && *v != '"'; v++) {
        if (*v != '\\') { put(*v); continue; }
        v++;
        switch (*v) {
        case 'n': put('\n'); break;
        case 't': put('\t'); break;
        case 'r': put('\r'); break;
        case 'b': put('\b'); break;
        case 'f': put('\f'); break;
        case 'u': {
            uint32_t c = 0;
            for (int i = 1; i <= 4; i++) { int h = hex(v[i]); if (h < 0) { out[k] = 0; return false; } c = c * 16 + (uint32_t)h; }
            v += 4;
            if (c >= 0xD800 && c <= 0xDBFF && v[1] == '\\' && v[2] == 'u') {   // 짝을 이룬 UTF-16
                uint32_t lo = 0;
                for (int i = 3; i <= 6; i++) { int h = hex(v[i]); if (h < 0) { lo = 0; break; } lo = lo * 16 + (uint32_t)h; }
                if (lo >= 0xDC00 && lo <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); v += 6; }
            }
            if (c < 0x80) put((char)c);
            else if (c < 0x800) { put((char)(0xC0 | (c >> 6))); put((char)(0x80 | (c & 0x3F))); }
            else if (c < 0x10000) { put((char)(0xE0 | (c >> 12))); put((char)(0x80 | ((c >> 6) & 0x3F))); put((char)(0x80 | (c & 0x3F))); }
            else { put((char)(0xF0 | (c >> 18))); put((char)(0x80 | ((c >> 12) & 0x3F))); put((char)(0x80 | ((c >> 6) & 0x3F))); put((char)(0x80 | (c & 0x3F))); }
            break;
        }
        default: put(*v); break;           // \" \\ \/
        }
        if (!*v) break;
    }
    out[k] = 0;
    return fit && *v == '"';
}

}  // namespace Json
