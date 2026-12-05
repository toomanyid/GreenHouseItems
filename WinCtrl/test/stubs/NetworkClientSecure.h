#pragma once
#include <WiFi.h>
struct NetworkClient {
    int read() { return -1; }
    int read(uint8_t*, size_t) { return -1; }
    int available() { return 0; }
    int connect(const char*, uint16_t) { return 0; }
    size_t write(const uint8_t*, size_t n) { return n; }
    uint8_t connected() { return 0; }
    void stop() {}
};
struct NetworkClientSecure : NetworkClient {
    void setCACert(const char*) {}
    int lastError(char* b, size_t n) { if (n) b[0] = 0; return 0; }
};
