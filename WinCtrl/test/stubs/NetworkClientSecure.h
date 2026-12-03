#pragma once
#include <WiFi.h>
struct NetworkClient { int read() { return -1; } };
struct NetworkClientSecure : NetworkClient { void setCACert(const char*) {} };
