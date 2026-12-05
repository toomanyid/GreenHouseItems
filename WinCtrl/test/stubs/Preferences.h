#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <map>
#include <string>
// 바이트와 UChar는 메모리에 기억한다 (에러 기록 옮기기 시험, 2026-12-05)
inline std::map<std::string, std::string>& prefsMem() { static std::map<std::string, std::string> m; return m; }
struct Preferences {
    bool begin(const char*, bool) { return true; }
    size_t getBytesLength(const char* k) { auto i = prefsMem().find(k); return i == prefsMem().end() ? 0 : i->second.size(); }
    size_t getBytes(const char* k, void* b, size_t n) {
        auto i = prefsMem().find(k);
        if (i == prefsMem().end() || i->second.size() > n) return 0;
        memcpy(b, i->second.data(), i->second.size());
        return i->second.size();
    }
    size_t putBytes(const char* k, const void* b, size_t n) { prefsMem()[k].assign((const char*)b, n); return n; }
    uint8_t getUChar(const char* k, uint8_t d) { auto i = prefsMem().find(k); return i == prefsMem().end() ? d : (uint8_t)i->second[0]; }
    size_t putUChar(const char* k, uint8_t v) { prefsMem()[k].assign(1, (char)v); return 1; }
    uint16_t getUShort(const char*, uint16_t d) { return d; }
    size_t putUShort(const char*, uint16_t) { return 2; }
    bool isKey(const char*) { return false; }
    size_t getString(const char*, char*, size_t) { return 0; }
    size_t putString(const char*, const char* v) { return strlen(v); }
    int64_t getLong64(const char*, int64_t d) { return d; }
    size_t putLong64(const char*, int64_t) { return 8; }
};
