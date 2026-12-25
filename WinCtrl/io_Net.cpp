#include <Arduino.h>
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <esp_wifi.h>
#include <esp_wps.h>
#include <esp_ota_ops.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include "io_Net.h"
#include "io_NetRules.h"
#include "config.h"
#include "io_Log.h"
#include "io_Wx.h"
#include "dev_SysClock.h"
#if __has_include("secrets.h")
#include "secrets.h"                              // 기상청 키 (git에 없음, secrets.example.h)
#endif
#ifndef KMA_AUTH_KEY
#define KMA_AUTH_KEY ""
#endif

using NetRules::TgAct;
using NetRules::TgMsg;

// Arduino 코어는 켜자마자 새 펌웨어를 정상으로 표시한다. 그러지 않게 하고 Net이 텔레그램 통신 뒤에 표시한다 (2026-12-05).
// 시리얼로 올린 펌웨어는 시험 상태가 아니라 상관없다
extern "C" bool verifyRollbackLater() { return true; }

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

// DigiCert Global Root G2 (apihub.kma.go.kr의 뿌리, 2038-01-15까지, 2026-12-22 확인)
// SHA256 CB:3C:CB:B7:60:31:E5:E0:13:8F:8D:D3:9A:23:F9:DE:47:FF:C3:5E:43:C1:14:4C:EA:27:D4:6A:5A:B1:CB:5F
static const char* CA_DIGICERT_G2 =
"-----BEGIN CERTIFICATE-----\n"
"MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh\n"
"MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3\n"
"d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH\n"
"MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT\n"
"MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j\n"
"b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG\n"
"9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI\n"
"2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx\n"
"1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ\n"
"q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz\n"
"tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ\n"
"vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP\n"
"BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQUTiJUIBiV\n"
"5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY\n"
"1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4\n"
"NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG\n"
"Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91\n"
"8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe\n"
"pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl\n"
"MrY=\n"
"-----END CERTIFICATE-----\n";

static const uint32_t POLL_S = 20;               // 텔레그램 롱 폴링
static const uint32_t RECONNECT_MS = 30000;
static const uint32_t OTA_STALL_MS = 20000;      // 업데이트 받는 중 이만큼 아무것도 안 오면 끊고 이어 받기
static const uint8_t  OTA_TRIES = 8;             // 이어 받기까지 합친 시도 횟수      // 이만큼 끊겨 있으면 다시 연결을 건다

// 화면 태스크와 나누는 값 (s_mx로 지킴)
static SemaphoreHandle_t s_mx = nullptr;
static Info     s_info = {};
static char     s_token[64] = {};
static int64_t  s_owner = 0;
static char     s_status[400] = {};
static bool     s_reqConnect = false, s_reqForget = false, s_reqWps = false;
static char     s_reqSsid[33] = {}, s_reqPass[65] = {};
static volatile bool s_restart = false;
// 화면 태스크에 맡긴 텔레그램 명령 (2026-12-05)
enum class CmdSt : uint8_t { NONE, ASKED, TAKEN, DONE };
static CmdSt    s_cmdSt = CmdSt::NONE;
static char     s_cmdLine[64] = {};
static char*    s_rep = nullptr;
static size_t   s_repLen = 0;
static bool     s_repCut = false;
static const uint32_t CMD_WAIT_MS = 180000;      // raw 3일도 이 안에 만든다
static const size_t   MSG_MAX = 3500;
static const size_t   DOC_CHUNK = 1024;           // 파일 보내기: 한 번에 이만큼
static const uint32_t DOC_PACE_MS = 600;          // 그 사이 쉼 (약 1.7KB/s, 받기가 1~2KB/s인 속도 제한 LTE에 맞춤)
// 보낼 알림 (2026-12-05)
static const uint8_t  NOTIFY_MAX = 8;
static char     s_note[NOTIFY_MAX][160];
static uint8_t  s_noteHead = 0, s_noteCount = 0;
static uint16_t s_noteLost = 0;            // 이보다 긴 답은 파일로 (텔레그램 메시지는 4096자까지)
// 네트워크 태스크와 와이파이 이벤트만 쓰는 값
static volatile bool s_wpsActive = false;
static int64_t  s_offset = 0;
static uint32_t s_downSince = 0;
// 업데이트 뒤 다시 켜졌는지 (소프트웨어 재시작에도 남는 메모리)
RTC_NOINIT_ATTR static uint32_t s_otaMark;
static const uint32_t OTA_MARK = 0x07A0D0E1;
// 업데이트 뒤 시험 (2026-12-05 사용자 결정): 텔레그램으로 받은 펌웨어는 켜진 뒤 텔레그램 서버와 한 번 통신해야 정상으로
// 표시한다. 그 전에 죽어서 다시 켜지거나 TRIAL_MS 안에 붙지 못하면 다시 켜서 부트로더가 이전 펌웨어로 돌아가게 한다.
// 보드가 멀리 있어 텔레그램 말고는 고칠 길이 없다
// 부트로더 되돌리기(PENDING_VERIFY)가 이 보드에서 켜져 있는지 모르므로 펌웨어도 스스로 한다 (둘 다 있어도 된다):
// 받기에 성공하면 지금 칸 주소를 RTC 메모리에 남기고, 새 펌웨어는 켤 때마다 횟수를 센다. TRIAL_BOOTS번 넘게 다시 켜지거나
// TRIAL_MS가 지나도록 텔레그램에 못 붙으면 부팅 칸을 이전 것으로 돌리고 다시 켠다. RTC 메모리는 전원이 꺼지면 사라지므로
// 그때는 시험을 잊고 새 펌웨어가 그대로 남는다
static const uint32_t TRIAL_MS = 10UL * 60 * 1000;
static const uint8_t  TRIAL_BOOTS = 3;
static const uint32_t TRIAL_MAGIC = 0x7A1A1C0D, ROLLED_MAGIC = 0x0B0CBAC7;
RTC_NOINIT_ATTR static uint32_t s_trialMagic, s_trialBoots, s_prevAddr, s_rolledMagic;
static volatile bool s_trial = false;             // 이 펌웨어가 시험 중
static bool     s_pendingVerify = false;          // 부트로더 되돌리기가 있으면 이것도 (ESP_OTA_IMG_PENDING_VERIFY)
static bool     s_rolledBack = false;             // 이번에 켜진 것이 되돌린 이전 펌웨어

struct Lock {                                     // begin 전에는 잠그지 않는다 (아직 태스크가 없음)
    Lock() { if (s_mx) xSemaphoreTake(s_mx, portMAX_DELAY); }
    ~Lock() { if (s_mx) xSemaphoreGive(s_mx); }
};

static void setLast(const char* t) {
    Lock l;
    strncpy(s_info.last, t, sizeof(s_info.last) - 1);
    s_info.last[sizeof(s_info.last) - 1] = 0;
    Serial.printf("[net] %s\n", t);
    ActLog::add(ActLog::NET, "%s", t);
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
        ActLog::add(ActLog::NET, "WPS 성공, 연결 시도");
        break;
    case ARDUINO_EVENT_WPS_ER_FAILED:
    case ARDUINO_EVENT_WPS_ER_TIMEOUT:
    case ARDUINO_EVENT_WPS_ER_PBC_OVERLAP:
        esp_wifi_wps_disable();
        s_wpsActive = false;
        Serial.println("[net] WPS failed or timed out (2 min)");
        ActLog::add(ActLog::NET, "WPS 실패 또는 2분 지남");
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

static bool send(NetworkClientSecure& cli, const char* token, int64_t chat, const char* text) {
    // 본문(POST)으로 보낸다: 명령 답은 URL에 넣기에 길다 (2026-12-05)
    size_t tl = strlen(text);
    if (tl > MSG_MAX) tl = MSG_MAX;
    size_t n = tl * 3 + 48;
    char* form = (char*)malloc(n);
    if (!form) { Serial.println("[net] telegram send: no memory"); return false; }
    int k = snprintf(form, n, "chat_id=%lld&text=", (long long)chat);
    char* t = (char*)malloc(tl + 1);
    if (!t) { free(form); return false; }
    memcpy(t, text, tl);
    t[tl] = 0;
    NetRules::urlEncode(t, form + k, n - (size_t)k);
    free(t);
    HTTPClient http;
    http.setTimeout(15000);
    http.setConnectTimeout(10000);
    int code = -1;
    if (http.begin(cli, api(token, "sendMessage"))) {
        http.addHeader("Content-Type", "application/x-www-form-urlencoded");
        code = http.POST((uint8_t*)form, strlen(form));
        http.end();
    }
    free(form);
    if (code != 200) {
        Serial.printf("[net] telegram send failed (%d)\n", code);
        ActLog::add(ActLog::NET, "텔레그램 보내기 실패 (%d)", code);
    }
    return code == 200;
}

// 시험 중인 펌웨어를 정상으로 표시한다 (텔레그램과 통신이 된 뒤)
static void trialPassed() {
    if (!s_trial) return;
    if (s_pendingVerify) esp_ota_mark_app_valid_cancel_rollback();
    s_trialMagic = 0;
    s_trial = false;
    Serial.println("[net] new firmware reached telegram: trial passed");
    ActLog::add(ActLog::NET, "새 펌웨어 시험 통과: 텔레그램과 통신됨");
}

// 부팅 칸을 업데이트 전 것으로 돌린다. 성공하면 true (다시 켜는 것은 부르는 쪽)
static bool rollBack() {
    s_trialMagic = 0;
    s_trial = false;
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    const esp_partition_t* prev = nullptr;
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t* p = esp_partition_get(it);
        if (p->address == s_prevAddr) { prev = p; break; }
    }
    if (it) esp_partition_iterator_release(it);
    esp_err_t e = prev ? esp_ota_set_boot_partition(prev) : ESP_FAIL;
    ActLog::add(ActLog::NET, "새 펌웨어 시험 실패: 이전 펌웨어로 되돌림 (%s)", e == ESP_OK ? "성공" : "칸을 돌리지 못함");
    Serial.printf("[net] trial failed: boot partition back to 0x%lx (%s)\n", (unsigned long)s_prevAddr, e == ESP_OK ? "ok" : "FAILED");
    // 이전 칸을 모르더라도(받은 쪽이 이 코드 전 펌웨어) 부트로더가 시험 중(PENDING_VERIFY)이면 다시 켜기만 해도 되돌린다
    if (e != ESP_OK && !s_pendingVerify) return false;
    s_rolledMagic = ROLLED_MAGIC;
    s_otaMark = OTA_MARK;                         // 되돌린 펌웨어가 켜진 뒤 알리게
    return true;
}

// 파일로 보낸다 (multipart, 길이를 미리 알아 한 번에 흘려 보냄). raw CSV나 긴 답 (2026-12-05)
static bool sendDocOnce(NetworkClientSecure& cli, const char* token, int64_t chat, const char* name,
                        const char* data, size_t len, const char* caption, char* why, size_t wn) {
    uint32_t t0 = millis();
    static const char* B = "winctrl7d1f0c";
    char head[512], tail[32];
    int hn = snprintf(head, sizeof(head),
        "--%s\r\nContent-Disposition: form-data; name=\"chat_id\"\r\n\r\n%lld\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"caption\"\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"document\"; filename=\"%s\"\r\n"
        "Content-Type: text/plain\r\n\r\n%s", B, (long long)chat, B, caption, B, name,
        strstr(name, ".txt") ? "\xEF\xBB\xBF" : "");     // 글 파일은 한글이 깨지지 않게 UTF-8 표시(BOM)를 앞에
    int tn = snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", B);
    if (hn <= 0 || hn >= (int)sizeof(head)) { snprintf(why, wn, "머리글이 김"); return false; }
    cli.stop();                                       // HTTPClient가 열어 둔 연결이 있으면 닫는다
    if (!cli.connect("api.telegram.org", 443)) { snprintf(why, wn, "연결 실패"); return false; }
    char req[400];                                    // 토큰(약 46자)이 들어가면 200자를 넘는다 (12-05 늘 실패하던 까닭)
    int rn = snprintf(req, sizeof(req),
        "POST /bot%s/sendDocument HTTP/1.1\r\nHost: api.telegram.org\r\n"
        "Content-Type: multipart/form-data; boundary=%s\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
        token, B, (unsigned)(hn + len + tn));
    if (rn <= 0 || rn >= (int)sizeof(req)) { cli.stop(); snprintf(why, wn, "요청 머리글이 김"); return false; }
    bool ok = cli.write((const uint8_t*)req, rn) == (size_t)rn && cli.write((const uint8_t*)head, hn) == (size_t)hn;
    // 1KB씩 쉬어 가며 보낸다: 속도 제한 LTE에서 4KB 넘게 한꺼번에 보내면 늘 4096바이트에서 끊겼다 (2026-12-05)
    size_t o = 0;
    int err = 0;
    uint32_t td = millis();
    while (ok && o < len) {
        size_t k = len - o > DOC_CHUNK ? DOC_CHUNK : len - o;
        errno = 0;
        size_t w = cli.write((const uint8_t*)data + o, k);
        if (w == 0) { ok = false; err = errno; break; }
        o += w;
        vTaskDelay(pdMS_TO_TICKS(DOC_PACE_MS));
    }
    ok = ok && cli.write((const uint8_t*)tail, tn) == (size_t)tn;
    if (!ok) snprintf(why, wn, "보내다 끊김 (%u/%u바이트, 연결부터 %lu초, 보내기부터 %lu초, errno %d)", (unsigned)o, (unsigned)len,
                      (unsigned long)((millis() - t0) / 1000), (unsigned long)((millis() - td) / 1000), err);
    // 답의 첫 줄 "HTTP/1.1 200 OK"
    char st[16] = {};
    size_t sn = 0;
    uint32_t tw = millis();
    while (ok && sn < sizeof(st) - 1 && millis() - tw < 30000) {
        int c = cli.read();
        if (c < 0) { if (!cli.connected()) break; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (c == '\n') break;
        st[sn++] = (char)c;
    }
    cli.stop();
    if (ok && strncmp(st + (sn > 9 ? 9 : sn), "200", 3) != 0) {
        snprintf(why, wn, "서버 답: %s", sn ? st : "없음");
        ok = false;
    }
    if (!ok) Serial.printf("[net] telegram file send failed: %s\n", why);
    return ok;
}

// 4G에서 올리다 끊기는 일이 있어(12-05: 4096/49415바이트에서) 세 번까지 다시 보낸다
static bool sendDoc(NetworkClientSecure& cli, const char* token, int64_t chat, const char* name,
                    const char* data, size_t len, const char* caption, char* why, size_t wn) {
    for (uint8_t i = 0; i < 3; i++) {
        if (i) vTaskDelay(pdMS_TO_TICKS(3000));
        if (sendDocOnce(cli, token, chat, name, data, len, caption, why, wn)) {
            ActLog::add(ActLog::NET, "파일 보냄: %s %u바이트", name, (unsigned)len);
            return true;
        }
        ActLog::add(ActLog::NET, "파일 보내기 실패 (%u/3번째): %s", (unsigned)(i + 1), why);
    }
    size_t k = strlen(why);
    snprintf(why + k, wn - k, ", 3번 시도");
    return false;
}

static void ack(NetworkClientSecure& cli, const char* token, int64_t updateId) {
    // 이 업데이트를 다 받았다고 알린다. 다시 켠 뒤 같은 파일을 또 받지 않게 업데이트 전에 한다
    char q[64];
    snprintf(q, sizeof(q), "?offset=%lld&timeout=0&limit=1", (long long)(updateId + 1));
    String body;
    httpGet(cli, api(token, "getUpdates") + q, body, 15000);
    s_offset = updateId + 1;
}

// 펌웨어 받기 (2026-12-05 고침). Update.writeStream은 쓰지 않는다: TLS에서 1바이트씩 읽어 느리고, 연결이 멈추면
// 긴 대기를 되풀이한다. 4G에서 받다가 멈추는 일이 실제로 있어(19%에서 멈춤) 끊긴 곳부터 이어 받는다:
// OTA_STALL_MS 동안 아무것도 안 오면 연결을 끊고 Range로 다시 요청한다 (OTA_TRIES번까지).
// 서버가 Range를 안 받으면(200) 처음부터 다시 받는다
static bool ota(NetworkClientSecure& cli, const char* token, const TgMsg& m, char* why, size_t wn) {
    String body;
    int code = httpGet(cli, api(token, "getFile") + "?file_id=" + m.fileId, body, 15000);
    char path[128];
    if (code != 200 || !NetRules::parseFilePath(body.c_str(), path, sizeof(path))) {
        snprintf(why, wn, "getFile 실패 (%d)", code);
        return false;
    }
    String url = String("https://api.telegram.org/file/bot") + token + "/" + path;
    { Lock l; s_info.otaRunning = true; s_info.otaPct = 0; }
    static uint8_t buf[4096];
    size_t got = 0, total = 0;
    bool begun = false, done = false;
    uint32_t t0 = millis();
    uint8_t logged = 0, tries = 0;
    snprintf(why, wn, "받지 못함");
    for (; tries < OTA_TRIES && !done; tries++) {
        if (tries) {
            Serial.printf("[net] OTA retry %u from %u bytes\n", (unsigned)tries, (unsigned)got);
            ActLog::add(ActLog::NET, "업데이트 이어 받기 %u번째, %u바이트부터 (%s)", (unsigned)tries, (unsigned)got, why);
            cli.stop();
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
        HTTPClient http;
        http.setTimeout(15000);
        http.setConnectTimeout(10000);
        if (!http.begin(cli, url)) { snprintf(why, wn, "다운로드 연결 실패"); continue; }
        char range[32];
        if (got) { snprintf(range, sizeof(range), "bytes=%u-", (unsigned)got); http.addHeader("Range", range); }
        code = http.GET();
        if (got && code == 200) {                     // 이어 받기를 안 받음: 처음부터
            Serial.println("[net] OTA server ignored Range, starting over");
            Update.abort();
            begun = false;
            got = 0;
            logged = 0;
        } else if (code != (got ? 206 : 200)) {
            snprintf(why, wn, "다운로드 실패 (%d, %u/%u바이트)", code, (unsigned)got, (unsigned)total);
            http.end();
            continue;
        }
        if (!begun) {
            int len = http.getSize();
            if (len <= 0) { snprintf(why, wn, "크기 모름 (%d)", len); http.end(); continue; }
            total = (size_t)len;
            if (!Update.begin(total)) {
                snprintf(why, wn, "시작 실패 (%s)", Update.errorString());
                http.end();
                break;                                    // 다시 해도 안 된다
            }
            begun = true;
        }
        NetworkClient* st = http.getStreamPtr();
        uint32_t lastData = millis();
        bool fatal = false;
        while (st && got < total) {
            int a = st->available();
            if (a <= 0) {
                if (!st->connected()) { snprintf(why, wn, "연결이 끊김 (%u/%u바이트)", (unsigned)got, (unsigned)total); break; }
                if (millis() - lastData > OTA_STALL_MS) {
                    snprintf(why, wn, "%lu초 동안 받은 것 없음 (%u/%u바이트)", (unsigned long)(OTA_STALL_MS / 1000),
                             (unsigned)got, (unsigned)total);
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            size_t want = (size_t)a < sizeof(buf) ? (size_t)a : sizeof(buf);
            if (want > total - got) want = total - got;
            int r = st->read(buf, want);
            if (r <= 0) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
            if (Update.write(buf, (size_t)r) != (size_t)r) {
                snprintf(why, wn, "쓰기 실패 (%u/%u, %s)", (unsigned)got, (unsigned)total, Update.errorString());
                fatal = true;
                break;
            }
            got += (size_t)r;
            lastData = millis();
            uint8_t pct = (uint8_t)(got * 100 / total);
            { Lock l; s_info.otaPct = pct; }
            if (pct / 10 > logged) {
                logged = pct / 10;
                ActLog::add(ActLog::NET, "업데이트 받는 중 %u%% (%u/%u바이트)", (unsigned)pct, (unsigned)got, (unsigned)total);
                Serial.printf("[net] OTA %u%% (%u/%u bytes, %lus)\n", (unsigned)pct, (unsigned)got, (unsigned)total,
                              (unsigned long)((millis() - t0) / 1000));
            }
        }
        http.end();
        if (fatal) break;
        done = begun && got == total;
    }
    cli.stop();
    bool ok = done;
    if (ok && !Update.end(true)) { snprintf(why, wn, "확인 실패 (%s)", Update.errorString()); ok = false; }
    if (!ok && begun) Update.abort();
    { Lock l; s_info.otaRunning = false; if (ok) s_info.otaPct = 100; }
    if (ok) {
        uint32_t sec = (millis() - t0) / 1000;
        snprintf(why, wn, "%lu초, 초당 %luKB, 다시 시도 %u번", (unsigned long)sec,
                 (unsigned long)(total / 1024 / (sec ? sec : 1)), (unsigned)(tries - 1));
    } else if (tries >= OTA_TRIES) {
        size_t k = strlen(why);
        snprintf(why + k, wn - k, ", %u번 시도", (unsigned)tries);
    }
    return ok;
}

static void help(NetworkClientSecure& cli, const char* token, int64_t chat) {
    send(cli, token, chat,
         "WinCtrl 봇. 명령 뒤에 ? 를 붙이면 쓰는 법이 나옵니다 (예: /log ?, /set tmp ?)\n"
         "/status - 지금 상태\n"
         "/set - 설정 보기. /set tmp 25.0 처럼 바꿈 (온도, 소리만)\n"
         "/mode - 모드 보기. /mode auto | manual\n"
         "/err - 에러 기록 (최근 것부터, * 확인 안 함)\n"
         "/time - 시각. /time 2026-12-05 16:00 처럼 맞춤\n"
         "/log - 동작 로그 (기본 최근 24시간)\n"
         "/raw - 온도제어 30초 기록 CSV 파일 (기본 1시간)\n"
         "/wx - 기상 기록 CSV 파일 (기본 24시간, 기록용)\n"
         "/wifi - 와이파이와 텔레그램 상태\n"
         "/tg - 봇 설정 보기\n"
         "펌웨어 winctrl_" FW_VARIANT "_XX.XX.bin 파일을 보내면 받아서 바꾸고 다시 켭니다.\n"
         "와이파이, 봇 설정 바꾸기와 d1 d2 d3는 시리얼에서만.");
}

// 시리얼 명령을 화면 태스크에 맡기고 답을 보낸다 (2026-12-05)
static void runCommand(NetworkClientSecure& cli, const char* token, int64_t chat, const char* text) {
    char line[sizeof(s_cmdLine)];
    NetRules::toCommand(text, line, sizeof(line));
    { Lock l; memcpy(s_cmdLine, line, sizeof(s_cmdLine)); s_cmdSt = CmdSt::ASKED; }
    bool isRaw = strncmp(line, "raw", 3) == 0 || strncmp(line, "wx", 2) == 0;   // CSV 파일로
    if (isRaw || strncmp(line, "log", 3) == 0) send(cli, token, chat, "기록을 모으는 중...");
    char* rep = nullptr;
    size_t len = 0;
    bool cut = false, got = false;
    uint32_t t0 = millis();
    while (!got && millis() - t0 < CMD_WAIT_MS) {
        {
            Lock l;
            if (s_cmdSt == CmdSt::DONE) {
                rep = s_rep; len = s_repLen; cut = s_repCut;
                s_rep = nullptr; s_cmdSt = CmdSt::NONE; got = true;
            }
        }
        if (!got) vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (!got) {
        { Lock l; s_cmdSt = CmdSt::NONE; }               // 늦게 온 답은 putReply가 푼다
        send(cli, token, chat, "보드가 답하지 않았습니다.");
        return;
    }
    if (!rep || len == 0) {
        send(cli, token, chat, rep ? "(답 없음)" : "메모리가 모자라 답을 만들지 못했습니다.");
    } else if (isRaw || len > MSG_MAX) {
        char name[40];
        snprintf(name, sizeof(name), "winctrl_%s.%s", line, isRaw ? "csv" : "txt");
        for (char* p = name; *p; p++) if (*p == ' ' || *p == ':') *p = '_';
        char cap[80];
        snprintf(cap, sizeof(cap), "%s, %u바이트%s", line, (unsigned)len, cut ? " (메모리가 모자라 뒤를 잘랐습니다)" : "");
        char why[160];
        if (!sendDoc(cli, token, chat, name, rep, len, cap, why, sizeof(why))) {
            char t[220];
            snprintf(t, sizeof(t), "파일을 보내지 못했습니다: %s", why);
            send(cli, token, chat, t);
        }
    } else {
        send(cli, token, chat, rep);
    }
    free(rep);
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
    static bool s_first = true;
    bool was;
    { Lock l; was = s_info.botOk; s_info.botOk = code == 200; }
    if (s_first || was != (code == 200)) {                  // 바뀔 때만
        s_first = false;
        if (code == 200) ActLog::add(ActLog::NET, "텔레그램 연결됨");
        else ActLog::add(ActLog::NET, "텔레그램 연결 안 됨 (%d)", code);
    }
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
    if (m.chat && (a == TgAct::STATUS || a == TgAct::HELP || a == TgAct::SERIAL_ONLY))
        ActLog::add(ActLog::USER, "텔레그램: %s", a == TgAct::STATUS ? "/status" : (a == TgAct::HELP ? "도움말" : "시리얼에서만 되는 명령이라 거절"));
    char txt[160];
    switch (a) {
    case TgAct::IGNORE:
        if (m.chat) ActLog::add(ActLog::NET, "주인이 아닌 텔레그램 채팅을 무시함");
        if (m.chat) Serial.printf("[net] telegram from chat %lld ignored (not owner)\n", (long long)m.chat);
        break;
    case TgAct::TELL_ID:
        snprintf(txt, sizeof(txt), "이 채팅의 chat id는 %lld 입니다.\n보드 시리얼에서: tg chat %lld", (long long)m.chat, (long long)m.chat);
        send(cli, token, m.chat, txt);
        Serial.printf("[net] telegram: owner not set, chat %lld asked (tg chat %lld)\n", (long long)m.chat, (long long)m.chat);
        break;
    case TgAct::HELP:   help(cli, token, m.chat); break;
    case TgAct::COMMAND: runCommand(cli, token, m.chat, m.text); break;
    case TgAct::SERIAL_ONLY:
        send(cli, token, m.chat, "이 명령은 보드 시리얼(또는 메뉴)에서만 합니다. 원격으로 연결 설정을 바꾸다 끊기면 되돌릴 수 없습니다.");
        break;
    case TgAct::STATUS: status(cli, token, m.chat); break;
    case TgAct::BAD_FILE:
        send(cli, token, m.chat, "펌웨어(.bin, 64KB 이상)가 아니어서 받지 않았습니다.");
        break;
    case TgAct::WRONG_FW: {
        char txt[200];
        snprintf(txt, sizeof(txt), "이 보드의 펌웨어가 아니어서 받지 않았습니다: %s\n이 보드는 %sXX.XX.bin 파일만 받습니다.",
                 m.fileName, NetRules::FW_PREFIX);
        ActLog::add(ActLog::USER, "텔레그램 업데이트 거절(다른 구성): %s", m.fileName);
        send(cli, token, m.chat, txt);
        break;
    }
    case TgAct::TOO_BIG:
        send(cli, token, m.chat, "파일이 펌웨어 칸보다 커서 받지 않았습니다.");
        break;
    case TgAct::OTA: {
        ack(cli, token, m.updateId);
        ActLog::add(ActLog::USER, "텔레그램 업데이트 시작: %s (%lu바이트)", m.fileName, (unsigned long)m.fileSize);
        snprintf(txt, sizeof(txt), "%s (%lu바이트) 받는 중...", m.fileName, (unsigned long)m.fileSize);
        send(cli, token, m.chat, txt);
        setLast("OTA downloading");
        char why[96];
        if (ota(cli, token, m, why, sizeof(why))) {
            s_otaMark = OTA_MARK;
            const esp_partition_t* run = esp_ota_get_running_partition();
            ActLog::add(ActLog::NET, "업데이트 받기 끝: %s", why);
            s_prevAddr = run ? run->address : 0;
            s_trialBoots = 0;
            s_trialMagic = run ? TRIAL_MAGIC : 0;
            snprintf(txt, sizeof(txt), "펌웨어를 바꿨습니다 (%s). 다시 켭니다.", why);
            send(cli, token, m.chat, txt);
            setLast("OTA OK, restarting");
            s_restart = true;
        } else {
            snprintf(txt, sizeof(txt), "업데이트 실패: %s\n지금 펌웨어로 계속 돕니다.", why);
            send(cli, token, m.chat, txt);
            setLast("OTA FAILED");
            ActLog::add(ActLog::NET, "업데이트 실패: %s", why);
        }
        break;
    }
    }
}

// ---------------- 기상 기록 (2026-12-22, 제어에는 쓰지 않음) ----------------
// 한 시간에 한 번: 기상청 ASOS 284(거창) 시간 자료와 거창군 동네예보(남상면 77,85).
// 관측은 정시 약 16분 뒤에 올라오므로 20분 뒤부터 받는다. 못 받으면 10분 뒤 다시, 3번 못 받으면 예보만 남긴다.
// 시계가 없으면 받지 않는다. 기상청 주소에 키가 들어가므로 주소는 로그와 시리얼에 찍지 않는다
static const uint32_t WX_RETRY_MS = 600000;
static const uint8_t  WX_TRIES = 3;
static WxRec    s_wxBox = {};
static bool     s_wxNew = false;
static uint32_t s_wxDone = 0, s_wxTryMs = 0;
static uint8_t  s_wxTries = 0;
static bool     s_wxKmaOk = false, s_wxFcOk = false;   // 이번 시각에 받은 것 (다시 할 때 받은 것은 두고)
static WxRec    s_wxCur = {};

static int kmaGet(uint32_t hourS, String& body) {
    if (!KMA_AUTH_KEY[0]) return -2;
    static NetworkClientSecure kcli;
    static bool init = false;
    if (!init) { kcli.setCACert(CA_DIGICERT_G2); init = true; }
    DateTime t = Clock::fromSeconds(hourS);
    char url[200];
    snprintf(url, sizeof(url), "https://apihub.kma.go.kr/api/typ01/url/kma_sfctm2.php?tm=%04u%02u%02u%02u00&stn=284&help=0&authKey=%s",
             t.year, t.month, t.day, t.hour, KMA_AUTH_KEY);
    int code = httpGet(kcli, String(url), body, 20000);
    memset(url, 0, sizeof(url));
    return code;
}

static int forecastGet(String& body) {
    NetworkClient c;
    HTTPClient http;
    http.setTimeout(20000);
    http.setConnectTimeout(10000);
    if (!http.begin(c, String("http://rain.geochang.go.kr/mobile/dfs/hour3forecast"))) return -1;
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    static const char form[] = "nx=77&ny=85";
    int code = http.POST((uint8_t*)form, sizeof(form) - 1);
    if (code > 0) body = http.getString();
    http.end();
    return code;
}

static void weatherTick() {
    DateTime now;
    if (!SysClock::read(now)) return;                  // 시계가 없으면 받지 않는다
    uint32_t n = Clock::toSeconds(now);
    uint32_t hour = n - n % 3600;
    if (now.minute < 20) hour -= 3600;                 // 이번 정시 관측은 아직 안 올라옴
    if (hour == s_wxDone) return;
    if (hour != s_wxCur.time) {                        // 새 시각
        Wx::clear(s_wxCur, hour);
        s_wxTries = 0; s_wxKmaOk = s_wxFcOk = false; s_wxTryMs = 0;
    }
    if (s_wxTryMs && millis() - s_wxTryMs < WX_RETRY_MS) return;
    s_wxTryMs = millis() | 1;
    s_wxTries++;
    int kc = 0, fc = 0;
    if (!s_wxKmaOk) {
        String b;
        kc = kmaGet(hour, b);
        if (kc == 200 && Wx::parseKma(b.c_str(), s_wxCur) && s_wxCur.time == hour) s_wxKmaOk = true;
        else s_wxCur.time = hour;
    }
    if (!s_wxFcOk) {
        String b;
        fc = forecastGet(b);
        if (fc == 200 && Wx::parseForecast(b.c_str(), s_wxCur)) s_wxFcOk = true;
    }
    bool give = (s_wxKmaOk || !KMA_AUTH_KEY[0]) && s_wxFcOk;
    if (!give && s_wxTries >= WX_TRIES) give = s_wxKmaOk || s_wxFcOk;
    if (!s_wxKmaOk && s_wxTries == 1 && KMA_AUTH_KEY[0]) Serial.printf("[wx] KMA not received (%d), retry in 10 min\n", kc);
    if (!s_wxFcOk && s_wxTries == 1) Serial.printf("[wx] forecast not received (%d), retry in 10 min\n", fc);
    if (give || s_wxTries >= WX_TRIES) {
        if (give) { Lock l; s_wxBox = s_wxCur; s_wxNew = true; }
        else ActLog::add(ActLog::NET, "기상 기록 못 받음 (기상청 %d, 예보 %d)", kc, fc);
        s_wxDone = hour;
    }
}

bool takeWx(WxRec& r) {
    Lock l;
    if (!s_wxNew) return false;
    r = s_wxBox; s_wxNew = false;
    return true;
}

bool kmaKeySet() { return KMA_AUTH_KEY[0] != 0; }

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
        if (doConnect) {
            // 연결 시도 중에는 ESP32가 새 이름/비밀번호를 받지 않는다 (ESP_ERR_WIFI_STATE): 먼저 끊는다
            WiFi.disconnect();
            vTaskDelay(pdMS_TO_TICKS(300));
            WiFi.begin(ssid, pass);
            s_downSince = millis() | 1;
            setLast("WiFi connecting");
        }
        memset(pass, 0, sizeof(pass));
        if (doWps && !s_wpsActive) wpsStart();

        // 상태
        bool up = WiFi.status() == WL_CONNECTED;
        static bool s_wasUp = false;
        if (up != s_wasUp) {
            s_wasUp = up;
            if (up) ActLog::add(ActLog::NET, "와이파이 연결됨 %ddBm", (int)WiFi.RSSI());
            else ActLog::add(ActLog::NET, "와이파이 끊김");
        }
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
            else if (millis() - s_downSince >= RECONNECT_MS) {
                // 시도 중이면 reconnect가 거절되므로 끊고 기억한 것으로 처음부터 다시
                WiFi.disconnect();
                vTaskDelay(pdMS_TO_TICKS(300));
                WiFi.begin();
                s_downSince = millis() | 1;
            }
        } else s_downSince = 0;

        if (up && token[0]) {
            if (!announced && owner) {
                announced = true;
                if (s_otaMark == OTA_MARK) {
                    s_otaMark = 0;
                    char txt[300];
                    if (s_rolledBack)
                        snprintf(txt, sizeof(txt), "업데이트한 펌웨어가 정상으로 확인되지 않아(죽었거나 %lu분 안에 텔레그램에 붙지 못함) "
                                 "이전 펌웨어로 되돌렸습니다.\n지금: WIN CTRL %02u.%02u " FW_VARIANT ", build %s %s",
                                 (unsigned long)(TRIAL_MS / 60000), FW_VERSION_MAJOR, FW_VERSION_MINOR, __DATE__, __TIME__);
                    else
                        snprintf(txt, sizeof(txt), "업데이트 뒤 켜졌습니다: WIN CTRL %02u.%02u " FW_VARIANT ", build %s %s%s",
                                 FW_VERSION_MAJOR, FW_VERSION_MINOR, __DATE__, __TIME__,
                                 s_trial ? "\n텔레그램 연결 확인, 정상으로 표시합니다." : "");
                    if (send(cli, token, owner, txt)) trialPassed();
                }
            }
            // 쌓인 알림을 먼저 보낸다
            for (;;) {
                char note[sizeof(s_note[0]) + 48];
                {
                    Lock l;
                    if (!owner || s_noteCount == 0) break;
                    strcpy(note, s_note[s_noteHead]);
                    s_noteHead = (uint8_t)((s_noteHead + 1) % NOTIFY_MAX);
                    s_noteCount--;
                    if (s_noteCount == 0 && s_noteLost) {
                        size_t k = strlen(note);
                        snprintf(note + k, sizeof(note) - k, "\n(알림 %u개는 넘쳐서 못 보냄, /err)", (unsigned)s_noteLost);
                        s_noteLost = 0;
                    }
                }
                send(cli, token, owner, note);
            }
            pollBot(cli, token, owner);
            if (s_trial && s_info.botOk) trialPassed();
            weatherTick();
        } else {
            if (up) weatherTick();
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
    WiFi.setSleep(false);   // 절전(모뎀 슬립)을 끈다: 업데이트 받기가 초당 2KB로 느렸다 (2026-12-05). 24V 전원이라 전력은 상관없다
    WiFi.setHostname("winctrl");
    SysClock::startNtp();                         // 와이파이가 붙으면 맞추고 1시간마다 다시 (2026-12-22)
    char ssid[33];
    if (storedSsid(ssid, sizeof(ssid))) { WiFi.begin(); Serial.printf("[net] WiFi '%s' connecting\n", ssid); }
    else Serial.println("[net] WiFi not set: 'wps' (then press router WPS) or 'wifi NAME PASSWORD'");
    if (s_otaMark == OTA_MARK) Serial.println("[net] started after telegram update");
    if (s_trial) Serial.printf("[net] new firmware on trial (boot %lu of %u): must reach telegram within %lu min or it rolls back\n",
                               (unsigned long)s_trialBoots, (unsigned)TRIAL_BOOTS + 1, (unsigned long)(TRIAL_MS / 60000));
    if (s_trial) ActLog::add(ActLog::NET, "업데이트 뒤 시험 중 (켠 횟수 %lu): %lu분 안에 텔레그램에 붙어야 함", (unsigned long)s_trialBoots,
                             (unsigned long)(TRIAL_MS / 60000));
    if (s_rolledBack) ActLog::add(ActLog::NET, "업데이트한 펌웨어가 시험에 실패해 이전 펌웨어로 켜짐");
    if (s_rolledBack) Serial.println("[net] the updated firmware failed its trial: rolled back to this one");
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

void notify(const char* text) {
    Lock l;
    if (s_noteCount >= NOTIFY_MAX) { s_noteLost++; return; }
    char* d = s_note[(s_noteHead + s_noteCount) % NOTIFY_MAX];
    strncpy(d, text, sizeof(s_note[0]) - 1);
    d[sizeof(s_note[0]) - 1] = 0;
    s_noteCount++;
}

bool takeCommand(char* line, size_t n) {
    Lock l;
    if (s_cmdSt != CmdSt::ASKED || n == 0) return false;
    strncpy(line, s_cmdLine, n - 1);
    line[n - 1] = 0;
    s_cmdSt = CmdSt::TAKEN;
    return true;
}

void putReply(char* buf, size_t len, bool cut) {
    Lock l;
    if (s_cmdSt != CmdSt::TAKEN) { free(buf); return; }   // 네트워크 태스크가 기다리다 그만뒀다
    s_rep = buf; s_repLen = len; s_repCut = cut;
    s_cmdSt = CmdSt::DONE;
}

void forget()   { Lock l; s_reqForget = true; }
void startWps() { Lock l; s_reqWps = true; }

void setStatusText(const char* text) {
    Lock l;
    strncpy(s_status, text, sizeof(s_status) - 1);
    s_status[sizeof(s_status) - 1] = 0;
}

Info info() { Lock l; return s_info; }

// 시험 중인 펌웨어가 TRIAL_MS 안에 텔레그램에 붙지 못하면 다시 켠다 (정상 표시가 없으니 부트로더가 이전 것으로).
// 화면 태스크가 보므로 네트워크 태스크가 멈춰 있어도 된다
bool restartRequested() {
    if (s_trial && millis() > TRIAL_MS) {
        Serial.println("[net] trial timed out: rolling back");
        if (rollBack()) return true;
    }
    return s_restart;
}

// setup() 맨 앞에서: 업데이트 뒤 시험 중이면 켠 횟수를 세고, 넘으면 바로 되돌린다 (2026-12-05)
void bootCheck() {
    const esp_partition_t* run = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    s_pendingVerify = run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
    if (s_rolledMagic == ROLLED_MAGIC) { s_rolledMagic = 0; s_rolledBack = true; }
    if (s_trialMagic == TRIAL_MAGIC) {
        if (run && run->address == s_prevAddr) {   // 업데이트 전 칸으로 켜졌다: 부트로더가 되돌린 것
            s_trialMagic = 0;
            s_rolledBack = true;
        } else if (++s_trialBoots > TRIAL_BOOTS) {
            Serial.printf("[net] new firmware restarted %lu times without reaching telegram\n", (unsigned long)s_trialBoots);
            if (rollBack()) { delay(100); ESP.restart(); }
        } else {
            s_trial = true;
        }
    } else if (s_pendingVerify) {
        s_trial = true;                           // 부트로더 되돌리기가 있는 보드
    }
}

}  // namespace Net
