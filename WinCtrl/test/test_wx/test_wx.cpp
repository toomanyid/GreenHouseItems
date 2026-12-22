// 기상 기록 읽기 PC 시험 (2026-12-22): 기상청 ASOS 시간 자료 글 표, 거창군 동네예보 JSON
#include "../minitest.h"
#include <string.h>
#include "io_Wx.h"
#include "Clock.h"

static uint32_t at(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi) {
    DateTime t = { y, mo, d, h, mi, 0 };
    return Clock::toSeconds(t);
}

// 2026-12-22 19시 거창(284) 실제 답의 자료 줄 (설명 줄은 줄임)
static const char* KMA =
    "#START7777\n"
    "#--------------------------------------------------------------------------------------------------\n"
    "#  YYMMDDHHMI STN  WD   WS GST  GST  GST     PA     PS PT    PR    TA    TD    HM    PV     RN ...\n"
    "202612221900 284   7  0.9  -9 -9.0   -9 1002.5 1031.3 -9  -9.0   0.8  -2.4  79.0   5.1   -9.0   -9.0   -9.0   -9.0   -9.0   -9.0   -9.0 -9 -9 -                        0   0   -9 -         -9  -9  -9  1590 -9.0 -9.00 -9   0.1 -99.0 -99.0 -99.0 -99.0  -9 -9.0 -9  3 -9\n"
    "#7777END\n";

static void test_kma() {
    WxRec r;
    Wx::clear(r, 0);
    CHECK(Wx::parseKma(KMA, r));
    CHECK(r.time == at(2026, 12, 22, 19, 0));
    CHECK(r.ta == 8 && r.hm == 790 && r.ws == 9 && r.wd == 7);
    CHECK(r.rn == 0);                              // -9.0: 비 없음
    CHECK(r.ca == 0);
    CHECK(r.ss == WX_NONE && r.si == WX_NONE);     // 밤
    CHECK(r.flags == 1 && r.ver == WX_VERSION);
    // 영하 기온과 비
    const char* k2 = "202601151300 284 20 3.2 -9 -9.0 -9 1000.0 1030.0 -9 -9.0 -9.0 -12.0 55.5 1.0 1.5 2.0 -9.0 -9.0 -9.0 -9.0 -9.0 -9 -9 - 7 5 -9 - -9 -9 -9 2000 0.6 1.25 -9 -2.0 -99.0 -99.0 -99.0 -99.0 -9 -9.0 -9 3 -9\n";
    Wx::clear(r, 0);
    CHECK(Wx::parseKma(k2, r));
    CHECK(r.ta == -90 && r.hm == 555 && r.rn == 15 && r.ca == 7 && r.ss == 60 && r.si == 125);
    // 기온 빈 값, 자료 줄 없음
    const char* k3 = "202601151300 284 -9 -9.0 -9 -9.0 -9 -9.0 -9.0 -9 -9.0 -99.0 -99.0 -9.0 -9.0 -9.0\n";
    Wx::clear(r, 0);
    CHECK(Wx::parseKma(k3, r) && r.ta == WX_NONE && r.ws == WX_NONE && r.wd == WX_NONE && r.ca == WX_NONE8);
    Wx::clear(r, 0);
    CHECK(!Wx::parseKma("#START7777\n# 자료 없음\n#7777END\n", r));
    CHECK(!Wx::parseKma("", r));
}

static const char* FC =
    "[{\"calldate\":\"202612222100\",\"basedate\":\"202612222000\",\"nx\":\"77\",\"ny\":\"85\",\"sky\":\"1\",\"t3h\":\"1\",\"r06\":\"강수없음\","
    "\"pop\":\"0\",\"reh\":\"85\",\"pty\":\"0\",\"vec\":\"345\",\"wsd\":\"1.5\",\"tmn\":\"-\",\"tmx\":\"-\",\"officeName\":null},"
    "{\"calldate\":\"202612222200\",\"basedate\":\"202612222000\",\"nx\":\"77\",\"ny\":\"85\",\"sky\":\"4\",\"t3h\":\"-2\",\"r06\":\"강수없음\","
    "\"pop\":\"30\",\"reh\":\"90\",\"pty\":\"0\",\"vec\":\"344\",\"wsd\":\"1.4\",\"tmn\":\"-\",\"tmx\":\"-\",\"officeName\":null}]";

static void test_forecast() {
    WxRec r;
    Wx::clear(r, at(2026, 12, 22, 22, 0));
    CHECK(Wx::parseForecast(FC, r));
    CHECK(r.fcDh == 0 && r.ft == -2 && r.sky == 4 && r.pop == 30 && r.reh == 90 && r.pty == 0 && r.wsd == 14 && r.vec == 344);
    Wx::clear(r, at(2026, 12, 22, 19, 0));         // 가장 가까운 것은 21시 (+2시간)
    CHECK(Wx::parseForecast(FC, r) && r.fcDh == 2 && r.ft == 1 && r.flags == 2);
    Wx::clear(r, at(2026, 12, 22, 12, 0));         // 3시간 넘게 떨어짐
    CHECK(!Wx::parseForecast(FC, r) && r.flags == 0);
    CHECK(!Wx::parseForecast("<html>error</html>", r));
    CHECK(!Wx::parseForecast("[]", r));
}

static void test_text() {
    WxRec r;
    Wx::clear(r, 0);
    CHECK(Wx::parseKma(KMA, r));
    CHECK(Wx::parseForecast(FC, r));
    char b[200];
    Wx::csvLine(r, b, sizeof(b));
    CHECK(strcmp(b, "2026-12-22 19:00,0.8,79.0,0.9,7,0.0,,,0,2,1,1,0,0,85,1.5,345\n") == 0);
    Wx::shortText(r, b, sizeof(b));
    CHECK(strstr(b, "12-22 19시") == b && strstr(b, "0.8도") && strstr(b, "맑음 1도"));
    CHECK(Wx::parseStamp("202602301200", 12) == 0 && Wx::parseStamp("2026122219", 10) == 0);
}

int main() {
    RUN(test_kma);
    RUN(test_forecast);
    RUN(test_text);
    return finish();
}
