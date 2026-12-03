#pragma once
// PC 시험용 메모리 LittleFS (test/stubs의 것보다 먼저 잡힌다). 파일 내용을 메모리에 둔다
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

struct FakeFs {
    std::map<std::string, std::vector<uint8_t>> files;
    unsigned writes = 0;            // write 호출에서 쓴 바이트 합
    unsigned maxWriteAt = 0;        // 가장 뒤가 아닌 곳에 쓴 적 (LittleFS에서 비싼 쓰기)
};
inline FakeFs& fakeFs() { static FakeFs f; return f; }   // 시험 파일과 Store.cpp가 같은 것을 본다
#define g_fs fakeFs()

struct File {
    std::vector<uint8_t>* d = nullptr;
    size_t pos = 0;
    explicit operator bool() const { return d != nullptr; }
    size_t read(uint8_t* b, size_t n) {
        if (!d || pos >= d->size()) return 0;
        if (n > d->size() - pos) n = d->size() - pos;
        memcpy(b, d->data() + pos, n); pos += n; return n;
    }
    size_t write(const uint8_t* b, size_t n) {
        if (!d) return 0;
        if (pos < d->size()) g_fs.maxWriteAt++;
        if (d->size() < pos + n) d->resize(pos + n);
        memcpy(d->data() + pos, b, n); pos += n; g_fs.writes += (unsigned)n; return n;
    }
    bool   seek(uint32_t p) { if (!d || p > d->size()) return false; pos = p; return true; }
    size_t size() { return d ? d->size() : 0; }
    void   close() { d = nullptr; }
};
struct LittleFSFS {
    bool begin(bool = false) { return true; }
    File open(const char* n, const char* m = "r") {
        File f;
        auto it = g_fs.files.find(n);
        if (m[0] == 'r') { if (it == g_fs.files.end()) return f; f.d = &it->second; if (m[1] != '+') return f; return f; }
        f.d = &g_fs.files[n];
        if (m[0] == 'w') f.d->clear();
        if (m[0] == 'a') f.pos = f.d->size();
        return f;
    }
    bool   exists(const char* n) { return g_fs.files.count(n) > 0; }
    bool   remove(const char* n) { return g_fs.files.erase(n) > 0; }
    size_t totalBytes() { return 3538944; }
    size_t usedBytes() { size_t s = 0; for (auto& f : g_fs.files) s += f.second.size(); return s; }
};
static LittleFSFS LittleFS;
