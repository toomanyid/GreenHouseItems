#pragma once
#include <stddef.h>
#include <functional>
struct NetworkClient;
struct UpdateClass {
    void onProgress(std::function<void(size_t, size_t)>) {}
    bool begin(size_t) { return false; }
    size_t writeStream(NetworkClient&) { return 0; }
    size_t write(uint8_t*, size_t n) { return n; }
    bool end(bool = false) { return false; }
    const char* errorString() { return ""; }
    void abort() {}
};
static UpdateClass Update;
