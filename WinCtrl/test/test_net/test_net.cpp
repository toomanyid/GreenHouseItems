// 텔레그램 응답 읽기와 메시지 처리 규칙 PC 시험 (2026-12-03)
#include "../minitest.h"
#include <string.h>
#include "io_Json.h"
#include "io_NetRules.h"
#include "io_Out.h"

using namespace NetRules;

static void test_json() {
    const char* s = "{ \"ok\" : true, \"n\": -42, \"a\": [1, {\"x\": \"y\"}, [2,3]], \"o\": {\"p\": {\"q\": \"\\u00e9\\\"\\n\\ud83d\\ude00\"}} }";
    bool b = false; int64_t v = 0; char t[32];
    CHECK(Json::toBool(Json::get(s, "ok"), b) && b);
    CHECK(Json::toInt(Json::get(s, "n"), v) && v == -42);
    CHECK(Json::toStr(Json::get(s, "o.p.q"), t, sizeof(t)));
    CHECK(strcmp(t, "\xC3\xA9\"\n\xF0\x9F\x98\x80") == 0);         // é " 줄바꿈 😀
    const char* a = Json::get(s, "a");
    const char* i0 = Json::first(a);
    CHECK(Json::toInt(i0, v) && v == 1);
    const char* i1 = Json::next(i0);
    CHECK(Json::toStr(Json::get(i1, "x"), t, sizeof(t)) && strcmp(t, "y") == 0);
    const char* i2 = Json::next(i1);
    CHECK(i2 && *i2 == '[' && Json::next(i2) == nullptr);
    CHECK(Json::get(s, "nope") == nullptr && Json::get(s, "o.p.zz") == nullptr);
    CHECK(Json::first("[]") == nullptr);
    char small[4];
    CHECK(!Json::toStr("\"abcdef\"", small, sizeof(small)) && strcmp(small, "abc") == 0);   // 넘치면 잘라 넣고 false
    CHECK(Json::skip("{\"a\": [1, 2") == nullptr);                  // 끝나지 않은 글
}

static void test_parse_update() {
    TgMsg m;
    const char* none = "{\"ok\":true,\"result\":[]}";
    CHECK(!parseUpdate(none, m));
    const char* txt = "{\"ok\":true,\"result\":[{\"update_id\":123456789,\"message\":{\"message_id\":5,"
                      "\"from\":{\"id\":111,\"is_bot\":false,\"first_name\":\"\\uc774\"},\"chat\":{\"id\":111,\"type\":\"private\"},"
                      "\"date\":1700000000,\"text\":\"/status\"}}]}";
    CHECK(parseUpdate(txt, m) && m.updateId == 123456789 && m.chat == 111 && !m.hasFile && strcmp(m.text, "/status") == 0);
    const char* doc = "{\"ok\":true,\"result\":[{\"update_id\":7,\"message\":{\"chat\":{\"id\":-100222},"
                      "\"document\":{\"file_name\":\"firmware.BIN\",\"mime_type\":\"application/octet-stream\","
                      "\"file_id\":\"BQACAgUAAxkBAAM\",\"file_unique_id\":\"x\",\"file_size\":1048576}}}]}";
    CHECK(parseUpdate(doc, m) && m.chat == -100222 && m.hasFile && m.fileSize == 1048576);
    CHECK(strcmp(m.fileName, "firmware.BIN") == 0 && strcmp(m.fileId, "BQACAgUAAxkBAAM") == 0);
    const char* other = "{\"ok\":true,\"result\":[{\"update_id\":8,\"edited_message\":{\"chat\":{\"id\":1}}}]}";
    CHECK(parseUpdate(other, m) && m.updateId == 8 && m.chat == 0);   // 메시지가 아니면 번호만 (넘기려고)
    CHECK(!parseUpdate("{\"ok\":false,\"error_code\":401}", m));
    char path[64];
    CHECK(parseFilePath("{\"ok\":true,\"result\":{\"file_id\":\"a\",\"file_path\":\"documents/file_3.bin\"}}", path, sizeof(path)));
    CHECK(strcmp(path, "documents/file_3.bin") == 0);
}

static void test_decide() {
    TgMsg m = {};
    m.chat = 111;
    strcpy(m.text, "hello");
    CHECK(decide(m, 0, 6000000) == TgAct::TELL_ID);                // 주인을 정하기 전: chat id만 알려 줌
    CHECK(decide(m, 999, 6000000) == TgAct::IGNORE);               // 남의 채팅
    CHECK(decide(m, 111, 6000000) == TgAct::HELP);
    strcpy(m.text, "/status");
    CHECK(decide(m, 111, 6000000) == TgAct::STATUS);
    m.hasFile = true; strcpy(m.fileName, "winctrl_bts_01.13.bin"); m.fileSize = 600000;
    CHECK(decide(m, 111, 6000000) == TgAct::OTA);
    strcpy(m.fileName, "WinCtrl_BTS_01.14.BIN");                 // 대소문자는 가리지 않음
    CHECK(decide(m, 111, 6000000) == TgAct::OTA);
    // 다른 구성이나 이름 없는 펌웨어는 받지 않음 (2026-12-25)
    const char* other[] = { "winctrl_mc_01.00.bin", "firmware.bin", "winctrl.bin", "winctrl_bts.bin", "winctrl_btsx_01.13.bin", "x_winctrl_bts_01.13.bin" };
    for (const char* n : other) { strcpy(m.fileName, n); CHECK(decide(m, 111, 6000000) == TgAct::WRONG_FW); }
    strcpy(m.fileName, "winctrl_bts_01.13.bin");
    CHECK(decide(m, 0, 6000000) == TgAct::TELL_ID);                // 주인이 없으면 파일도 받지 않음
    CHECK(decide(m, 222, 6000000) == TgAct::IGNORE);
    m.fileSize = 7000000;
    CHECK(decide(m, 111, 6000000) == TgAct::TOO_BIG);
    m.fileSize = 1000;
    CHECK(decide(m, 111, 6000000) == TgAct::BAD_FILE);
    m.fileSize = 600000; strcpy(m.fileName, "photo.jpg");
    CHECK(decide(m, 111, 6000000) == TgAct::BAD_FILE);
}

static void test_commands() {
    TgMsg m = {};
    m.chat = 111;
    const char* cmd[] = { "/time", "/time 2026-12-05 16:00", "/raw", "/raw 24", "/log", "/log 3", "/log 12-12 13", "/raw@WinCtrl_001_bot 24", "/err", "/wifi", "/tg", "ERR",
                          "/set", "/set ?", "/set day ?", "/set day 20.0", "/mode", "/mode auto", "/status ?",
                          "/wifi ?", "/tg ?", "/wps ?", "/log ?" };
    for (const char* t : cmd) { strcpy(m.text, t); CHECK(decide(m, 111, 6000000) == TgAct::COMMAND); }
    const char* serialOnly[] = { "/wifi home 1234", "/wifi forget", "/tg token 1:A", "/tg chat 5", "/wps", "/d1", "/d3", "/d", "/d?" };
    for (const char* t : serialOnly) { strcpy(m.text, t); CHECK(decide(m, 111, 6000000) == TgAct::SERIAL_ONLY); }
    const char* help[] = { "/start", "/help", "/d4", "/dd", "", "/?", "?" };
    for (const char* t : help) { strcpy(m.text, t); CHECK(decide(m, 111, 6000000) == TgAct::HELP); }
    strcpy(m.text, "/status@WinCtrl_001_bot");
    CHECK(decide(m, 111, 6000000) == TgAct::STATUS);
    strcpy(m.text, "/raw 24");
    CHECK(decide(m, 999, 6000000) == TgAct::IGNORE);               // 남의 채팅은 명령도 안 받음
    char l[64];
    toCommand("/Raw@WinCtrl_001_bot 24 ", l, sizeof(l));
    CHECK(strcmp(l, "raw 24") == 0);
    toCommand("  time 2026-12-05 16:00", l, sizeof(l));
    CHECK(strcmp(l, "time 2026-12-05 16:00") == 0);
    char s4[4];
    toCommand("/raw 24", s4, sizeof(s4));
    CHECK(strcmp(s4, "raw") == 0);
}

// /set 값 읽기 (2026-12-15)
static void test_parse_values() {
    int32_t v = 0;
    CHECK(parseTenths("20", v) && v == 200);
    CHECK(parseTenths("20.5", v) && v == 205);
    CHECK(parseTenths("-1.5", v) && v == -15);
    CHECK(parseTenths("+0.5", v) && v == 5);
    CHECK(parseTenths("20.50", v) && v == 205);
    CHECK(!parseTenths("20.55", v));
    CHECK(!parseTenths("20.", v));
    CHECK(!parseTenths("abc", v));
    CHECK(!parseTenths("", v));
    CHECK(!parseTenths("20도", v));
    CHECK(parseInt("30", v) && v == 30);
    CHECK(parseInt("-5", v) && v == -5);
    CHECK(!parseInt("3.5", v));
    CHECK(!parseInt("", v));
    CHECK(parseOnOff("ON", v) && v == 1);
    CHECK(parseOnOff("off", v) && v == 0);
    CHECK(parseOnOff("1", v) && v == 1);
    CHECK(parseOnOff("끔", v) && v == 0);
    CHECK(parseOnOff("켬", v) && v == 1);
    CHECK(!parseOnOff("yes", v));
}

static void test_bufout() {
    char b[8];
    BufOut o(b, sizeof(b));
    o.printf("%d", 123);
    o.print("45");
    CHECK(!o.full && o.len == 5 && strcmp(b, "12345") == 0);
    o.println("67");
    CHECK(o.full && o.len == 7 && strcmp(b, "1234567") == 0);  // 넘치면 자르고 끝에 0
    BufOut none(nullptr, 0);
    none.print("x");
    CHECK(none.full && none.len == 0);
}

static void test_url() {
    char o[64];
    CHECK(urlEncode("a b&c=\xEC\x98\xA8", o, sizeof(o)) && strcmp(o, "a%20b%26c%3D%EC%98%A8") == 0);
    char s[6];
    CHECK(!urlEncode("abc def", s, sizeof(s)) && strcmp(s, "abc") == 0);
}

int main() {
    RUN(test_json);
    RUN(test_parse_update);
    RUN(test_decide);
    RUN(test_commands);
    RUN(test_parse_values);
    RUN(test_bufout);
    RUN(test_url);
    return finish();
}
