#pragma once
// 문법 확인용 가짜 WiFi (2026-12-03)
#include <Arduino.h>
#include <esp_wifi.h>
typedef enum { WL_IDLE_STATUS = 0, WL_CONNECTED = 3, WL_DISCONNECTED = 6 } wl_status_t;
typedef enum { WIFI_OFF = 0, WIFI_STA = 1 } wifi_mode_t;
typedef enum {
    ARDUINO_EVENT_WIFI_STA_GOT_IP, ARDUINO_EVENT_WPS_ER_SUCCESS, ARDUINO_EVENT_WPS_ER_FAILED,
    ARDUINO_EVENT_WPS_ER_TIMEOUT, ARDUINO_EVENT_WPS_ER_PBC_OVERLAP
} arduino_event_id_t;
typedef arduino_event_id_t WiFiEvent_t;
typedef struct { int x; } arduino_event_info_t;
typedef void (*WiFiEventFuncCb)(WiFiEvent_t, arduino_event_info_t);
struct String {
    String(const char* = "") {}
    String operator+(const char*) const { return *this; }
    String operator+(const String&) const { return *this; }
    String& operator+=(const char*) { return *this; }
    const char* c_str() const { return ""; }
};
inline String operator+(const char*, const String& s) { return s; }
struct IPAddress { String toString() const { return String(); } };
struct WiFiClass {
    int onEvent(WiFiEventFuncCb, arduino_event_id_t = ARDUINO_EVENT_WIFI_STA_GOT_IP) { return 0; }
    void persistent(bool) {}
    bool mode(wifi_mode_t) { return true; }
    bool setAutoReconnect(bool) { return true; }
    bool setHostname(const char*) { return true; }
    wl_status_t begin(const char* = nullptr, const char* = nullptr) { return WL_DISCONNECTED; }
    bool reconnect() { return true; }
    bool setSleep(bool) { return true; }
    bool disconnect(bool = false, bool = false) { return true; }
    wl_status_t status() { return WL_DISCONNECTED; }
    IPAddress localIP() { return IPAddress(); }
    int8_t RSSI() { return 0; }
};
static WiFiClass WiFi;
