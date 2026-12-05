#pragma once
#include <NetworkClientSecure.h>
struct HTTPClient {
    void setTimeout(uint32_t) {}
    void setConnectTimeout(int32_t) {}
    bool begin(NetworkClient&, const String&) { return false; }
    int GET() { return -1; }
    void addHeader(const String&, const String&) {}
    int POST(uint8_t*, size_t) { return -1; }
    String getString() { return String(); }
    int getSize() { return -1; }
    NetworkClient* getStreamPtr() { return nullptr; }
    void end() {}
};
