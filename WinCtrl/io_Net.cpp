#include <Arduino.h>
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <esp_wifi.h>
#include <esp_wps.h>
#include <esp_ota_ops.h>
#include <string.h>
#include "io_Net.h"
#include "io_NetRules.h"
#include "config.h"

using NetRules::TgAct;
using NetRules::TgMsg;

namespace Net {

// Go Daddy Root Certificate Authority - G2 (api.telegram.org의 뿌리, 2037-12-31까지)
// SHA256 45:14:0B:32:47:EB:9C:C8:C5:B4:F0:D7:B5:30:91:F7:32:92:08:9E:6E:5A:63:E2:74:9D:D3:AC:A9:19:8E:DA
static const char* CA_G2 =
"-----BEGIN CERTIFICATE-----\n"
"MIIDxTCCAq2gAwIBAgIBADANBgkqhkiG9w0BAQsFADCBgzELMAkGA1UEBhMCVVMx\n"
"EDAOBgNVBAgTB0FyaXpvbmExEzARBgNVBAcTClNjb3R0c2RhbGUxGjAYBgNVBAoT\n"
"EUdvRGFkZHkuY29tLCBJbmMuMTEwLwYDVQQDEyhHbyBEYWRkeSBSb290IENlcnRp\n"
"ZmljYXRlIEF1dGhvcml0eSAtIEcyMB4XDTA5MDkwMTAwMDAwMFoXDTM3MTIzMTIz\n"
"NTk1OVowgYMxCzAJBgNVBAYTAlVTMRAwDgYDVQQIEwdBcml6b25hMRMwEQYDVQQH\n"
"EwpTY290dHNkYWxlMRowGAYDVQQKExFHb0RhZGR5LmNvbSwgSW5jLjExMC8GA1UE\n"
"AxMoR28gRGFkZHkgUm9vdCBDZXJ0aWZpY2F0ZSBBdXRob3JpdHkgLSBHMjCCASIw\n"
"DQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAL9xYgjx+lk09xvJGKP3gElY6SKD\n"
"E6bFIEMBO4Tx5oVJnyfq9oQbTqC023CYxzIBsQU+B07u9PpPL1kwIuerGVZr4oAH\n"
"/PMWdYA5UXvl+TW2dE6pjYIT5LY/qQOD+qK+ihVqf94Lw7YZFAXK6sOoBJQ7Rnwy\n"
"DfMAZiLIjWltNowRGLfTshxgtDj6AozO091GB94KPutdfMh8+7ArU6SSYmlRJQVh\n"
"GkSBjCypQ5Yj36w6gZoOKcUcqeldHraenjAKOc7xiID7S13MMuyFYkMlNAJWJwGR\n"
"tDtwKj9useiciAF9n9T521NtYJ2/LOdYq7hfRvzOxBsDPAnrSTFcaUaz4EcCAwEA\n"
"AaNCMEAwDwYDVR0TAQH/BAUwAwEB/zAOBgNVHQ8BAf8EBAMCAQYwHQYDVR0OBBYE\n"
"FDqahQcQZyi27/a9BUFuIMGU2g/eMA0GCSqGSIb3DQEBCwUAA4IBAQCZ21151fmX\n"
"WWcDYfF+OwYxdS2hII5PZYe096acvNjpL9DbWu7PdIxztDhC2gV7+AJ1uP2lsdeu\n"
"9tfeE8tTEH6KRtGX+rcuKxGrkLAngPnon1rpN5+r5N9ss4UXnT3ZJE95kTXWXwTr\n"
"gIOrmgIttRD02JDHBHNA7XIloKmf7J6raBKZV8aPEjoJpL1E/QYVN8Gb5DKj7Tjo\n"
"2GTzLH4U/ALqn83/B2gX2yKQOC16jdFU8WnjXzPKej17CuPKf1855eJ1usV2GDPO\n"
"LPAvTK33sefOT6jEm0pUBsV/fdUID+Ic/n4XuKxe9tQWskMJDE32p2u0mYRlynqI\n"
"4uJEvlz36hz1\n"
"-----END CERTIFICATE-----\n";

static const uint32_t POLL_S = 20;               // 텔레그램 롱 폴링
static const uint32_t RECONNECT_MS = 30000;      // 이만큼 끊겨 있으면 다시 연결을 건다

// 화면 태스크와 나누는 값 (s_mx로 지킴)
static SemaphoreHandle_t s_mx = nullptr;
static Info     s_info = {};
static char     s_token[64] = {};
static int64_t  s_owner = 0;
static char     s_status[400] = {};
static bool     s_reqConnect = false, s_reqForget = false, s_reqWps = false;
static char     s_reqSsid[33] = {}, s_reqPass[65] = {};
static volatile bool s_restart = false;
// 네트워크 태스크와 와이파이 이벤트만 쓰는 값
static volatile bool s_wpsActive = false;
static int64_t  s_offset = 0;
static uint32_t s_downSince = 0;
// 업데이트 뒤 다시 켜졌는지 (소프트웨어 재시작에도 남는 메모리)
RTC_NOINIT_ATTR static uint32_t s_otaMark;
static const uint32_t OTA_MARK = 0x07A0D0E1;

struct Lock {                                     // begin 전에는 잠그지 않는다 (아직 태스크가 없음)
    Lock() { if (s_mx) xSemaphoreTake(s_mx, portMAX_DELAY); }
    ~Lock() { if (s_mx) xSemaphoreGive(s_mx); }
};

static void setLast(const char* t) {
    Lock l;
    strncpy(s_info.last, t, sizeof(s_info.last) - 1);
    s_info.last[sizeof(s_info.last) - 1] = 0;
    Serial.printf("[net] %s\n", t);
}

static bool storedSsid(char* out, size_t n) {
    wifi_config_t c = {};
    if (esp_wifi_get_config(WIFI_IF_STA, &c) != ESP_OK || !c.sta.ssid[0]) { out[0] = 0; return false; }
    strncpy(out, (const char*)c.sta.ssid, n - 1);
    out[n - 1] = 0;
    return true;
}

// ---------------- WPS ----------------
static void wpsStart() {
    esp_wps_config_t cfg = {};
    cfg.wps_type = WPS_TYPE_PBC;
    snprintf(cfg.factory_info.manufacturer, sizeof(cfg.factory_info.manufacturer), "WINCTRL");
    snprintf(cfg.factory_info.model_number, sizeof(cfg.factory_info.model_number), "1");
    snprintf(cfg.factory_info.model_name, sizeof(cfg.factory_info.model_name), "WINCTRL");
    snprintf(cfg.factory_info.device_name, sizeof(cfg.factory_info.device_name), "WINCTRL");
    WiFi.disconnect();
    if (esp_wifi_wps_enable(&cfg) != ESP_OK) { setLast("WPS enable FAILED"); return; }
#if ESP_IDF_VERSION_MAJOR >= 6
    esp_err_t e = esp_wifi_wps_start();
#else
    esp_err_t e = esp_wifi_wps_start(0);
#endif
    if (e != ESP_OK) { esp_wifi_wps_disable(); setLast("WPS start FAILED"); return; }
    s_wpsActive = true;
    setLast("WPS: press router");
}

static void onEvent(WiFiEvent_t ev, arduino_event_info_t) {
    switch (ev) {
    case ARDUINO_EVENT_WPS_ER_SUCCESS:
        esp_wifi_wps_disable();
        s_wpsActive = false;
        WiFi.begin();                              // WPS가 받은 이름과 비밀번호로 (ESP32가 기억함)
        Serial.println("[net] WPS OK, connecting");
        break;
    case ARDUINO_EVENT_WPS_ER_FAILED:
    case ARDUINO_EVENT_WPS_ER_TIMEOUT:
    case ARDUINO_EVENT_WPS_ER_PBC_OVERLAP:
        esp_wifi_wps_disable();
        s_wpsActive = false;
        Serial.println("[net] WPS failed or timed out (2 min)");
        WiFi.begin();                              // 전에 기억한 것이 있으면 그것으로
        break;
    default:
        break;
    }
}

// ---------------- 텔레그램 ----------------
static int httpGet(NetworkClientSecure& cli, const String& url, String& body, uint32_t timeoutMs) {
    HTTPClient http;
    http.setTimeout(timeoutMs);
    http.setConnectTimeout(10000);
    if (!http.begin(cli, url)) return -1;
    int code = http.GET();
    if (code > 0) body = http.getString();
    http.end();
    return code;
}

static String api(const char* token, const char* method) {
    return String("https://api.telegram.org/bot") + token + "/" + method;
}

static void send(NetworkClientSecure& cli, const char* token, int64_t chat, const char* text) {
    static char enc[1400];
    NetRules::urlEncode(text, enc, sizeof(enc));
    char id[24];
    snprintf(id, sizeof(id), "%lld", (long long)chat);
    String body;
    int code = httpGet(cli, api(token, "sendMessage") + "?chat_id=" + id + "&text=" + enc, body, 15000);
    if (code != 200) Serial.printf("[net] telegram send failed (%d)\n", code);
}

static void ack(NetworkClientSecure& cli, const char* token, int64_t updateId) {
    // 이 업데이트를 다 받았다고 알린다. 다시 켠 뒤 같은 파일을 또 받지 않게 업데이트 전에 한다
    char q[64];
    snprintf(q, sizeof(q), "?offset=%lld&timeout=0&limit=1", (long long)(updateId + 1));
    String body;
    httpGet(cli, api(token, "getUpdates") + q, body, 15000);
    s_offset = updateId + 1;
}

static bool ota(NetworkClientSecure& cli, const char* token, const TgMsg& m, char* why, size_t wn) {
    String body;
    int code = httpGet(cli, api(token, "getFile") + "?file_id=" + m.fileId, body, 15000);
    char path[128];
    if (code != 200 || !NetRules::parseFilePath(body.c_str(), path, sizeof(path))) {
        snprintf(why, wn, "getFile 실패 (%d)", code);
        return false;
    }
    HTTPClient http;
    http.setTimeout(30000);
    http.setConnectTimeout(10000);
    if (!http.begin(cli, String("https://api.telegram.org/file/bot") + token + "/" + path)) {
        snprintf(why, wn, "다운로드 연결 실패");
        return false;
    }
    code = http.GET();
    int len = http.getSize();
    if (code != 200 || len <= 0) {
        http.end();
        snprintf(why, wn, "다운로드 실패 (%d, %d바이트)", code, len);
        return false;
    }
    { Lock l; s_info.otaRunning = true; s_info.otaPct = 0; }
    Update.onProgress([](size_t done, size_t total) {
        Lock l;
        s_info.otaPct = (uint8_t)(total ? done * 100 / total : 0);
    });
    bool ok = Update.begin((size_t)len);
    size_t wrote = ok ? Update.writeStream(*http.getStreamPtr()) : 0;
    http.end();
    if (ok && wrote == (size_t)len && Update.end(true)) {
        { Lock l; s_info.otaRunning = false; s_info.otaPct = 100; }
        return true;
    }
    snprintf(why, wn, "쓰기 실패 (%u/%d, %s)", (unsigned)wrote, len, Update.errorString());
    Update.abort();
    { Lock l; s_info.otaRunning = false; }
    return false;
}

static void help(NetworkClientSecure& cli, const char* token, int64_t chat) {
    send(cli, token, chat,
         "WinCtrl 봇\n"
         "/status - 지금 상태\n"
         "펌웨어 .bin 파일을 보내면 받아서 바꾸고 다시 켭니다.\n"
         "(PlatformIO: .pio/build/<환경>/firmware.bin)");
}

static void status(NetworkClientSecure& cli, const char* token, int64_t chat) {
    char txt[600];
    Info in = info();
    char st[sizeof(s_status)];
    { Lock l; memcpy(st, s_status, sizeof(st)); }
    uint32_t up = millis() / 1000;
    snprintf(txt, sizeof(txt), "%s\nWi-Fi %s %ddBm %s\n켠 뒤 %lu일 %02lu:%02lu",
             st, in.ssid, in.rssi, in.ip, (unsigned long)(up / 86400), (unsigned long)(up / 3600 % 24),
             (unsigned long)(up / 60 % 60));
    send(cli, token, chat, txt);
}

static void pollBot(NetworkClientSecure& cli, const char* token, int64_t owner) {
    char q[96];
    snprintf(q, sizeof(q), "?timeout=%lu&limit=1&offset=%lld&allowed_updates=%%5B%%22message%%22%%5D",
             (unsigned long)POLL_S, (long long)s_offset);
    String body;
    int code = httpGet(cli, api(token, "getUpdates") + q, body, (POLL_S + 10) * 1000);
    { Lock l; s_info.botOk = code == 200; }
    if (code != 200) {
        Serial.printf("[net] telegram poll failed (%d)%s\n", code, code == 401 ? ": bad token" : "");
        vTaskDelay(pdMS_TO_TICKS(code == 401 ? 60000 : 5000));
        return;
    }
    static TgMsg m;
    if (!NetRules::parseUpdate(body.c_str(), m)) return;
    s_offset = m.updateId + 1;
    TgAct a = NetRules::decide(m, owner, (uint32_t)(esp_ota_get_next_update_partition(nullptr)
                                                     ? esp_ota_get_next_update_partition(nullptr)->size : 0));
    char txt[160];
    switch (a) {
    case TgAct::IGNORE:
        if (m.chat) Serial.printf("[net] telegram from chat %lld ignored (not owner)\n", (long long)m.chat);
        break;
    case TgAct::TELL_ID:
        snprintf(txt, sizeof(txt), "이 채팅의 chat id는 %lld 입니다.\n보드 시리얼에서: tg chat %lld", (long long)m.chat, (long long)m.chat);
        send(cli, token, m.chat, txt);
        Serial.printf("[net] telegram: owner not set, chat %lld asked (tg chat %lld)\n", (long long)m.chat, (long long)m.chat);
        break;
    case TgAct::HELP:   help(cli, token, m.chat); break;
    case TgAct::STATUS: status(cli, token, m.chat); break;
    case TgAct::BAD_FILE:
        send(cli, token, m.chat, "펌웨어(.bin, 64KB 이상)가 아니어서 받지 않았습니다.");
        break;
    case TgAct::TOO_BIG:
        send(cli, token, m.chat, "파일이 펌웨어 칸보다 커서 받지 않았습니다.");
        break;
    case TgAct::OTA: {
        ack(cli, token, m.updateId);
        snprintf(txt, sizeof(txt), "%s (%lu바이트) 받는 중...", m.fileName, (unsigned long)m.fileSize);
        send(cli, token, m.chat, txt);
        setLast("OTA downloading");
        char why[96];
        if (ota(cli, token, m, why, sizeof(why))) {
            s_otaMark = OTA_MARK;
            send(cli, token, m.chat, "펌웨어를 바꿨습니다. 다시 켭니다.");
            setLast("OTA OK, restarting");
            s_restart = true;
        } else {
            snprintf(txt, sizeof(txt), "업데이트 실패: %s\n지금 펌웨어로 계속 돕니다.", why);
            send(cli, token, m.chat, txt);
            setLast("OTA FAILED");
        }
        break;
    }
    }
}

// ---------------- 태스크 ----------------
static void loop(void*) {
    static NetworkClientSecure cli;
    cli.setCACert(CA_G2);
    bool announced = false;
    for (;;) {
        // 화면 태스크의 요청
        bool doConnect, doForget, doWps;
        char ssid[33], pass[65], token[64];
        int64_t owner;
        {
            Lock l;
            doConnect = s_reqConnect; doForget = s_reqForget; doWps = s_reqWps;
            s_reqConnect = s_reqForget = s_reqWps = false;
            memcpy(ssid, s_reqSsid, sizeof(ssid)); memcpy(pass, s_reqPass, sizeof(pass));
            memset(s_reqPass, 0, sizeof(s_reqPass));
            memcpy(token, s_token, sizeof(token)); owner = s_owner;
        }
        if (doForget) { WiFi.disconnect(true, true); setLast("WiFi forgotten"); }
        if (doConnect) { WiFi.begin(ssid, pass); setLast("WiFi connecting"); }
        memset(pass, 0, sizeof(pass));
        if (doWps && !s_wpsActive) wpsStart();

        // 상태
        bool up = WiFi.status() == WL_CONNECTED;
        char cur[33];
        bool have = storedSsid(cur, sizeof(cur));
        {
            Lock l;
            s_info.state = s_wpsActive ? State::WPS : (up ? State::CONNECTED : (have ? State::CONNECTING : State::NOT_SET));
            strncpy(s_info.ssid, have ? cur : "", sizeof(s_info.ssid));
            if (up) snprintf(s_info.ip, sizeof(s_info.ip), "%s", WiFi.localIP().toString().c_str());
            else s_info.ip[0] = 0;
            s_info.rssi = up ? (int8_t)WiFi.RSSI() : 0;
            s_info.botSet = token[0] && owner;
            if (!token[0]) s_info.botOk = false;
        }
        if (!up && have && !s_wpsActive) {
            if (!s_downSince) s_downSince = millis() | 1;
            else if (millis() - s_downSince >= RECONNECT_MS) { WiFi.reconnect(); s_downSince = millis() | 1; }
        } else s_downSince = 0;

        if (up && token[0]) {
            if (!announced && owner) {
                announced = true;
                if (s_otaMark == OTA_MARK) {
                    s_otaMark = 0;
                    char txt[96];
                    snprintf(txt, sizeof(txt), "업데이트 뒤 켜졌습니다: WIN CTRL %02u.%02u, build %s %s",
                             FW_VERSION_MAJOR, FW_VERSION_MINOR, __DATE__, __TIME__);
                    send(cli, token, owner, txt);
                }
            }
            pollBot(cli, token, owner);
        } else {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

void begin(const char* token, int64_t owner) {
    s_mx = xSemaphoreCreateMutex();
    setBot(token, owner);
    WiFi.onEvent(onEvent);
    WiFi.persistent(true);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.setHostname("winctrl");
    char ssid[33];
    if (storedSsid(ssid, sizeof(ssid))) { WiFi.begin(); Serial.printf("[net] WiFi '%s' connecting\n", ssid); }
    else Serial.println("[net] WiFi not set: 'wps' (then press router WPS) or 'wifi NAME PASSWORD'");
    if (s_otaMark == OTA_MARK) Serial.println("[net] started after telegram update");
    xTaskCreatePinnedToCore(loop, "net", 12288, nullptr, 1, nullptr, 0);
}

void setBot(const char* token, int64_t owner) {
    Lock l;
    strncpy(s_token, token ? token : "", sizeof(s_token) - 1);
    s_token[sizeof(s_token) - 1] = 0;
    s_owner = owner;
}

void connect(const char* ssid, const char* pass) {
    Lock l;
    strncpy(s_reqSsid, ssid, sizeof(s_reqSsid) - 1);
    s_reqSsid[sizeof(s_reqSsid) - 1] = 0;
    strncpy(s_reqPass, pass, sizeof(s_reqPass) - 1);
    s_reqPass[sizeof(s_reqPass) - 1] = 0;
    s_reqConnect = true;
}

void forget()   { Lock l; s_reqForget = true; }
void startWps() { Lock l; s_reqWps = true; }

void setStatusText(const char* text) {
    Lock l;
    strncpy(s_status, text, sizeof(s_status) - 1);
    s_status[sizeof(s_status) - 1] = 0;
}

Info info() { Lock l; return s_info; }

bool restartRequested() { return s_restart; }

}  // namespace Net
