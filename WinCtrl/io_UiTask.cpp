#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include "io_UiTask.h"
#include "io_Format.h"
#include "io_Sound.h"
#include "app_ControlTask.h"
#include "Settings.h"
#include "Store.h"
#include "dev_Lcd.h"
#include "dev_Encoder.h"
#include "dev_Buzzer.h"
#include "pins.h"
#include "io_Debug.h"
#include "app_TempRegulator.h"
#include "io_Net.h"
#include "io_NetRules.h"
#include "dev_Rtc.h"
#include "Clock.h"
#include "io_Out.h"
#include "app_VarTemp.h"
#include "io_Log.h"
#include "io_ActText.h"
#include <esp_system.h>

namespace {

// ------------------------------------------------------------
//  설정 메뉴 항목
// ------------------------------------------------------------
enum Fmt_ : uint8_t {
    F_TIME,      // 0.5초 단위 시간, 비어 있으면 ---.-s
    F_PCT,       // 위치 백분율, 99.9면 OFF (상한 리밋)
    F_AMPS,      // mA, 0.1A로 보임
    F_MAXRUN,    // 초, -1이면 AUTO
    F_SENS,      // AUTO/OFF + FOUND/NONE
    F_TEMP,      // 0.1도 "28.0C"
    F_OFFSET,    // 0.1도 부호 있음
    F_ONOFF,
    F_HAVE,      // USED/NONE (MC)
    F_NUM,       // 정수 그대로 (시계)
    F_MINP,      // 분, "+30m 08:10" (기준 시각 + 분, 오늘 시각)
    F_MINM,      // 분, "-30m 16:45" (기준 시각 − 분)
    F_OPEN,      // 환기 여는 초, "20s 13%/14%" (창마다 백분율)
    F_MINUTES,   // 분, "3m"
    F_TIME2      // 0.01초 단위 시간 "0.42s" (하강 흘러내림, 2026-12-10)
};

struct FieldDef {
    const char* name;
    int32_t     min, max, step;
    uint8_t     fmt;
};

// 창 설정 10개 (2026-12-10 DRIFT DN 추가. 스펙 7절, 2026-11-22. 원점 센서 사용은 2026-11-28에 HARDWARE로 옮김). 시간은 bottom 기준: UP bottom→top, DOWN top→bottom, HOME bottom→home
const uint8_t CAL_PAGES = 8;    // 측정 결과 장 수 (2026-12-10: 두 번째 상승, 하강 흘러내림 더함)

enum WinField : uint8_t {
    W_UP, W_DOWN, W_HOMETIME, W_BACKOFF, W_LIMIT, W_IMAXUP, W_IMAXDN,
    W_MAXRUN, W_LINK, W_DRIFT, W_COUNT
};
const FieldDef WIN_FIELDS[W_COUNT] = {
    { "UP TIME",   RANGE_TIME_MIN, RANGE_TIME_MAX, CS_STEP, F_TIME },
    { "DOWN TIME", RANGE_TIME_MIN, RANGE_TIME_MAX, CS_STEP, F_TIME },
    { "HOME TIME", 0, RANGE_HOME_MAX, CS_STEP, F_TIME },
    { "BACKOFF",   0, RANGE_BACKOFF_MAX, CS_STEP, F_TIME },
    { "LIMIT",     PCT_MIN, PCT_MAX, PCT_STEP, F_PCT },
    { "I MAX UP",  RANGE_IMAX_MIN, RANGE_IMAX_MAX, 100, F_AMPS },
    { "I MAX DN",  RANGE_IMAX_MIN, RANGE_IMAX_MAX, 100, F_AMPS },
    { "MAX RUN",   RANGE_MAXRUN_MIN, RANGE_MAXRUN_MAX, 1, F_MAXRUN },
    { "LINK",      0, 1, 1, F_ONOFF },
    { "DRIFT DN",  0, RANGE_DRIFT_MAX, 1, F_TIME2 },   // 하강 흘러내림, 측정으로 채워짐 (2026-12-10)
};

enum TempField : uint8_t {
    T_SET, T_4, T_20, T_OFFSET, T_VENTEXP, T_COUNT
};
// 옛 온도제어의 항목(불감대, 판단 주기, 단계, 기울기 구간, 내다보기)은 2026-12-04에 뺐다 (값은 저장 모양에만 남음)
const FieldDef TEMP_FIELDS[T_COUNT] = {
    { "T SET",      0, 500, 5, F_TEMP },
    { "T AT 4MA",   -500, 500, 5, F_TEMP },
    { "T AT 20MA",  0, 1500, 5, F_TEMP },
    { "T OFFSET",   -50, 50, 1, F_OFFSET },
    { "VENT EXP",   RANGE_VENTEXP_MIN, RANGE_VENTEXP_MAX, 1, F_NUM },   // 환기량 모양, 0 = 개도 그대로 (2026-12-22)
};

// 제품 구성 (2026-11-28). 기본 구성은 모두 없음/끔
enum HwField : uint8_t { HW_MC, HW_HOME1, HW_HOME2, HW_TSENS, HW_COUNT };
const FieldDef HW_FIELDS[HW_COUNT] = {
    { "MAIN MC",      0, 1, 1, F_HAVE },
    { "W1 HOME SENS", 0, 1, 1, F_SENS },
    { "W2 HOME SENS", 0, 1, 1, F_SENS },
    { "T SENSOR",     0, 1, 1, F_SENS },
};

// 시계 (RTC DS3231, 2026-11-28). 저장하면 초는 0으로 RTC에 넣는다
enum ClockField : uint8_t { C_YEAR, C_MONTH, C_DAY, C_HOUR, C_MIN, C_COUNT };
const FieldDef CLOCK_FIELDS[C_COUNT] = {
    { "YEAR",   Clock::YEAR_MIN, Clock::YEAR_MAX, 1, F_NUM },
    { "MONTH",  1, 12, 1, F_NUM },
    { "DAY",    1, 31, 1, F_NUM },
    { "HOUR",   0, 23, 1, F_NUM },
    { "MINUTE", 0, 59, 1, F_NUM },
};

enum SoundField : uint8_t { S_CLICK, S_ALARM, S_COUNT };
const FieldDef SOUND_FIELDS[S_COUNT] = {
    { "CLICK SOUND", 0, 1, 1, F_ONOFF },
    { "ALARM SOUND", 0, 1, 1, F_ONOFF },
};

// 변온관리 (2026-12-06 사용자 결정). 하루 순서대로. 기본값은 SettingsRules::defaultsVar
enum VarField : uint8_t {
    V_RISE, V_SET, V_AM, V_AMEARLY, V_AMOPEN, V_AMDROP, V_AMHOLD, V_DAY,
    V_PM, V_PMOPEN, V_PMDROP, V_PMHOLD, V_EVE, V_MINT, V_COUNT
};
const FieldDef VAR_FIELDS[V_COUNT] = {
    { "SUNRISE +", 0, RANGE_VT_MIN_MAX, RANGE_VT_MIN_STEP, F_MINP },     // 계산한 일출 + 분 = 해 드는 때
    { "SUNSET -",  0, RANGE_VT_MIN_MAX, RANGE_VT_MIN_STEP, F_MINM },     // 계산한 일몰 − 분 = 밤 시작
    { "AM VENT",   0, RANGE_VT_MIN_MAX, RANGE_VT_MIN_STEP, F_MINP },     // 보정 일출 + 분
    { "AM EARLY",  RANGE_TEMP_MIN, RANGE_TEMP_MAX, 5, F_TEMP },          // 이 온도면 오전 환기를 앞당김
    { "AM OPEN",   RANGE_VT_OPEN_MIN, RANGE_VT_OPEN_MAX, 1, F_OPEN },
    { "AM DROP",   RANGE_VT_DROP_MIN, RANGE_VT_DROP_MAX, 5, F_TEMP },
    { "AM TIME",   RANGE_VT_HOLD_MIN, RANGE_VT_HOLD_MAX, 1, F_MINUTES },
    { "DAY TEMP",  RANGE_TEMP_MIN, RANGE_TEMP_MAX, 5, F_TEMP },
    { "PM VENT",   0, RANGE_VT_MIN_MAX, RANGE_VT_MIN_STEP, F_MINM },     // 보정 일몰 − 분
    { "PM OPEN",   RANGE_VT_OPEN_MIN, RANGE_VT_OPEN_MAX, 1, F_OPEN },
    { "PM DROP",   RANGE_VT_DROP_MIN, RANGE_VT_DROP_MAX, 5, F_TEMP },
    { "PM TIME",   RANGE_VT_HOLD_MIN, RANGE_VT_HOLD_MAX, 1, F_MINUTES },
    { "EVE TEMP",  RANGE_TEMP_MIN, RANGE_TEMP_MAX, 5, F_TEMP },
    { "VENT MIN",  RANGE_TEMP_MIN, RANGE_TEMP_MAX, 5, F_TEMP },          // 이 아래면 환기하지 않음
};

const char* const TOP_ITEMS[] = {
    "HARDWARE", "WINDOW 1", "WINDOW 2", "CALIBRATE", "TEMP CONTROL", "VAR TEMP", "DIAG", "SOUND", "ERROR LOG",
    "INFO", "CLOCK", "WIFI", "EXIT"
};
const uint8_t TOP_COUNT = 13;
const uint8_t TOP_VAR = 5;          // 변온관리에서 누른 채 왼쪽으로 바로 가는 곳

// NOTICE: 켤 때의 경고 화면들. 짧게 누를 때마다 다음 장, 마지막 장에서 누르면 MAIN
enum class Screen : uint8_t { SPLASH, NOTICE, MAIN, MENU };
enum NoticePage : uint8_t { NP_MC = Fmt::BASIC_MC, NP_HOME = Fmt::BASIC_HOME, NP_TEMP = Fmt::BASIC_TEMP, NP_MOTOR };

enum class Level : uint8_t {
    TOP, LIST, EDIT, CAL_SELECT, CAL_CONFIRM, CAL_RUN, CAL_RESULT, CAL_SAVE, DIAG, LOG, INFO, WIFI, MSG
};

enum class ListKind : uint8_t { WIN, TEMP, SOUND, HW, CLOCK, VAR };

// 텔레그램·시리얼 /set 항목 (2026-12-15 사용자 결정). 메뉴의 같은 항목(목록, 번호)을 그대로 쓴다.
// 바꿀 수 있는 것은 온도, 변온관리, 소리뿐. 창 설정과 구성(HARDWARE)은 보기만: 멀리서 잘못 넣으면
// 창이 리밋까지 못 가거나 과부하를 놓칠 수 있고 현장에서만 고칠 수 있다
struct SetKey {
    const char* key;
    ListKind    list;
    uint8_t     idx;
    bool        remote;      // 명령으로 바꿀 수 있음
    const char* name;        // 목록에 보일 짧은 이름
    const char* desc;        // /set 키 ? 에 보일 설명
};
const SetKey SET_KEYS[] = {
    { "set",     ListKind::TEMP, T_SET,     true,  "설정 온도",        "자동 모드의 목표 온도" },
    { "t4",      ListKind::TEMP, T_4,       true,  "4mA 온도",         "온도 센서 4mA일 때 온도 (센서 환산)" },
    { "t20",     ListKind::TEMP, T_20,      true,  "20mA 온도",        "온도 센서 20mA일 때 온도 (센서 환산)" },
    { "offset",  ListKind::TEMP, T_OFFSET,  true,  "온도 보정",        "읽은 온도에 더하는 값" },
    { "ventexp", ListKind::TEMP, T_VENTEXP, true,  "환기량 모양",      "개도에 대한 환기량 모양. 0은 개도 그대로, 양수는 조금 열어도 환기가 큼(53이면 개도 30%에 약 80%)" },
    { "rise",    ListKind::VAR,  V_RISE,    true,  "일출 +분",         "해 드는 때 = 계산한 일출 + 분. 아침(MOR) 시작" },
    { "sunset",  ListKind::VAR,  V_SET,     true,  "일몰 -분",         "밤 시작 = 계산한 일몰 - 분" },
    { "amvent",  ListKind::VAR,  V_AM,      true,  "오전 환기 +분",    "오전 환기 시각 = 해 드는 때 + 분" },
    { "amearly", ListKind::VAR,  V_AMEARLY, true,  "아침 온도",        "아침 목표. 이 온도에 닿으면 오전 환기를 앞당김" },
    { "amopen",  ListKind::VAR,  V_AMOPEN,  true,  "오전 여는 초",     "오전 환기 때 두 창을 home에서 여는 초" },
    { "amdrop",  ListKind::VAR,  V_AMDROP,  true,  "오전 닫는 하강",   "오전 환기: 열 때보다 이만큼 떨어지면 닫음" },
    { "amtime",  ListKind::VAR,  V_AMHOLD,  true,  "오전 여는 분",     "오전 환기: 다 연 뒤 열어 두는 분" },
    { "day",     ListKind::VAR,  V_DAY,     true,  "낮 온도",          "낮(DAY)과 오후 환기 때 목표 온도" },
    { "pmvent",  ListKind::VAR,  V_PM,      true,  "오후 환기 -분",    "오후 환기 시각 = 밤 시작 - 분" },
    { "pmopen",  ListKind::VAR,  V_PMOPEN,  true,  "오후 여는 초",     "오후 환기 때 두 창을 home에서 여는 초" },
    { "pmdrop",  ListKind::VAR,  V_PMDROP,  true,  "오후 닫는 하강",   "오후 환기: 열 때보다 이만큼 떨어지면 닫음" },
    { "pmtime",  ListKind::VAR,  V_PMHOLD,  true,  "오후 여는 분",     "오후 환기: 다 연 뒤 열어 두는 분" },
    { "eve",     ListKind::VAR,  V_EVE,     true,  "저녁 온도",        "저녁(EVE) 목표 온도" },
    { "ventmin", ListKind::VAR,  V_MINT,    true,  "환기 하한",        "환기를 시작할 때 이 온도 아래면 하지 않음" },
    { "click",   ListKind::SOUND, S_CLICK,  true,  "엔코더 소리",      "엔코더를 돌릴 때 소리" },
    { "alarm",   ListKind::SOUND, S_ALARM,  true,  "경고음",           "에러, 경고 때 소리" },
    { "mc",      ListKind::HW,   HW_MC,     false, "주 MC",            "주 MC 사용 (HARDWARE)" },
    { "tsensor", ListKind::HW,   HW_TSENS,  false, "온도 센서",        "온도 센서 사용 (HARDWARE)" },
};
const uint8_t SET_KEY_COUNT = sizeof(SET_KEYS) / sizeof(SET_KEYS[0]);
// 창 항목: w1.up 처럼 앞에 w1. 또는 w2. (모두 보기만)
struct SetWinKey { const char* key; uint8_t idx; const char* name; };
const SetWinKey SET_WIN_KEYS[] = {
    { "up", W_UP, "상승 시간" }, { "down", W_DOWN, "하강 시간" }, { "home", W_HOMETIME, "원점 시간" },
    { "backoff", W_BACKOFF, "되내림" }, { "limit", W_LIMIT, "상한 리밋" }, { "imaxup", W_IMAXUP, "상승 I MAX" },
    { "imaxdn", W_IMAXDN, "하강 I MAX" }, { "maxrun", W_MAXRUN, "최대 구동" }, { "link", W_LINK, "LINK" },
    { "drift", W_DRIFT, "하강 흘러내림" },
};
const uint8_t SET_WIN_KEY_COUNT = sizeof(SET_WIN_KEYS) / sizeof(SET_WIN_KEYS[0]);
// 찾은 항목
struct SetRef {
    ListKind    list;
    uint8_t     win, idx;
    bool        remote;
    char        key[16];
    const char* name;
    const char* desc;
};

// 평소 화면에서 고른 항목이 곧 모드다 (스펙 7절). VAR 변온관리, TEMP 자동(설정 온도 하나), 나머지는 수동.
// 누른 채 돌리기로 변온관리 ↔ 자동 ↔ 수동 (2026-12-06)
enum class Item : uint8_t { TEMP, SYNC, W1, W2, VAR };
// 저장하는 값: 자동 0, 위치 동기 1, 변온관리 2. 개별 항목은 위치 동기로 돌아가므로 1로 저장.
// 저장한 것이 없으면 변온관리 (2026-12-06)
const uint8_t SAVED_TEMP = 0, SAVED_SYNC = 1, SAVED_VAR = 2;   // SYNC = 개별 화면의 1+2(둘 다)

// 온도 화면에서 돌려 바꾸는 값: 자동은 설정 온도, 변온관리는 지금 단계의 온도 (밤에는 없음)
enum EditField : uint8_t { EF_NONE, EF_SET, EF_AMEARLY, EF_DAY, EF_EVE };

enum class Glyphs : uint8_t { NONE, BIG, WIDE };

const uint32_t LCD_RETRY_MS = 5000;
const uint32_t MSG_MS = 2000;

// ------------------------------------------------------------
class Ui {
public:
    void begin(Model model, const Settings& s, const ErrorLog& log, uint16_t bootCount,
               const char* date, const char* time);
    void tick();

private:
    // 입력
    void readInput(uint32_t now);
    void onShort(uint32_t now);
    void onLong(uint32_t now);
    void onPressTurn(const EncStep* st, uint8_t n, uint32_t now);
    void pressStep(int8_t dir, uint32_t now);
    void onSteps(const EncStep* st, uint8_t n, uint32_t now);
    int32_t stepSize(int32_t base, uint32_t intervalMs) const;

    // 평소 화면
    void mainShort(uint32_t now);
    void mainSteps(const int8_t* dirs, const uint32_t* gaps, uint8_t n, uint32_t now);
    void mainTick(uint32_t now);
    void drawMain();
    void drawSmall();
    void drawBig();
    void bigDecimal(int8_t digit);
    void drawWide();
    void useGlyphs(Glyphs g);
    bool hasTemp() const { return _st.temp.found; }
    bool anyMoving() const;
    bool anyFault() const;
    void debugLog(uint32_t now);
    // 시계와 제어 성적 (개발 시험용, 2026-11-28)
    void syncClock(uint32_t now);
    bool clockNow(uint32_t now, DateTime& t) const;
    uint32_t stampNow(uint32_t now, bool& rtc) const;
    void saveClockField(uint32_t now);
    void statsTick(uint32_t now);
    void printStamp(Out& o, uint32_t stamp) const;
public:
    bool serialCommand(const char* line);
    bool command(const char* line, Out& o);     // 시리얼과 텔레그램이 같이 쓰는 명령 (2026-12-05)
    void remoteCommand();                       // 텔레그램이 맡긴 명령을 처리해 답을 넘긴다
    void notifyError(uint8_t window, Cause c, uint32_t time);   // 새 에러를 텔레그램으로
private:
    // /set, /mode, 명령 뒤 '?' (2026-12-15)
    const char* _cmdSrc = "시리얼";             // 지금 명령을 보낸 곳 (로그용)
    bool cmdHelp(const char* w, Out& o) const;
    bool findSetKey(const char* key, SetRef& r) const;
    void setLine(const SetRef& r, Out& o) const;
    void setValueText(const SetRef& r, int32_t v, char* out, size_t n) const;
    void setHelp(const SetRef& r, Out& o) const;
    void cmdSet(const char* arg, Out& o);
    void cmdMode(const char* arg, Out& o, uint32_t now);
    Rtc      _rtc;
    bool     _clockOk = false;
    uint32_t _clockBase = 0, _clockMs = 0, _clockSyncMs = 0;
    mutable DateTime _clkEdit = {};   // 메뉴에서 고치는 중인 시각
    uint32_t _secMs = 0;
    uint32_t _statusTextMs = 0;
    uint32_t _recDropSeen = 0;
    // 동작 로그 (2026-12-12): 제어 쪽 이벤트를 글로 바꾸고, 모인 줄을 2초 안에 플래시에 쓴다
    void logTick(uint32_t now);
    void logFlush();
    void logBoot();
    uint32_t _logMs = 0;
    uint32_t _actDropSeen = 0;
    TempRecPack _recPack;           // 10초 단계를 30초 기록으로
    bool     _menuTimeout = false;
    // 온도제어의 10초 단계를 제어 태스크에서 받아 30초로 모아 플래시에 남긴다 (2026-12-12, 전에는 10초 그대로)
    void drainRecs();
    void logDecision(const TempRec& r) const;
    Status   _dbgPrev = {};
    bool     _dbgHave = false;
    uint32_t _dbgLastSt = 0;
    Cause warnFor(uint8_t w) const;
    bool errorScreen() const;
    Cause tempWarnOnly() const;
    bool alarmOn() const;
    void logLcd(const char* what) const;
    void ackOne();
    void selectItem(Item it, bool user, uint32_t now);
    void sendMode();
    bool canMove(uint8_t w) const;
    uint8_t syncMask() const;
    pct_t startPct(uint8_t w) const;
    void cancelEdit();
    void commitPos(uint32_t now);
    void commitTemp();
    EditField tempField() const;
    int16_t* tempFieldPtr(Settings& s, EditField f) const;
    bool tempMode() const { return _item == Item::TEMP || _item == Item::VAR; }
    bool vtDay(VtDay& d, const VarTempSettings& v) const;   // 오늘 해 시각 (시계가 없으면 false)

    // 설정 메뉴
    void enterMenu(uint32_t now);
    void enterVarMenu(uint32_t now);
    void exitMenu();
    void menuShort(uint32_t now);
    void menuSteps(const int8_t* dirs, const uint32_t* gaps, uint8_t n, uint32_t now);
    void menuTick(uint32_t now);
    void drawMenu();
    uint8_t listCount() const;
    const FieldDef& field(uint8_t i) const;
    int32_t getField(const Settings& s, uint8_t i) const;
    void    setField(Settings& s, uint8_t i, int32_t v) const;
    void    fmtField(char* out, uint8_t i, int32_t v) const;
    static const FieldDef& fieldOf(ListKind k, uint8_t i);
    int32_t getFieldOf(ListKind k, uint8_t win, const Settings& s, uint8_t i) const;
    void    setFieldOf(ListKind k, uint8_t win, Settings& s, uint8_t i, int32_t v) const;
    void    fmtFieldOf(ListKind k, uint8_t win, char* out, uint8_t i, int32_t v) const;
    int32_t stepField(uint8_t i, int32_t v, int8_t dir, int32_t mul, bool& bumped) const;
    void    saveField(uint32_t now);
    void    message(const char* l0, const char* l1, uint32_t now, bool waitPress, Level next);
    void    header(char* out, const char* left, uint16_t idx, uint16_t total) const;
    bool    sensorActive(uint8_t w, const Settings& s) const;
    void    saveCalibration(uint32_t now);
    void    pushSettings(uint8_t timesMask, uint8_t calMask);

    // 공통
    void consumeEvents(uint32_t now);
    void drawEstop();
    void drawSplash();
    void drawNotice();
    void buildNotices();
    void nextNotice();

    Lcd      _lcd;
    Encoder  _enc;
    Buzzer   _bz;
    Sound    _snd;

    Model    _model = Model::W300;
    Settings _s = {};
    ErrorLog _log;
    uint16_t _boot = 0;
    char     _dateLine[17] = {};
    char     _time[9] = {};
    Status   _st = {};
    WinState _prevState[2] = { WinState::IDLE, WinState::IDLE };
    uint32_t _seenEvents = 0;
    bool     _logDirty = false;

    Screen   _screen = Screen::SPLASH;
    uint32_t _startMs = 0;
    bool     _bootSoundDone = false;
    uint8_t  _noticeMask = 0;       // 모터 정보 없음 경고에 보일 창
    uint8_t  _notice[4] = {};       // 보일 경고 장 (NoticePage)
    uint8_t  _noticeN = 0;
    uint8_t  _noticeIdx = 0;
    bool     _noticeBasic = false;  // 구성 경고를 보임: 다 넘기면 확인을 저장

    // 입력 상태
    bool     _btnDown = false;
    uint32_t _btnSince = 0;
    bool     _longFired = false;
    bool     _wakeOnly = false;
    bool     _pressTurned = false;  // 누른 채 돌렸음: 뗄 때 짧게 누르기와 3초 누르기로 보지 않음
    int8_t   _pressTurnSum = 0;
    bool     _pressSwitched = false; // 누른 채 돌려 모드를 바꿨음
    uint32_t _quietUntil = 0;       // 모드 전환 뒤 뗀 때부터 이때까지 입력 무시
    uint32_t _lastInputMs = 0;
    bool     _backlight = true;
    bool     _dark = false;       // 조작이 없고 알릴 것도 없어 꺼져 있음 (첫 조작은 화면만 켬)
    bool     _alarmWas = false;
    uint32_t _alarmSince = 0;
    uint8_t  _blMode = 0xFF;      // 시리얼 확인용: 0 꺼짐, 1 켜짐, 2 깜빡임
    int8_t   _pendDir = 0;
    Fmt::Zigzag _zigzag;
    uint32_t _snapUntil = 0;      // 위치 입력이 1.0에 닿아 잠깐 멈춤
    uint8_t  _posRun = 0;         // 위치 입력 가속: 같은 방향으로 이어 돌린 칸 수
    int8_t   _posRunDir = 0;
    bool     _zigMute = false;    // 지그재그 판정 뒤: 엔코더가 잠깐 멈출 때까지 칸을 버림
    uint32_t _zigLastMs = 0;
    uint32_t _pendMs = 0;
    uint32_t _lastLcdInit = 0;
    bool     _lcdOk = true;          // 지난 주기에 화면 통신이 됐는지

    // 평소 화면
    Item     _item = Item::SYNC;
    bool     _tempFallback = false;      // 온도 센서가 없어 잠시 수동으로 와 있음
    uint8_t  _savedItem = SAVED_VAR;
    int8_t   _modeSent = -1;      // 제어 쪽에 알린 모드 (TEMP_MODE_*)
    bool     _editTemp = false;
    int16_t  _editSetT = 0;
    EditField _editField = EF_NONE;
    bool     _editPos = false;
    uint8_t  _editMask = 0;       // 입력 중인 창 (비트 0, 1)
    pct_t    _edit[2] = { 0, 0 };
    pct_t    _editBase[2] = { 0, 0 };
    uint32_t _editMs = 0;
    Glyphs   _glyphs = Glyphs::NONE;
    Fmt::WideSlots _wide = { { -1, -1, -1, -1 } };
    bool     _jobPending = false;
    Job      _pendingJob = {};
    bool     _settingsPending = false;
    uint8_t  _pendTimes = 0, _pendCal = 0;

    // 설정 메뉴
    Level    _lv = Level::TOP;
    uint8_t  _top = 0;
    bool     _menuDirect = false;   // 변온관리에서 바로 들어옴: BACK이면 메뉴를 나간다
    mutable uint32_t _sunDayNo = 0xFFFFFFFF;   // 오늘 계산한 일출·일몰 (메뉴 표시용, 하루 한 번 계산)
    mutable VtDay _sunDay = {};
    ListKind _list = ListKind::WIN;
    uint8_t  _listWin = 0;
    uint8_t  _idx = 0;
    int32_t  _val = 0;
    uint8_t  _page = 0;
    uint8_t  _calWin = 0;
    bool     _calSeen = false;
    uint32_t _calStartMs = 0;
    CalStatus _calRes = {};
    bool     _calYes = true;
    char     _msg0[17] = {}, _msg1[17] = {};
    uint32_t _msgUntil = 0;
    bool     _msgWait = false;
    Level    _msgNext = Level::TOP;
};

Ui s_ui;

void uiLoop(void*) {
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        s_ui.tick();
        vTaskDelayUntil(&last, pdMS_TO_TICKS(UI_PERIOD_MS));
    }
}

// ============================================================
void Ui::begin(Model model, const Settings& s, const ErrorLog& log, uint16_t bootCount,
               const char* date, const char* time) {
    _model = model;
    _s = s;
    _log = log;
    _boot = bootCount;
    Fmt::buildDate(_dateLine, date, time);
    strncpy(_time, time, 8);
    _time[8] = 0;

    _bz.begin(PIN_BUZZER);
    _snd.begin(&_bz);
    _snd.setOptions(s.clickSound, s.alarmSound);
    _enc.begin(PIN_ENC_A, PIN_ENC_B, PIN_ENC_SW);
    _lcd.begin(PIN_LCD_SDA, PIN_LCD_SCL);
    logLcd("begin");
    // RTC (LCD와 같은 I2C), 온도제어 30초 기록(플래시 3일), 동작 로그
    ActLog::begin();
    _rtc.begin();
    syncClock(millis());
    Store::rawBegin();
    Store::logBegin();
    logBoot();
    {
        char token[64];
        int64_t owner;
        Store::loadBot(token, sizeof(token), owner);
        Net::begin(token, owner);
    }
    _startMs = millis();
    _lastInputMs = _startMs;
    _lastLcdInit = _startMs;
    _screen = Screen::SPLASH;
    drawSplash();
    _lcd.flush();

    // 전원 켤 때: 미확인 고장은 고장 상태로, 원점 센서 에러 기록은 센서 판단에 쓴다 (스펙 11절)
    bool history[2] = { false, false };
    bool restored[2] = { false, false };
    for (uint8_t i = 0; i < _log.count(); i++) {
        const ErrorEntry& e = _log.at(i);
        if (e.window < 1 || e.window > 2) continue;
        uint8_t w = (uint8_t)(e.window - 1);
        if (e.cause == Cause::HOME_SENSOR) history[w] = true;
        if (!e.acked && isStopCause(e.cause) && !restored[w]) {     // 과전류만 고장으로 시작
            Alert a = { AlertType::RESTORE_FAULT, w, e.cause };
            ControlTask::sendAlert(a);
            restored[w] = true;
        }
    }
    for (uint8_t w = 0; w < 2; w++) {
        if (history[w]) {
            Alert a = { AlertType::SENSOR_HISTORY, w, Cause::HOME_SENSOR };
            ControlTask::sendAlert(a);
        }
    }
    // 마지막으로 고른 항목으로 시작한다. 수동이었으면 수동으로 (스펙 7절)
    _savedItem = Store::loadUiItem(SAVED_VAR);
    _item = _savedItem == SAVED_TEMP ? Item::TEMP : (_savedItem == SAVED_VAR ? Item::VAR : Item::SYNC);
    sendMode();
    ControlTask::getStatus(_st);
    _seenEvents = _st.eventCount;
    xTaskCreatePinnedToCore(uiLoop, "ui", 8192, nullptr, 2, nullptr, 0);
}

static void fmtFixed(char* out, size_t n, int32_t v, int32_t div, bool none);

static const char* resetText() {
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "전원 켜짐 (또는 리셋 버튼, USB 시리얼 연결)";
    case ESP_RST_EXT:      return "리셋 핀";
    case ESP_RST_SW:       return "펌웨어가 스스로 다시 켬";
    case ESP_RST_PANIC:    return "프로그램 오류로 죽음";
    case ESP_RST_INT_WDT:  return "워치독 (인터럽트 멈춤)";
    case ESP_RST_TASK_WDT: return "워치독 (태스크 멈춤)";
    case ESP_RST_WDT:      return "워치독";
    case ESP_RST_BROWNOUT: return "전압이 떨어짐 (브라운아웃)";
    default:               return "모름";
    }
}

// 켤 때: 왜 켜졌는지, 앞서 언제까지 돌고 있었는지, 지금 설정 (원인을 나중에 찾을 수 있게)
void Ui::logBoot() {
    const char* build = "";
#if defined(WINCTRL_BENCH)
    build = " BENCH";
#elif defined(WINCTRL_UISIM)
    build = " UISIM";
#endif
    ActLog::add(ActLog::SYS, "==== 켜짐 #%u: %s %02u.%02u%s (%s %s), 모델 %s", (unsigned)_boot, PRODUCT_NAME,
                FW_VERSION_MAJOR, FW_VERSION_MINOR, build, __DATE__, __TIME__, _model == Model::W50 ? "50W" : "300W");
    ActLog::add(ActLog::SYS, "켜진 이유: %s", resetText());
    uint32_t last = 0;
    Store::rawEach(1, [](const TempRec& r, void* p) { *(uint32_t*)p = r.time; }, &last);
    if (last && !(last & TEMP_REC_UPTIME)) {
        DateTime t = Clock::fromSeconds(last);
        ActLog::add(ActLog::SYS, "마지막 온도 기록: %04u-%02u-%02u %02u:%02u:%02u", t.year, t.month, t.day, t.hour, t.minute, t.second);
    }
    if (!_clockOk) ActLog::add(ActLog::SYS, "시계 없음 (RTC %s)", _rtc.present() ? "시각 잃음" : "응답 없음");
    if (!_lcd.ok()) ActLog::add(ActLog::SYS, "화면 응답 없음");
    for (uint8_t i = 0; i < 2; i++) {
        const WindowSettings& w = _s.win[i];
        char up[12], dn[12], hm[12], dr[12], lim[12], iu[12], id[12];
        fmtFixed(up, sizeof(up), w.upTime, 100, w.upTime < 0);
        fmtFixed(dn, sizeof(dn), w.downTime, 100, w.downTime < 0);
        fmtFixed(hm, sizeof(hm), w.homeTime, 100, w.homeTime < 0);
        fmtFixed(dr, sizeof(dr), w.driftDn, 100, false);
        fmtFixed(lim, sizeof(lim), w.limitPct, 10, false);
        fmtFixed(iu, sizeof(iu), w.iMaxUp / 100, 10, w.iMaxUp < 0);
        fmtFixed(id, sizeof(id), w.iMaxDn / 100, 10, w.iMaxDn < 0);
        ActLog::add(i ? ActLog::WIN2 : ActLog::WIN1, "설정: 상승 %s 하강 %s 원점 %s 흘러내림 %s초, 리밋 %s%%, I MAX %s/%sA, 원점 센서 %s, LINK %s",
                    up, dn, hm, dr, lim, iu, id, w.homeSensAuto ? "자동" : "끔", w.link ? "켬" : "끔");
    }
    char st[12];
    fmtFixed(st, sizeof(st), _s.temp.setT, 10, false);
    ActLog::add(ActLog::SYS, "설정: MC %s, 온도 센서 %s, 설정 온도 %s도, 확인 안 한 에러 %s", _s.relayUse ? "있음" : "없음",
                _s.temp.sensorAuto ? "자동" : "끔", st, _log.hasUnacked() ? "있음" : "없음");
}

void Ui::logFlush() {
    static char buf[2048];
    bool any = false;
    size_t n = 0, k;
    char line[ActLog::OUT_MAX];
    for (;;) {
        k = ActLog::pop(line, sizeof(line));
        if (k && Dbg::on(Dbg::ACTION)) Serial.printf("[log] %s", line);
        if (n && (!k || n + k > sizeof(buf))) {
            any = true;
            if (!Store::logAppend(buf, n)) Serial.println("[log] flash write FAILED");
            n = 0;
        }
        if (!k) break;
        memcpy(buf + n, line, k);
        n += k;
    }
    // 모아 둔 온도 기록도 같이 쓴다: 동작이 있던 때는 꺼진 시각을 더 가깝게 알 수 있다 (2026-12-12)
    if (any && !Store::rawFlush()) Serial.println("[raw] flash write FAILED");
}

void Ui::logTick(uint32_t now) {
    ActEvent e;
    char t[ActLog::LINE_MAX_ + 8];
    while (ControlTask::popAct(e)) {
        ActText::format(e, t, sizeof(t));
        if (e.win < 2) {
            // 센서 선이 떨리면 쏟아지므로 창의 다른 줄과 갈래를 나눈다
            if (e.act == Act::SENSOR) ActLog::addAt(e.ms, ActLog::INPUT_, "W%u %s", (unsigned)(e.win + 1), t);
            else ActLog::addAt(e.ms, e.win ? ActLog::WIN2 : ActLog::WIN1, "%s", t);
            continue;
        }
        ActLog::Cat c = ActLog::TEMP;
        if (e.act == Act::ESTOP || e.act == Act::MC || e.act == Act::TEMP_SENS) c = ActLog::INPUT_;
        else if (e.act == Act::BOOT || e.act == Act::LATE || e.act == Act::QUEUE_FULL) c = ActLog::SYS;
        ActLog::addAt(e.ms, c, "%s", t);
        if (ActLog::count() >= ActLog::RING * 2 / 3) logFlush();
    }
    uint32_t d = ControlTask::actDropped();
    if (d != _actDropSeen) {
        ActLog::add(ActLog::SYS, "동작 이벤트 %lu개를 놓침 (화면 태스크가 밀림)", (unsigned long)(d - _actDropSeen));
        _actDropSeen = d;
    }
    uint8_t n = ActLog::count();
    if (n == 0) { _logMs = now; return; }
    if (now - _logMs >= 2000 || n >= ActLog::RING / 2) { _logMs = now; logFlush(); }
}

bool Ui::anyMoving() const {
    return isMovingState(_st.win[0].state) || isMovingState(_st.win[1].state);
}

bool Ui::anyFault() const {
    return _st.win[0].state == WinState::FAULT || _st.win[1].state == WinState::FAULT;
}

// 그 창 줄에 보일 미확인 경고. 가장 최근 것, 공통(MC)은 두 창 모두. 온도 센서 에러는 빼고 (스펙 7절)
Cause Ui::warnFor(uint8_t w) const {
    Cause c = Cause::NONE;
    for (uint8_t i = 0; i < _log.count(); i++) {
        const ErrorEntry& e = _log.at(i);
        if (e.acked || isStopCause(e.cause) || e.cause == Cause::TEMP_LOST || e.cause == Cause::TEMP_BAD) continue;
        if (e.window == w + 1 || e.window == 0) c = e.cause;
    }
    return c;
}

// 경고 화면으로 바꿀 고장이나 에러가 있는지. 온도 센서 에러도 확인할 때까지 보인다 (2026-12-12, 전에는 --.-C로만)
bool Ui::errorScreen() const {
    return anyFault() || _log.hasUnacked();
}

// 창 경고와 고장은 없고 온도 센서 에러만 미확인이면 그 원인
Cause Ui::tempWarnOnly() const {
    if (anyFault()) return Cause::NONE;
    Cause c = Cause::NONE;
    for (uint8_t i = 0; i < _log.count(); i++) {
        const ErrorEntry& e = _log.at(i);
        if (e.acked) continue;
        if (e.cause != Cause::TEMP_LOST && e.cause != Cause::TEMP_BAD) return Cause::NONE;
        c = e.cause;
    }
    return c;
}

// 백라이트를 깜빡일 것: 고장, 에러, 비상정지
bool Ui::alarmOn() const {
    return anyFault() || _log.hasUnacked() || _st.estop;
}

// 시리얼 확인용: 화면을 찾았는지, 초기화가 됐는지
void Ui::logLcd(const char* what) const {
    if (_lcd.addr() == 0) {
        Serial.printf("[lcd] %s: no display\n", what);
        return;
    }
    Serial.printf("[lcd] %s 0x%02X %s %s, backlight %s\n", what, _lcd.addr(),
                  _lcd.kind(), _lcd.ok() ? "OK" : "FAIL", _backlight ? "ON" : "OFF");
}

bool Ui::sensorActive(uint8_t w, const Settings& s) const {
    // 아직 정해지지 않았으면 있는 것처럼 본다 (ctl_Window와 같은 규칙)
    return s.win[w].homeSensAuto && !_st.win[w].sensorAbsent && !_st.win[w].sensorError;
}

void Ui::pushSettings(uint8_t timesMask, uint8_t calMask) {
    _pendTimes |= timesMask;
    _pendCal |= calMask;
    _settingsPending = !ControlTask::sendSettings(_s, _pendTimes, _pendCal);
    if (!_settingsPending) { _pendTimes = 0; _pendCal = 0; }
}

static const char* stateName(WinState s) {
    static const char* N[] = { "IDLE", "HOMING", "MOVING", "CLOSING", "REV_WAIT", "CAL", "LIMIT", "FAULT", "ESTOP" };
    uint8_t i = (uint8_t)s;
    return i < 9 ? N[i] : "?";
}
static void posText(char* out, const WindowStatus& w, cs_t pos, bool target = false) {
    // 위치: 백분율(화면과 같음)과 내부 초. 목표는 지금 위치를 몰라도 값이 있으므로 그대로 보인다
    if (!target && w.posState == PosState::UNKNOWN) { strcpy(out, "--.-"); return; }
    if ((!target && w.posState == PosState::CLOSED) || pos <= 0) { strcpy(out, "CLOSE"); return; }
    char b[8];
    Fmt::pct4(b, SettingsRules::pctFromPos(pos, w.home, w.maxPos));
    snprintf(out, 20, "%s(%ld.%02lds)", b[0] == ' ' ? b + 1 : b, (long)(pos / 100), (long)(pos % 100));
}

// 디버그 3단계: 창 상태, 측정 단계, 전류를 시리얼에 찍는다 (읽기만 하고 동작은 바꾸지 않는다).
// 바뀔 때마다 한 줄, 움직이는 동안 0.5초마다 한 줄.
static void detailLog(const Status& st, uint32_t now) {
    static const char* STATE[] = { "IDLE", "HOMING", "MOVING", "CLOSING", "REV_WAIT", "CAL", "LIMIT", "FAULT", "ESTOP" };
    static const char* PHASE[] = { "-", "DOWN_FIRST", "WAIT_1", "UP", "WAIT_2", "DOWN", "WAIT_3", "UP2", "WAIT_4",
                                   "DOWN2", "PAUSE", "DONE", "FAILED" };
    static const char* CAUSE[] = { "-", "OVERLOAD", "NO_CURRENT", "LIMIT_HIT", "DRIVER", "TIMEOUT", "SENSOR", "RELAY",
                                   "HOME_SENSOR", "TEMP_LOST", "TEMP_BAD" };
    struct Last { uint8_t state, phase, fault, calCause; int8_t dir; };
    static Last last[2] = { { 0xFF, 0xFF, 0xFF, 0xFF, 0 }, { 0xFF, 0xFF, 0xFF, 0xFF, 0 } };
    static uint32_t lastTick = 0;
    bool periodic = now - lastTick >= 500;
    if (periodic) lastTick = now;
    for (uint8_t i = 0; i < 2; i++) {
        const WindowStatus& w = st.win[i];
        Last cur = { (uint8_t)w.state, (uint8_t)w.cal.phase, (uint8_t)w.fault, (uint8_t)w.cal.failCause, w.dir };
        bool changed = memcmp(&cur, &last[i], sizeof cur) != 0;
        if (!changed && !(periodic && (w.dir != 0 || w.state == WinState::CALIBRATING))) continue;
        last[i] = cur;
        uint8_t ph = cur.phase < sizeof(PHASE) / sizeof(PHASE[0]) ? cur.phase : 0;
        char pt[20];
        posText(pt, w, w.pos);                     // 모르는 위치는 --.- (안에서 쌓는 숫자는 보이지 않는다)
        Serial.printf("[win%u] %lu.%02lus %s%s dir %+d cal %s %ld.%02lds  I %ldmA max %ldmA  pos %s  fault %s calFail %s%s\n",
                      i + 1, (unsigned long)(now / 1000), (unsigned long)(now % 1000 / 10),
                      cur.state < 9 ? STATE[cur.state] : "?", changed ? "*" : "", w.dir, PHASE[ph],
                      (long)(w.cal.elapsed / 100), (long)(w.cal.elapsed % 100),
                      (long)w.currentMa, (long)w.moveMaxMa, pt,
                      cur.fault < 11 ? CAUSE[cur.fault] : "?", cur.calCause < 11 ? CAUSE[cur.calCause] : "?",
                      w.cal.outOfRange ? " OUT_OF_RANGE" : "");
        if (changed && (w.cal.phase == CalPhase::WAIT_2 || w.cal.phase == CalPhase::WAIT_3 || w.cal.phase == CalPhase::WAIT_4
                        || w.cal.phase == CalPhase::DONE || w.cal.phase == CalPhase::FAILED))
            Serial.printf("[win%u] cal result up %ld cs, down %ld cs, Imax up %ld dn %ld mA, Iavg up %ld dn %ld mA, sensor %d,"
                          " up2 %ld cs, down with %u stops %ld cs, drift %ld cs/stop\n",
                          i + 1, (long)w.cal.upTime, (long)w.cal.downTime, (long)w.cal.iMaxUp, (long)w.cal.iMaxDn,
                          (long)w.cal.iAvgUp, (long)w.cal.iAvgDn, w.cal.sensorMode,
                          (long)w.cal.upTime2, (unsigned)w.cal.pauses, (long)w.cal.downStopRun, (long)w.cal.drift);
    }
}

// 디버그 로그 (io_Debug.h의 단계). 상태 복사본을 지난 것과 비교해 바뀐 것만 찍는다
// 0.1 단위 정수를 "-0.5"처럼 (부호는 음수만)
static const char* tenths(char* out, int32_t v) {
    int32_t a = v < 0 ? -v : v;
    snprintf(out, 12, "%s%ld.%ld", v < 0 ? "-" : "", (long)(a / 10), (long)(a % 10));
    return out;
}

void Ui::debugLog(uint32_t now) {
    const Status& p = _dbgPrev;
    const Status& c = _st;
    if (_dbgHave) {
        // 1단계: 비상정지
        if (c.estop != p.estop) Serial.printf("[estop] %s\n", c.estop ? "PRESSED" : "released");
        if (Dbg::on(Dbg::ACTION)) {
            for (uint8_t i = 0; i < 2; i++) {
                const WindowStatus& a = p.win[i];
                const WindowStatus& b = c.win[i];
                if (a.state == b.state && a.target == b.target && a.posState == b.posState) continue;
                char pos[20], tgt[20];
                posText(pos, b, b.pos);
                if (b.target < 0) strcpy(tgt, "CLOSE");
                else posText(tgt, b, b.target, true);
                bool moving = isMovingState(b.state);
                Serial.printf("[win%u] %s -> %s  pos %s%s%s%s\n", (unsigned)(i + 1), stateName(a.state), stateName(b.state),
                              pos, moving ? "  > " : "", moving ? tgt : "",
                              b.state == WinState::FAULT ? (b.fault == Cause::OVERLOAD ? "  OVERLOAD" : "  DRIVER") : "");
            }
            if (c.relayOn != p.relayOn)
                Serial.printf("[mc] %s  %ldmV\n", c.relayOn ? "ON" : "OFF", (long)c.relayMv);
            // 온도 판단은 10초 단계를 받을 때 남긴다 (logDecision)
            if (c.temp.found && c.temp.valid != p.temp.valid)
                Serial.printf("[temp] sensor %s\n", c.temp.valid ? "OK" : "LOST");
        }
    }
    // 3단계: 1초마다 요약, 움직이는 동안 창 줄
    if (Dbg::on(Dbg::DETAIL)) {
        if (now - _dbgLastSt >= 1000) {
            _dbgLastSt = now;
            char p0[20], p1[20];
            posText(p0, c.win[0], c.win[0].pos);
            posText(p1, c.win[1], c.win[1].pos);
            char tt[12];
            Serial.printf("[st] %lus W1 %s %s %ldmA | W2 %s %s %ldmA | T %s%sC %ldua next %us%s | MC %s %ldmV | ES %ldmV | LCD %s fail %lu\n",
                          (unsigned long)(now / 1000),
                          stateName(c.win[0].state), p0, (long)c.win[0].currentMa,
                          stateName(c.win[1].state), p1, (long)c.win[1].currentMa,
                          c.temp.valid ? "" : "(no)", tenths(tt, c.temp.temp), (long)c.tempUa,
                          (unsigned)c.temp.nextS, c.temp.manual ? " MAN" : (c.temp.paused ? " PAUSE" : ""),
                          c.relayUse ? (c.relayOn ? "ON" : "off") : "NONE", (long)c.relayMv, (long)c.estopMv,
                          _lcd.ok() ? "ok" : "FAIL", (unsigned long)_lcd.fails());
        }
        detailLog(c, now);
    }
    _dbgPrev = c;
    _dbgHave = true;
}

// ============================================================
//  시계와 제어 성적 (개발 시험용, 2026-11-28)
// ============================================================
static int16_t posPct(const WindowStatus& w) {
    if (w.posState == PosState::CLOSED) return 0;
    if (w.posState != PosState::VALID) return -1;
    return (int16_t)SettingsRules::pctFromPos(w.pos, w.home, w.maxPos);
}

// RTC를 읽어 시계를 맞춘다. 켤 때와 1시간마다. 읽지 못하면 하던 대로 보드 시간으로 센다
void Ui::syncClock(uint32_t now) {
    _clockSyncMs = now;
    DateTime t;
    bool was = _clockOk;
    if (_rtc.read(t)) {
        _clockOk = true;
        uint32_t rtc = Clock::toSeconds(t);
        int32_t off = was ? (int32_t)(rtc - (_clockBase + (now - _clockMs) / 1000)) : 0;
        _clockBase = rtc;
        _clockMs = now;
        ActLog::setClock(_clockBase, _clockMs);
        if (off > 5 || off < -5) ActLog::add(ActLog::SYS, "RTC와 %ld초 달라 다시 맞춤", (long)off);
        if (!was) Serial.printf("[clock] RTC %04u-%02u-%02u %02u:%02u:%02u\n", t.year, t.month, t.day, t.hour, t.minute, t.second);
        return;
    }
    if (was) return;                          // 한 번 맞췄으면 보드 시간으로 이어 센다
    if (!_rtc.present()) Serial.println("[clock] no RTC (DS3231 at 0x68): time not set");
    else Serial.println("[clock] RTC time lost (battery?): set in SETUP > CLOCK or 'time YYYY-MM-DD HH:MM'");
}

bool Ui::clockNow(uint32_t now, DateTime& t) const {
    if (!_clockOk) return false;
    t = Clock::fromSeconds(_clockBase + (now - _clockMs) / 1000);
    return true;
}

uint32_t Ui::stampNow(uint32_t now, bool& rtc) const {
    rtc = _clockOk;
    if (_clockOk) return _clockBase + (now - _clockMs) / 1000;
    return (now / 1000) | TEMP_REC_UPTIME;
}

void Ui::printStamp(Out& o, uint32_t stamp) const {
    if (stamp & TEMP_REC_UPTIME) { o.printf("up+%lus", (unsigned long)(stamp & ~TEMP_REC_UPTIME)); return; }
    DateTime t = Clock::fromSeconds(stamp);
    o.printf("%04u-%02u-%02u %02u:%02u:%02u", t.year, t.month, t.day, t.hour, t.minute, t.second);
}

// 오늘의 해 시각 (변온관리, 2026-12-06). 계산한 일출·일몰은 하루 한 번만 계산하고 보정은 v로
bool Ui::vtDay(VtDay& d, const VarTempSettings& v) const {
    if (!_clockOk) return false;
    uint32_t now = _clockBase + (millis() - _clockMs) / 1000;
    uint32_t day = now / 86400;
    if (day != _sunDayNo) { _sunDay = VarTempRules::dayTimes(now, v); _sunDayNo = day; }
    d = _sunDay;
    VarTempRules::applyShift(d, v);
    return true;
}

static void hhmm(char* out, uint32_t secOfDay) {
    snprintf(out, 8, "%02lu:%02lu", (unsigned long)(secOfDay / 3600 % 24), (unsigned long)(secOfDay / 60 % 60));
}

static const char* ventText(uint8_t st) {
    switch (st) {
    case VENT_RUN: return "환기 중";
    case VENT_DONE: return "했음";
    case VENT_SKIP: return "건너뜀";
    default: return "기다림";
    }
}

// 메뉴에서 시각 한 칸을 저장: 지금 시각에서 그 칸만 바꿔 RTC에 넣는다
void Ui::saveClockField(uint32_t now) {
    DateTime t;
    if (!clockNow(now, t)) t = _clkEdit;
    switch (_idx) {
    case C_YEAR: t.year = (uint16_t)_val; break;
    case C_MONTH: t.month = (uint8_t)_val; break;
    case C_DAY: t.day = (uint8_t)_val; break;
    case C_HOUR: t.hour = (uint8_t)_val; break;
    default: t.minute = (uint8_t)_val; t.second = 0; break;
    }
    uint8_t dim = Clock::daysInMonth(t.year, t.month);
    if (t.day > dim) t.day = dim;
    if (!_rtc.present()) _rtc.begin();
    if (_rtc.write(t)) {
        _clkEdit = t;
        _clockOk = false;                     // 새로 읽어 맞춘다
        syncClock(now);
        _snd.play(Snd::COMMIT);
        ActLog::add(ActLog::USER, "시계 맞춤 (메뉴)");
        Serial.printf("[clock] set %04u-%02u-%02u %02u:%02u:%02u\n", t.year, t.month, t.day, t.hour, t.minute, t.second);
        _lv = Level::LIST;
    } else {
        _snd.play(Snd::ERROR_BEEP);
        message("NOT SAVED", "NO RTC", now, false, Level::LIST);
    }
}

// 정수를 소수 글로 (float를 쓰지 않는다). none이면 "-"
static void fmtFixed(char* out, size_t n, int32_t v, int32_t div, bool none) {
    if (none) { snprintf(out, n, "-"); return; }
    int32_t a = v < 0 ? -v : v;
    int digits = div >= 10000 ? 4 : div >= 1000 ? 3 : div >= 100 ? 2 : 1;
    snprintf(out, n, "%s%ld.%0*ld", v < 0 ? "-" : "", (long)(a / div), digits, (long)(a % div));
}

// 제어 태스크가 모아 둔 온도제어 10초 단계를 30초로 모아 플래시에
void Ui::drainRecs() {
    TempRec r, m;
    while (ControlTask::popTempRec(r)) {
        if (_recPack.add(r, m)) Store::rawAppend(m);
        if ((r.flags & 64) && Dbg::on(Dbg::ACTION)) logDecision(r);
    }
    uint32_t d = ControlTask::tempRecDropped();
    if (d != _recDropSeen) {
        Serial.printf("[raw] %lu records dropped (screen task too slow)\n", (unsigned long)(d - _recDropSeen));
        _recDropSeen = d;
    }
}

// 2단계: 온도제어가 움직인 판단 한 줄 (2026-12-20 "반응 보고 다시")
void Ui::logDecision(const TempRec& r) const {
    char st[12], T[12], v[12], P[12], s[12];
    fmtFixed(st, sizeof(st), r.setT, 10, false);
    fmtFixed(T, sizeof(T), r.d, 100, false);
    fmtFixed(v, sizeof(v), r.alpha, 1000, false);
    fmtFixed(P, sizeof(P), r.beta, 100, false);
    fmtFixed(s, sizeof(s), r.uCmd, 10, false);
    char jobs[24] = "";
    for (uint8_t i = 0; i < 2; i++) {
        if (r.win[i] & 8) { size_t n = strlen(jobs); snprintf(jobs + n, sizeof(jobs) - n, " W%u MOVE", (unsigned)(i + 1)); }
        if (r.win[i] & 16) { size_t n = strlen(jobs); snprintf(jobs + n, sizeof(jobs) - n, " W%u CLOSE", (unsigned)(i + 1)); }
    }
    Serial.printf("[temp] why %u T %s set %s v %s/min P %s step %ss (now %.1f%%) wait %u%s ->%s\n",
                  (unsigned)(r.b & 0xFF), T, st, v, P, s, (double)(r.uAvg * 100), (unsigned)(r.b >> 8),
                  (r.flags & 8) ? " NIGHT" : "", jobs[0] ? jobs : " none");
}

// 1초마다: 제어 태스크에 시각, 온도제어 30초 기록(플래시), 텔레그램 /status 글
void Ui::statsTick(uint32_t now) {
    if (_secMs == 0) { _secMs = now; return; }
    if (now - _secMs < 1000) return;
    _secMs += 1000;
    if (now - _secMs > 5000) _secMs = now;    // 오래 밀렸으면(긴 출력 등) 따라잡지 않는다
    if (now - _clockSyncMs >= 3600000UL) syncClock(now);

    int16_t pos1 = posPct(_st.win[0]), pos2 = posPct(_st.win[1]);

    bool rtc;
    uint32_t stamp = stampNow(now, rtc);
    ControlTask::setClock(rtc ? stamp : 0);
    drainRecs();
    if (now - _statusTextMs >= 30000 || _statusTextMs == 0) {
        // 텔레그램 /status 답 (30초마다 새로)
        _statusTextMs = now | 1;
        uint32_t sec = stamp & ~TEMP_REC_UPTIME;
        char t[720], tt[8], st[8], p1[8], p2[8], vel[10], pr[10];
        fmtFixed(tt, sizeof(tt), _st.temp.temp, 10, !(_st.temp.found && _st.temp.valid));
        if (_st.temp.target == TARGET_NONE) strcpy(st, "없음");
        else fmtFixed(st, sizeof(st), _st.temp.target, 10, false);
        fmtFixed(p1, sizeof(p1), pos1, 10, pos1 < 0);
        fmtFixed(p2, sizeof(p2), pos2, 10, pos2 < 0);
        bool rdy = _st.temp.flags & 1;
        fmtFixed(vel, sizeof(vel), _st.temp.vel, 1000, !rdy);
        fmtFixed(pr, sizeof(pr), _st.temp.pred, 100, !rdy);
        DateTime d = Clock::fromSeconds(sec);
        char when[24];
        if (rtc) snprintf(when, sizeof(when), "%04u-%02u-%02u %02u:%02u", d.year, d.month, d.day, d.hour, d.minute);
        else strcpy(when, "시계 없음");
        uint8_t f = _st.temp.flags;
        // 모드: 변온관리 [단계], 자동, 수동 (2026-12-06)
        char mode[48];
        if (_st.temp.mode == TEMP_MODE_MANUAL) strcpy(mode, "수동");
        else if (_st.temp.mode == TEMP_MODE_VAR && _st.temp.vtStage != (uint8_t)VtStage::NONE)
            snprintf(mode, sizeof(mode), "변온관리 [%s]", VarTempRules::stageName((VtStage)_st.temp.vtStage));
        else if (_st.temp.mode == TEMP_MODE_VAR) strcpy(mode, "변온관리 (시계 없음: 설정 온도로)");
        else strcpy(mode, "자동");
        int k = snprintf(t, sizeof(t), "%s %02u.%02u (%s %s)\n%s\n모드 %s%s\n온도 %s / 목표 %s\n창1 %s%% 창2 %s%%\n"
                 "속도 %s도/분, 그대로 두면 12분 뒤 %s도%s%s\n기록 %lu건 (30초)",
                 PRODUCT_NAME, FW_VERSION_MAJOR, FW_VERSION_MINOR, __DATE__, __TIME__, when, mode,
                 _st.temp.mode != TEMP_MODE_MANUAL && _st.temp.paused && _st.temp.vtStage == (uint8_t)VtStage::NONE ? " (메뉴)" : "",
                 tt, st, p1, p2, vel, pr, (f & 8) ? ", 밤" : "",
                 (_st.temp.why >> 8) & 1 ? ", 창이 선 뒤 기다림" : ((_st.temp.why >> 8) & 2 ? ", 창 움직이는 중" : ""),
                 (unsigned long)Store::rawCount());
        // 오늘 해 (보정), 변온관리면 환기 예정과 상태
        VtDay sd;
        if (k > 0 && (size_t)k < sizeof(t) && vtDay(sd, _s.vt)) {
            char a[8], b[8], c[8], e[8];
            hhmm(a, sd.rise); hhmm(b, sd.riseC); hhmm(c, sd.set); hhmm(e, sd.setC);
            k += snprintf(t + k, sizeof(t) - k, "\n일출 %s (+%u분 %s) 일몰 %s (-%u분 %s)", a, (unsigned)_s.vt.riseMin, b,
                          c, (unsigned)_s.vt.setMin, e);
            if (_st.temp.mode == TEMP_MODE_VAR && k > 0 && (size_t)k < sizeof(t)) {
                hhmm(a, sd.am); hhmm(b, sd.pm);
                snprintf(t + k, sizeof(t) - k, "\n오전 환기 %s %s, 오후 환기 %s %s", a, ventText(_st.temp.vtAm), b,
                         ventText(_st.temp.vtPm));
            }
        }
        Net::setStatusText(t);
    }
}

struct DumpCtx { const Ui* ui; Out* o; };

// 정수를 소수로 찍는다 (float를 쓰지 않는다): div 10 → "-1.2", div 1000 → "0.005"
static void printFixed(Out& o, int32_t v, int32_t div) {
    int32_t a = v < 0 ? -v : v;
    int digits = div >= 10000 ? 4 : div >= 1000 ? 3 : div >= 100 ? 2 : 1;
    o.printf("%s%ld.%0*ld", v < 0 ? "-" : "", (long)(a / div), digits, (long)(a % div));
}

// 시리얼에 쓰는 Out
struct SerialOut : Out {
    void write(const char* s, size_t n) override { Serial.write((const uint8_t*)s, n); }
};

bool Ui::serialCommand(const char* line) {
    SerialOut o;
    _cmdSrc = "시리얼";
    bool ok = command(line, o);
    if (ok) {
        // 첫 낱말만 남긴다 (와이파이 비밀번호와 봇 토큰이 뒤에 올 수 있다)
        char w[8] = {};
        while (*line == ' ') line++;
        for (uint8_t k = 0; line[k] && line[k] != ' ' && k < sizeof(w) - 1; k++) w[k] = line[k];
        ActLog::add(ActLog::USER, "시리얼 명령: %s", w);
    }
    return ok;
}

// 명령: time, log, raw, err, wifi, wps, tg, set, mode, 그리고 각 명령 뒤 '?'. 맡았으면 true. 텔레그램에서 막을 것은 NetRules가 먼저 거른다
bool Ui::command(const char* line, Out& o) {
    while (*line == ' ') line++;
    char w[8] = {};
    uint8_t k = 0;
    while (line[k] && line[k] != ' ' && k < sizeof(w) - 1) { w[k] = (char)tolower((unsigned char)line[k]); k++; }
    const char* arg = line + k;
    while (*arg == ' ') arg++;
    uint32_t now = millis();

    // 명령 뒤 '?'는 쓰는 법 (2026-12-15 사용자 결정). set은 항목별 '?'가 있어 직접 처리한다
    if (strcmp(arg, "?") == 0 && strcmp(w, "set") != 0 && cmdHelp(w, o)) return true;
    if (strcmp(w, "set") == 0) { cmdSet(arg, o); return true; }
    if (strcmp(w, "mode") == 0) { cmdMode(arg, o, now); return true; }
    if (strcmp(w, "time") == 0) {
        if (*arg) {
            DateTime t;
            if (!Clock::parse(arg, t)) { o.println("[clock] format: time YYYY-MM-DD HH:MM[:SS]"); return true; }
            if (!_rtc.present()) _rtc.begin();
            if (!_rtc.write(t)) { o.println("[clock] set FAILED: no RTC"); return true; }
            ActLog::add(ActLog::USER, "시계 맞춤 (명령)");
            logFlush();                           // 전 시각으로 적을 줄을 먼저 쓴다
            _clockOk = false;
            syncClock(now);
        }
        DateTime t;
        if (clockNow(now, t)) o.printf("[clock] %04u-%02u-%02u %02u:%02u:%02u (RTC %s)\n", t.year, t.month, t.day,
                                            t.hour, t.minute, t.second, _rtc.present() ? "ok" : "not answering");
        else o.printf("[clock] not set (RTC %s)\n", _rtc.present() ? (_rtc.stopped() ? "time lost" : "ok") : "none");
        return true;
    }
    if (strcmp(w, "wifi") == 0) {
        if (strcmp(arg, "forget") == 0) { Net::forget(); o.println("[net] forgetting WiFi"); return true; }
        if (*arg) {
            // 마지막 낱말이 비밀번호, 그 앞이 이름 (이름에 띄어쓰기가 있어도 된다)
            const char* sp = strrchr(arg, ' ');
            if (!sp) { o.println("[net] usage: wifi NAME PASSWORD | wifi forget | wifi"); return true; }
            char ssid[33] = {};
            size_t len = (size_t)(sp - arg);
            while (len && arg[len - 1] == ' ') len--;
            if (len == 0 || len > 32 || strlen(sp + 1) > 64) { o.println("[net] name 1~32, password up to 64 chars"); return true; }
            memcpy(ssid, arg, len);
            Net::connect(ssid, sp + 1);
            o.printf("[net] connecting to '%s' (saved by ESP32)\n", ssid);
            return true;
        }
        Net::Info n = Net::info();
        const char* st = n.state == Net::State::CONNECTED ? "connected" : n.state == Net::State::CONNECTING ? "not connected"
                       : n.state == Net::State::WPS ? "WPS running" : "not set";
        o.printf("[net] WiFi %s, '%s', %s, %d dBm | telegram %s%s | last: %s\n", st, n.ssid, n.ip[0] ? n.ip : "-",
                      n.rssi, !n.botSet ? "not set" : (n.botOk ? "ok" : "no reply"), n.otaRunning ? " (updating)" : "", n.last);
        return true;
    }
    if (strcmp(w, "wps") == 0) {
        Net::startWps();
        o.println("[net] WPS started: press the router's WPS button within 2 minutes");
        return true;
    }
    if (strcmp(w, "tg") == 0) {
        char token[64];
        int64_t owner;
        Store::loadBot(token, sizeof(token), owner);
        if (strncmp(arg, "token ", 6) == 0) {
            const char* t = arg + 6;
            while (*t == ' ') t++;
            if (strlen(t) >= sizeof(token) || !strchr(t, ':')) { o.println("[net] token looks wrong (123456:ABC...)"); return true; }
            strcpy(token, t);
        } else if (strncmp(arg, "chat ", 5) == 0) {
            owner = strtoll(arg + 5, nullptr, 10);
        } else if (*arg) {
            o.println("[net] usage: tg | tg token 123456:ABC... | tg chat 123456789");
            return true;
        }
        if (*arg) {
            bool ok = Store::saveBot(token, owner);
            Net::setBot(token, owner);
            o.printf("[net] telegram settings %s\n", ok ? "saved" : "NOT SAVED");
        }
        size_t tl = strlen(token);
        o.printf("[net] telegram token %s%s, owner chat %lld%s\n", tl ? "...": "(none)", tl > 6 ? token + tl - 6 : "",
                      (long long)owner, owner ? "" : " (none: send any message to the bot to learn it)");
        return true;
    }
    if (strcmp(w, "err") == 0) {
        // 에러 기록 (스펙 11절, 16건). 메뉴 LOG와 같은 것, 최근 것부터. 시각(없으면 켠 횟수와 켠 뒤 시간) (2026-12-05)
        uint32_t up = now / 1000;
        o.printf("[err] %u of %u, newest first (* = not acked). now: boot %u, up %lud %02lu:%02lu\n",
                 (unsigned)_log.count(), (unsigned)ERROR_LOG_SIZE, (unsigned)_boot, (unsigned long)(up / 86400),
                 (unsigned long)(up / 3600 % 24), (unsigned long)(up / 60 % 60));
        for (uint8_t i = 0; i < _log.count(); i++) {
            const ErrorEntry& e = _log.newest(i);
            const char* win = e.window == 1 ? "W1" : (e.window == 2 ? "W2" : "ALL");
            o.printf("%2u %c %-3s %-15s ", (unsigned)(i + 1), e.acked ? ' ' : '*', win, Fmt::causeLog(e.cause));
            if (e.time) {
                DateTime d = Clock::fromSeconds(e.time);
                o.printf("%04u-%02u-%02u %02u:%02u:%02u\n", d.year, d.month, d.day, d.hour, d.minute, d.second);
            } else {
                o.printf("boot %u, up %lud %02lu:%02lu:%02lu%s\n", (unsigned)e.bootCount, (unsigned long)(e.uptimeS / 86400),
                         (unsigned long)(e.uptimeS / 3600 % 24), (unsigned long)(e.uptimeS / 60 % 60),
                         (unsigned long)(e.uptimeS % 60), e.bootCount == _boot ? " (this boot)" : "");
            }
        }
        if (_log.count() == 0) o.println("[err] no errors");
        return true;
    }
    if (strcmp(w, "log") == 0) {
        // 동작 로그 (2026-12-12). log [시간, 기본 24] | log 2026-12-12 [13[:30]] | log 12-12 [13[:30]]
        char from[24] = "", until[24] = "";
        DateTime t;
        bool have = clockNow(now, t);
        const char* dash = strchr(arg, '-');
        if (dash) {
            if (dash - arg == 2) snprintf(from, sizeof(from), "%04u-%.16s", (unsigned)(have ? t.year : 2026), arg);
            else snprintf(from, sizeof(from), "%.19s", arg);
            strcpy(until, from);                  // 그 날(시, 분)만
        } else if (have) {
            uint32_t hours = *arg ? (uint32_t)strtoul(arg, nullptr, 10) : 24;
            if (hours > 24 * 365) hours = 24 * 365;
            DateTime f = Clock::fromSeconds(Clock::toSeconds(t) - hours * 3600);
            snprintf(from, sizeof(from), "%04u-%02u-%02u %02u:%02u", (unsigned)f.year, (unsigned)f.month, (unsigned)f.day, (unsigned)f.hour, (unsigned)f.minute);
        }                                         // 시계가 없으면 모두
        logFlush();
        o.printf("[log] %s%s (stored %lu bytes)\n", from[0] ? from : "all", until[0] ? " only" : (from[0] ? " ~ now" : ""),
                 (unsigned long)Store::logBytes());
        Store::logEach(from, until, [](const char* l, size_t n, void* c) { ((Out*)c)->write(l, n); }, &o);
        o.println("[log] end");
        return true;
    }
    if (strcmp(w, "raw") == 0) {
        // 온도제어 30초 기록 (2026-12-12). 칸은 README "온도제어 30초 기록". 24시간 약 40초 걸린다
        uint32_t hours = *arg ? (uint32_t)strtoul(arg, nullptr, 10) : 1;
        if (hours > Store::RAW_CAP / Store::RAW_PER_HOUR) hours = Store::RAW_CAP / Store::RAW_PER_HOUR;
        uint32_t n = hours * Store::RAW_PER_HOUR;
        uint32_t cnt = Store::rawCount();
        if (n > cnt) n = cnt;
        o.printf("[raw] %lu of %lu records (30 s each, flash, version %u)\n", (unsigned long)n, (unsigned long)cnt,
                      (unsigned)TEMP_REC_VERSION);
        // 기록 모양 5 (2026-12-22 모형 예측): 판단 칸은 v(속도), why(이유|기다림<<8: 1 선 뒤, 2 움직이는 중), sinceS(마지막 동작 뒤 초),
        // P(그대로 두면 12분 뒤), Tnow(30초 평균), vent(지금 환기량 0~1), Pact(고른 환기량으로 12분 뒤), uCmd(마지막 목표 환기량 0~1)
        o.println("time,ms,dtMs,T,u,set,pos1,home1,limit1,w1,pos2,home2,limit2,w2,v,why,sinceS,P,Tnow,vent,Pact,uCmd,flags,mode");
        DumpCtx ctx = { this, &o };
        Store::rawEach(n, [](const TempRec& r, void* c) {
            const Ui* ui = ((DumpCtx*)c)->ui;
            Out& o = *((DumpCtx*)c)->o;
            ui->printStamp(o, r.time);
            o.printf(",%lu,%u,%.9g,%.9g,", (unsigned long)r.ms, (unsigned)r.dtMs, (double)r.Tm, (double)r.uAvg);   // float 그대로 (다시 돌리기)
            printFixed(o, r.setT, 10);
            for (uint8_t i = 0; i < 2; i++)
                o.printf(",%ld,%ld,%ld,%u", (long)r.pos[i], (long)r.home[i], (long)r.limit[i], (unsigned)r.win[i]);
            o.printf(",");
            printFixed(o, r.alpha, 1000);  o.printf(",%u,%u,", (unsigned)r.b, (unsigned)r.sigmaB);
            printFixed(o, r.beta, 100);    o.printf(",");
            printFixed(o, r.d, 100);       o.printf(",");
            printFixed(o, r.innov, 1000);  o.printf(",");
            printFixed(o, r.q, 100);       o.printf(",");
            printFixed(o, r.uCmd, 1000);
            o.printf(",%u,%u\n", (unsigned)r.flags, (unsigned)r.mode);
        }, &ctx);
        o.println("[raw] end");
        return true;
    }
    return false;
}

// ------------------------------------------------------------
//  명령 뒤 '?', /set, /mode (2026-12-15 사용자 결정)
// ------------------------------------------------------------
bool Ui::cmdHelp(const char* w, Out& o) const {
    if (strcmp(w, "status") == 0) {
        o.println("/status - 지금 상태: 버전, 모드, 온도와 목표, 창 위치, 온도제어 개도, 해와 환기 시각");
    } else if (strcmp(w, "time") == 0) {
        o.println("/time - 보드 시각 보기\n/time 2026-12-15 16:00 - 시각 맞춤 (초는 0, :SS 붙여도 됨)");
    } else if (strcmp(w, "log") == 0) {
        o.println("/log - 동작 로그 최근 24시간\n/log 3 - 최근 3시간 (최대 8760)\n"
                  "/log 12-12 - 그 날 하루\n/log 12-12 13 - 그 날 13시만\n/log 2026-12-12 13:30 - 그 분만\n"
                  "길면 파일로 보냅니다.");
    } else if (strcmp(w, "raw") == 0) {
        o.printf("/raw - 온도제어 30초 기록 최근 1시간 CSV 파일\n/raw 24 - 최근 24시간 (최대 %lu)\n"
                 "칸 설명은 README \"온도제어 30초 기록\".\n", (unsigned long)(Store::RAW_CAP / Store::RAW_PER_HOUR));
    } else if (strcmp(w, "err") == 0) {
        o.println("/err - 에러 기록 16건, 최근 것부터. * 는 확인하지 않은 것 (현장에서 엔코더를 짧게 눌러 확인)");
    } else if (strcmp(w, "wifi") == 0) {
        o.println("/wifi - 와이파이와 텔레그램 상태\n바꾸기는 시리얼에서만: wifi 이름 비밀번호 | wifi forget");
    } else if (strcmp(w, "wps") == 0) {
        o.println("wps - 공유기 WPS로 연결 (시리얼, 메뉴에서만. 2분 안에 공유기 버튼)");
    } else if (strcmp(w, "tg") == 0) {
        o.println("/tg - 봇 설정 보기\n바꾸기는 시리얼에서만: tg token 123456:ABC... | tg chat 123456789");
    } else if (strcmp(w, "mode") == 0) {
        o.println("/mode - 지금 모드\n/mode var - 변온관리\n/mode auto - 자동 (설정 온도 하나)\n"
                  "/mode manual - 수동 (창이 스스로 움직이지 않음)");
    } else {
        return false;
    }
    return true;
}

bool Ui::findSetKey(const char* key, SetRef& r) const {
    char k[16] = {};
    for (uint8_t i = 0; key[i] && i < sizeof(k) - 1; i++) k[i] = (char)tolower((unsigned char)key[i]);
    if (strlen(key) >= sizeof(k)) return false;
    if (k[0] == 'w' && (k[1] == '1' || k[1] == '2') && k[2] == '.') {
        uint8_t w = (uint8_t)(k[1] - '1');
        const char* sub = k + 3;
        if (strcmp(sub, "homesens") == 0) {
            r = { ListKind::HW, w, (uint8_t)(HW_HOME1 + w), false, {}, "원점 센서", "원점 센서 사용 (HARDWARE)" };
            strcpy(r.key, k);
            return true;
        }
        for (uint8_t i = 0; i < SET_WIN_KEY_COUNT; i++) {
            if (strcmp(sub, SET_WIN_KEYS[i].key) != 0) continue;
            r = { ListKind::WIN, w, SET_WIN_KEYS[i].idx, false, {}, SET_WIN_KEYS[i].name, "창 설정 (WINDOW 1/2 메뉴)" };
            strcpy(r.key, k);
            return true;
        }
        return false;
    }
    for (uint8_t i = 0; i < SET_KEY_COUNT; i++) {
        const SetKey& e = SET_KEYS[i];
        if (strcmp(k, e.key) != 0) continue;
        r = { e.list, 0, e.idx, e.remote, {}, e.name, e.desc };
        strcpy(r.key, k);
        return true;
    }
    return false;
}

// 명령 답의 값 글자. 메뉴 글자를 쓰되 LCD 줄맞춤 빈칸은 하나로 줄이고, 시간은 0.01초까지,
// 리밋은 %를 붙이고, 원점 센서가 꺼져 있으면 OFF만 (2026-12-15)
void Ui::setValueText(const SetRef& r, int32_t v, char* out, size_t n) const {
    const FieldDef& f = fieldOf(r.list, r.idx);
    char b[24] = {};
    if (f.fmt == F_TIME) {
        if (v < 0) snprintf(b, sizeof(b), "-");
        else snprintf(b, sizeof(b), "%ld.%02lds", (long)(v / 100), (long)(v % 100));
    } else if (f.fmt == F_SENS && !v) {
        strcpy(b, "OFF");
    } else {
        fmtFieldOf(r.list, r.win, b, r.idx, v);
        if (f.fmt == F_PCT && v < PCT_MAX) strcat(b, "%");
    }
    size_t k = 0;
    bool sp = true;                                  // 앞 빈칸도 뺀다
    for (const char* p = b; *p && k + 1 < n; p++) {
        if (*p == ' ') { if (!sp) out[k++] = ' '; sp = true; }
        else { out[k++] = *p; sp = false; }
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}

// 한 줄: "day 20.0C 낮 온도"
void Ui::setLine(const SetRef& r, Out& o) const {
    char v[24] = {};
    setValueText(r, getFieldOf(r.list, r.win, _s, r.idx), v, sizeof(v));
    o.printf("%s %s %s\n", r.key, v, r.name);
}

// 값의 단위로 쓴 글 (0.1도는 "20.0", 분과 초는 정수)
static void unitText(char* out, size_t n, uint8_t fmt, int32_t v) {
    if (fmt == F_TEMP || fmt == F_OFFSET) {
        long a = v < 0 ? -v : v;
        snprintf(out, n, "%s%ld.%ld", v < 0 ? "-" : "", a / 10, a % 10);
    } else {
        snprintf(out, n, "%ld", (long)v);
    }
}

static const char* unitName(uint8_t fmt) {
    switch (fmt) {
    case F_TEMP: case F_OFFSET: return "도";
    case F_MINP: case F_MINM: case F_MINUTES: return "분";
    case F_OPEN: return "초";
    default: return "";
    }
}

void Ui::setHelp(const SetRef& r, Out& o) const {
    const FieldDef& f = fieldOf(r.list, r.idx);
    int32_t cur = getFieldOf(r.list, r.win, _s, r.idx);
    char v[24] = {};
    setValueText(r, cur, v, sizeof(v));
    o.printf("%s = %s\n%s: %s\n", r.key, v, r.name, r.desc);
    if (!r.remote) { o.println("보기만 합니다. 현장의 설정 메뉴에서 바꿉니다."); return; }
    if (f.fmt == F_ONOFF) { o.printf("on 또는 off. 예: /set %s %s\n", r.key, cur ? "off" : "on"); return; }
    char a[12], b[12], st[12], ex[12];
    unitText(a, sizeof(a), f.fmt, f.min);
    unitText(b, sizeof(b), f.fmt, f.max);
    unitText(st, sizeof(st), f.fmt, f.step);
    int32_t e = cur + f.step <= f.max ? cur + f.step : cur - f.step;
    unitText(ex, sizeof(ex), f.fmt, e);
    o.printf("범위 %s~%s%s, %s%s 단위. 예: /set %s %s\n", a, b, unitName(f.fmt), st, unitName(f.fmt), r.key, ex);
}

void Ui::cmdSet(const char* arg, Out& o) {
    char key[24] = {};
    uint8_t k = 0;
    while (arg[k] && arg[k] != ' ' && k < sizeof(key) - 1) { key[k] = arg[k]; k++; }
    const char* val = arg + k;
    while (*val == ' ') val++;
    if (!key[0] || strcmp(key, "?") == 0) {
        o.println("설정 (바꾸기: /set 항목 값, 항목 설명: /set 항목 ?)");
        static const char* const HEAD[] = { "[온도]", "[변온관리]", "[소리]" };
        static const ListKind LIST[] = { ListKind::TEMP, ListKind::VAR, ListKind::SOUND };
        for (uint8_t g = 0; g < 3; g++) {
            o.println(HEAD[g]);
            for (uint8_t i = 0; i < SET_KEY_COUNT; i++) {
                if (SET_KEYS[i].list != LIST[g]) continue;
                SetRef r;
                if (findSetKey(SET_KEYS[i].key, r)) setLine(r, o);
            }
        }
        o.println("[구성, 보기만]");
        SetRef r;
        if (findSetKey("mc", r)) setLine(r, o);
        if (findSetKey("tsensor", r)) setLine(r, o);
        for (uint8_t w = 0; w < 2; w++) {
            o.printf("[창 %u, 보기만]\n", (unsigned)(w + 1));
            char kk[16];
            for (uint8_t i = 0; i < SET_WIN_KEY_COUNT; i++) {
                snprintf(kk, sizeof(kk), "w%u.%s", (unsigned)(w + 1), SET_WIN_KEYS[i].key);
                if (findSetKey(kk, r)) setLine(r, o);
            }
            snprintf(kk, sizeof(kk), "w%u.homesens", (unsigned)(w + 1));
            if (findSetKey(kk, r)) setLine(r, o);
        }
        return;
    }
    SetRef r;
    if (!findSetKey(key, r)) {
        o.printf("없는 항목: %s\n/set ? 로 항목 목록을 봅니다.\n", key);
        return;
    }
    if (!*val || strcmp(val, "?") == 0) { setHelp(r, o); return; }
    if (!r.remote) {
        o.printf("%s 는 보기만 합니다. 현장의 설정 메뉴에서 바꿉니다.\n", r.key);
        return;
    }
    const FieldDef& f = fieldOf(r.list, r.idx);
    int32_t v = 0;
    bool ok;
    if (f.fmt == F_ONOFF) ok = NetRules::parseOnOff(val, v);
    else if (f.fmt == F_TEMP || f.fmt == F_OFFSET) ok = NetRules::parseTenths(val, v);
    else ok = NetRules::parseInt(val, v);
    if (ok && f.fmt != F_ONOFF) ok = v >= f.min && v <= f.max && (v - f.min) % f.step == 0;
    if (!ok) {
        o.printf("바꾸지 않음: '%s' 는 맞지 않는 값입니다.\n", val);
        setHelp(r, o);
        return;
    }
    Settings tmp = _s;
    setFieldOf(r.list, r.win, tmp, r.idx, v);
    bool valid = r.list == ListKind::VAR ? SettingsRules::validVar(tmp.vt)
               : (r.list == ListKind::TEMP ? SettingsRules::validTemp(tmp.temp) && SettingsRules::validVentExp(tmp.ventExp) : true);
    if (!valid) {
        o.println("바꾸지 않음: 다른 설정과 맞지 않습니다.");
        setHelp(r, o);
        return;
    }
    int32_t old = getFieldOf(r.list, r.win, _s, r.idx);
    char a[24] = {}, b[24] = {};
    setValueText(r, old, a, sizeof(a));
    if (old == v) { o.printf("%s = %s (그대로)\n", r.key, a); return; }
    _s = tmp;
    bool saved = Store::saveSettings(_s);
    pushSettings(0, 0);
    setValueText(r, v, b, sizeof(b));
    ActLog::add(ActLog::USER, "설정 저장%s (%s): %s %s -> %s", saved ? "" : " 실패", _cmdSrc, fieldOf(r.list, r.idx).name, a, b);
    Serial.printf("[set] %s %s = %s (%s)\n", saved ? "saved" : "NOT SAVED", fieldOf(r.list, r.idx).name, b, _cmdSrc);
    o.printf("%s: %s -> %s%s\n", r.name, a, b, saved ? "" : " (플래시 저장 실패: 다시 켜면 예전 값)");
}

void Ui::cmdMode(const char* arg, Out& o, uint32_t now) {
    static const char* const NAME[] = { "변온관리", "자동", "수동" };
    uint8_t cur = _item == Item::VAR ? 0 : (_item == Item::TEMP ? 1 : 2);
    if (!*arg) {
        o.printf("지금 모드: %s\n바꾸기: /mode var | auto | manual\n", NAME[cur]);
        return;
    }
    char a[12] = {};
    for (uint8_t i = 0; arg[i] && i < sizeof(a) - 1; i++) a[i] = (char)tolower((unsigned char)arg[i]);
    int8_t next = !strcmp(a, "var") ? 0 : (!strcmp(a, "auto") ? 1 : (!strcmp(a, "manual") ? 2 : -1));
    if (next < 0) {
        o.printf("모르는 모드: %s\n", arg);
        cmdHelp("mode", o);
        return;
    }
    if (next == cur) { o.printf("이미 %s 모드입니다.\n", NAME[cur]); return; }
    if (next < 2 && !hasTemp()) {
        o.println("바꾸지 않음: 온도 센서가 없어 변온관리와 자동은 쓸 수 없습니다.");
        return;
    }
    ActLog::add(ActLog::USER, "%s: 모드 %s -> %s", _cmdSrc, NAME[cur], NAME[next]);
    selectItem(next == 0 ? Item::VAR : (next == 1 ? Item::TEMP : Item::SYNC), true, now);
    o.printf("모드: %s -> %s\n", NAME[cur], NAME[next]);
}

// 에러 기록에 새로 남은 것을 텔레그램으로 알린다 (2026-12-05 사용자 결정). 미확인이 이미 있는 같은 에러는
// 기록이 늘지 않으므로 알림도 없다. 와이파이가 끊겨 있으면 네트워크 태스크가 붙은 뒤 보낸다
void Ui::notifyError(uint8_t window, Cause c, uint32_t time) {
    char t[160];
    int k = snprintf(t, sizeof(t), "%s %s %s\n", isStopCause(c) ? "[고장, 멈춤]" : "[경고]",
                     window == 0 ? "ALL" : (window == 1 ? "W1" : "W2"), Fmt::faultLong(c));
    if (time) {
        DateTime d = Clock::fromSeconds(time);
        snprintf(t + k, sizeof(t) - k, "%04u-%02u-%02u %02u:%02u:%02u", d.year, d.month, d.day, d.hour, d.minute, d.second);
    } else {
        uint32_t up = millis() / 1000;
        snprintf(t + k, sizeof(t) - k, "시각 없음, 켠 뒤 %lu:%02lu:%02lu", (unsigned long)(up / 3600),
                 (unsigned long)(up / 60 % 60), (unsigned long)(up % 60));
    }
    Net::notify(t);
}

// 텔레그램이 맡긴 명령 (2026-12-05). 답을 메모리(큰 것은 PSRAM)에 모아 네트워크 태스크에 넘긴다.
// raw는 3일이면 약 2MB라 줄 수로 크기를 잡는다. 넘치면 자르고 알린다
void Ui::remoteCommand() {
    char line[64];
    if (!Net::takeCommand(line, sizeof(line))) return;
    Serial.printf("[net] telegram command: %s\n", line);
    ActLog::add(ActLog::USER, "텔레그램 명령: %s", line);
    size_t cap = 8192;
    bool isLog = strncmp(line, "log", 3) == 0;
    if (isLog || strncmp(line, "raw", 3) == 0) {
        if (isLog) {
            cap = Store::logBytes() + 8192;              // PSRAM이 8MB라 전체 크기로 잡는다
        } else {
            uint32_t hours = line[3] ? (uint32_t)strtoul(line + 3, nullptr, 10) : 1;
            uint32_t cnt = Store::rawCount();
            uint32_t n = hours < cnt / Store::RAW_PER_HOUR ? hours * Store::RAW_PER_HOUR : cnt;
            cap = (size_t)n * 240 + 1024;                // 한 줄 200자 안팎
        }
        size_t room = ESP.getFreePsram();
        room = room > 512 * 1024 ? room - 512 * 1024 : 0;
        if (cap > room && room > 8192) cap = room;
    }
    char* buf = (char*)ps_malloc(cap);
    if (!buf) buf = (char*)malloc(cap = 8192);
    BufOut o(buf, buf ? cap : 0);
    _cmdSrc = "텔레그램";
    if (!command(line, o)) o.println("모르는 명령입니다. /? 로 쓸 수 있는 명령을 봅니다.");
    _cmdSrc = "시리얼";
    if (o.full) Serial.printf("[net] reply cut at %u bytes\n", (unsigned)o.len);
    Net::putReply(buf, o.len, o.full);                    // buf는 네트워크 태스크가 보낸 뒤 푼다
}

// ============================================================
//  주기
// ============================================================
void Ui::tick() {
    uint32_t now = millis();
    ControlTask::getStatus(_st);
    ControlTask::setUnackedError(_log.hasUnacked());
    consumeEvents(now);
    Dbg::poll([](const char* l) { return s_ui.serialCommand(l); });
    remoteCommand();
    debugLog(now);
    statsTick(now);
    logTick(now);
    // 텔레그램 업데이트를 마쳤으면 모아 둔 기록을 플래시에 쓰고 다시 켠다
    if (Net::restartRequested()) {
        drainRecs();
        TempRec m;
        if (_recPack.flush(m)) Store::rawAppend(m);
        Store::rawFlush();
        ActLog::add(ActLog::SYS, "업데이트(또는 되돌리기) 때문에 다시 켬");
        logFlush();
        Serial.println("[net] restarting after update");
        delay(300);
        ESP.restart();
    }

    // 보내지 못한 잡과 설정은 다시 보낸다
    if (_jobPending && ControlTask::sendJob(_pendingJob)) _jobPending = false;
    if (_settingsPending) pushSettings(0, 0);

    readInput(now);

    if (_screen == Screen::SPLASH) {
        // 자가 점검에서 문제가 나오면 기다리지 않고 넘어간다
        if (now - _startMs >= SPLASH_MS) {
            // 모터 정보가 비어 기본값으로 도는 창이 있으면 누를 때까지 경고를 둔다 (MC 고장이면 고장 화면이 먼저)
            buildNotices();
            _screen = _noticeN ? Screen::NOTICE : Screen::MAIN;
        }
    }
    if (!_bootSoundDone && _st.bootDone) {
        _bootSoundDone = true;
        if (!_st.relayFault) _snd.play(Snd::BOOT_OK);
    }

    // 상한 리밋에서 정지
    for (uint8_t i = 0; i < 2; i++) {
        if (_st.win[i].state == WinState::LIMIT && _prevState[i] != WinState::LIMIT) _snd.play(Snd::LIMIT_STOP);
        _prevState[i] = _st.win[i].state;
    }

    if (_screen == Screen::MAIN) mainTick(now);
    else if (_screen == Screen::MENU) menuTick(now);

    if (_screen == Screen::SPLASH) drawSplash();
    else if (_st.estop) drawEstop();
    else if (_screen == Screen::NOTICE) drawNotice();
    else if (_screen == Screen::MAIN) drawMain();
    else drawMenu();

    // 백라이트: 조작하면 켜고 5분 뒤 끈다. 창이 움직이는 것만으로는 켜지 않는다.
    // 고장, 에러, 비상정지가 있으면 끄지 않고 1초 간격으로 깜빡인다 (스펙 7절)
    bool alarm = alarmOn();
    if (alarm && !_alarmWas) _alarmSince = now;
    _alarmWas = alarm;
    bool active = _screen == Screen::SPLASH || _screen == Screen::NOTICE || now - _lastInputMs < BACKLIGHT_OFF_MS;
    _dark = !active && !alarm;
    _backlight = active || (alarm && ((now - _alarmSince) / BACKLIGHT_ALARM_MS) % 2 == 0);
    uint8_t mode = active ? 1 : (alarm ? 2 : 0);
    if (mode != _blMode) {
        _blMode = mode;
        if (Dbg::on(Dbg::ACTION)) Serial.printf("[lcd] backlight %s\n", mode == 1 ? "ON" : (mode == 2 ? "BLINK (fault/error/estop)" : "OFF"));
    }
    _lcd.setBacklight(_backlight);
    sendMode();

    // 화면 통신: 주기적으로(지우지 않고), 실패했으면 5초마다 다시 초기화
    bool wasOk = _lcd.ok();
    uint32_t every = wasOk ? LCD_REINIT_MS : LCD_RETRY_MS;
    if (now - _lastLcdInit >= every) {
        _lastLcdInit = now;
        _lcd.reinit(!wasOk);
        if (!wasOk || !_lcd.ok()) logLcd("retry");                 // 실패 뒤 다시 시도: 1단계
        else if (Dbg::on(Dbg::ACTION)) logLcd("periodic reinit");  // 늘 하는 것: 2단계
    }
    _lcd.flush();
    // 통신이 실패한 순간을 남긴다 (모터 기동 잡음 확인용, 2026-11-28)
    if (_lcdOk != _lcd.ok()) {
        if (_lcdOk) ActLog::add(ActLog::SYS, "화면 통신 실패 (%lu번째), %lu초마다 다시 시도", (unsigned long)_lcd.fails(),
                                (unsigned long)(LCD_RETRY_MS / 1000));
        else ActLog::add(ActLog::SYS, "화면 통신 돌아옴");
    }
    if (_lcdOk && !_lcd.ok())
        Serial.printf("[lcd] I2C FAILED at %lu.%02lus (fail #%lu), retry in %lus\n",
                      (unsigned long)(now / 1000), (unsigned long)(now % 1000 / 10),
                      (unsigned long)_lcd.fails(), (unsigned long)(LCD_RETRY_MS / 1000));
    _lcdOk = _lcd.ok();

    _snd.setOptions(_s.clickSound, _s.alarmSound);
    _snd.tick(now, anyFault(), _st.estop);

    if (_logDirty) { _logDirty = false; Store::saveErrors(_log); }
}

void Ui::consumeEvents(uint32_t now) {
    uint32_t count = _st.eventCount;
    if (count == _seenEvents) return;
    uint32_t from = _seenEvents;
    if (count - from > EVENT_RING_SIZE) from = count - EVENT_RING_SIZE;   // 놓친 것은 버림
    for (uint32_t k = from; k < count; k++) {
        const ErrorEvent& e = _st.events[k % EVENT_RING_SIZE];
        bool rtc;
        uint32_t stamp = stampNow(now, rtc);
        if (_log.add(e.window, e.cause, _boot, now / 1000, rtc ? stamp : 0)) {
            _logDirty = true;
            notifyError(e.window, e.cause, rtc ? stamp : 0);
        }
        ActLog::add(e.window == 1 ? ActLog::WIN1 : (e.window == 2 ? ActLog::WIN2 : ActLog::SYS), "%s: %s",
                    isStopCause(e.cause) ? "고장, 멈춤" : "경고", ActText::cause(e.cause));
        Serial.printf("[%s] %s %s\n", isStopCause(e.cause) ? "fault" : "warn",
                      e.window == 0 ? "ALL" : (e.window == 1 ? "W1" : "W2"), Fmt::faultLong(e.cause));
        // 경고는 동작을 시도할 때마다 알림음을 한 번 낸다. 기록은 미확인이 이미 있으면 늘지 않는다 (2026-11-28)
        if (e.cause != Cause::NONE && !isStopCause(e.cause)) _snd.play(Snd::ALERT);
    }
    _seenEvents = count;
}

// ============================================================
//  입력
// ============================================================
int32_t Ui::stepSize(int32_t base, uint32_t gap) const {
    // 빨리 돌리면 위치는 5, 10씩, 시간은 5초, 10초씩. 다른 값은 5배, 10배
    if (base == PCT_STEP) {
        if (gap < ENC_FASTER_MS) return 100;
        if (gap < ENC_FAST_MS) return 50;
        return base;
    }
    if (base == CS_STEP) {
        if (gap < ENC_FASTER_MS) return 1000;
        if (gap < ENC_FAST_MS) return 500;
        return base;
    }
    if (gap < ENC_FASTER_MS) return base * 10;
    if (gap < ENC_FAST_MS) return base * 5;
    return base;
}

void Ui::readInput(uint32_t now) {
    EncStep steps[16];
    uint8_t n = _enc.take(steps, 16);
    bool down = _enc.pressed();

    // 시리얼 확인용: 엔코더 한 칸과 누름/뗌을 찍는다
    for (uint8_t i = 0; i < n; i++)
        if (Dbg::on(Dbg::ACTION)) Serial.printf("[enc] step %s (edges %lu) t=%lu\n", steps[i].dir > 0 ? "CW +1" : "CCW -1",
                      (unsigned long)_enc.edgeCount(), (unsigned long)steps[i].ms);
    if (down != _btnDown) if (Dbg::on(Dbg::ACTION)) Serial.printf("[enc] button %s\n", down ? "DOWN" : "UP");

    if (n || down != _btnDown) {
        bool wasDark = _dark;
        _lastInputMs = now;
        if (wasDark) {
            // 꺼진 화면의 첫 조작은 화면만 켠다. 깜빡이는 동안은 꺼진 것으로 보지 않는다
            if (Dbg::on(Dbg::ACTION)) Serial.println("[lcd] backlight ON (input)");
            _dark = false;
            _backlight = true;
            _lcd.setBacklight(true);
            n = 0;
            if (down && !_btnDown) _wakeOnly = true;
        }
    }

    // 누른 채 돌려 모드를 바꾼 뒤에는 뗀 때부터 PRESS_TURN_QUIET_MS 동안 돌리기와 누름을 버린다 (2026-11-26)
    bool quiet = (int32_t)(now - _quietUntil) < 0;
    if (quiet) n = 0;
    if (down && !_btnDown) {
        _btnSince = now; _longFired = false; _pressTurned = false; _pressTurnSum = 0; _pressSwitched = false;
        if (quiet) _wakeOnly = true;          // 이번 누름은 통째로 무시
    }
    // 누른 채 돌리기 (2026-11-26): 평소 화면에서는 돌리기로 보내지 않고 모드 선택에 쓴다.
    // 누른 채 설정 메뉴로 들어갔으면(변온관리에서 왼쪽) 뗄 때까지 돌리기를 버린다
    if (down && _btnDown && n && !_wakeOnly && !_longFired && (_screen == Screen::MAIN || _pressTurned)) {
        _pressTurned = true;
        if (_screen == Screen::MAIN) onPressTurn(steps, n, now);
        n = 0;
    }
    if (down && !_longFired && !_wakeOnly && !_pressTurned && now - _btnSince >= LONG_PRESS_MS) {
        _longFired = true;
        onLong(now);
    }
    if (!down && _btnDown) {
        if (!_longFired && !_wakeOnly && !_pressTurned) onShort(now);
        if (_pressSwitched) { _quietUntil = now + PRESS_TURN_QUIET_MS; _pressSwitched = false; }
        _wakeOnly = false;
    }
    _btnDown = down;

    if (n) onSteps(steps, n, now);
}

// 누른 채 돌리기: 같은 방향 PRESS_TURN_STEPS칸마다 한 칸 (2026-12-06).
// 순서 변온관리 ↔ 자동 ↔ 수동(1+2). 한 번 누를 때 한 칸만 옮긴다 (누른 채 더 돌려도 건너가지 않음)
void Ui::onPressTurn(const EncStep* st, uint8_t n, uint32_t now) {
    if (_st.estop || !_st.bootDone) return;
    for (uint8_t i = 0; i < n; i++) {
        if (_pressSwitched) return;
        if ((_pressTurnSum > 0 && st[i].dir < 0) || (_pressTurnSum < 0 && st[i].dir > 0)) _pressTurnSum = 0;
        _pressTurnSum = (int8_t)(_pressTurnSum + st[i].dir);
        if (_pressTurnSum >= (int8_t)PRESS_TURN_STEPS) { _pressTurnSum = 0; pressStep(1, now); }
        else if (_pressTurnSum <= -(int8_t)PRESS_TURN_STEPS) { _pressTurnSum = 0; pressStep(-1, now); }
    }
}

// 오른쪽(+): 변온관리 → 자동 → 수동. 왼쪽(−): 수동 → 자동 → 변온관리 → 설정 메뉴의 변온관리 부분
void Ui::pressStep(int8_t dir, uint32_t now) {
    static const char* const NAME[] = { "VAR TEMP", "AUTO", "MANUAL (1+2)" };
    uint8_t cur = _item == Item::VAR ? 0 : (_item == Item::TEMP ? 1 : 2);
    uint8_t next;
    if (dir > 0) {
        if (cur == 2) {
            _snd.play(Snd::BUMP);
            if (Dbg::on(Dbg::ACTION)) Serial.println("[enc] press+turn +: already manual");
            return;
        }
        next = (uint8_t)(cur + 1);
    } else {
        if (cur == 0) {
            // 변온관리에서 한 번 더 왼쪽: 설정의 변온관리 부분으로 (메뉴처럼 움직이는 중에는 들어가지 않는다)
            if (anyMoving()) { _snd.play(Snd::ERROR_BEEP); return; }
            _pressSwitched = true;
            _snd.play(Snd::COMMIT);
            if (Dbg::on(Dbg::ACTION)) Serial.println("[enc] press+turn -: SETUP > VAR TEMP");
            enterVarMenu(now);
            return;
        }
        next = (uint8_t)(cur - 1);
    }
    if (next < 2 && !hasTemp()) {
        _snd.play(Snd::BUMP);
        ActLog::add(ActLog::USER, "누른 채 돌리기: 온도 센서가 없어 모드를 바꾸지 않음");
        Serial.println("[enc] press+turn: no temp sensor");
        return;
    }
    ActLog::add(ActLog::USER, "누른 채 돌리기: 모드 %s", NAME[next]);
    selectItem(next == 0 ? Item::VAR : (next == 1 ? Item::TEMP : Item::SYNC), true, now);
    _pressSwitched = true;
    _snd.play(Snd::COMMIT);
    if (Dbg::on(Dbg::ACTION)) Serial.printf("[enc] press+turn %c: %s\n", dir > 0 ? '+' : '-', NAME[next]);
}

void Ui::onShort(uint32_t now) {
    if (_screen == Screen::SPLASH || _st.estop) return;
    if (_screen == Screen::NOTICE) { nextNotice(); return; }   // 경고 확인
    if (_screen == Screen::MAIN) mainShort(now);
    else menuShort(now);
}

void Ui::onLong(uint32_t now) {
    if (_screen == Screen::SPLASH || _screen == Screen::NOTICE || _st.estop) return;
    if (_screen == Screen::MAIN) {
        if (anyMoving() || !_st.bootDone) { _snd.play(Snd::ERROR_BEEP); return; }
        _snd.play(Snd::LONG_PRESS);
        enterMenu(now);
    } else {
        // 메뉴에서 길게 누르면 취소하고 나간다. 측정 중이면 멈춘다
        _snd.play(Snd::LONG_PRESS);
        ActLog::add(ActLog::USER, "길게 누름: 메뉴에서 나감%s", _lv == Level::CAL_RUN ? ", 측정 중단" : "");
        if (_lv == Level::CAL_RUN) {
            Alert a = { AlertType::STOP_ALL, 0xFF, Cause::NONE };
            ControlTask::sendAlert(a);
        }
        exitMenu();
    }
}

void Ui::onSteps(const EncStep* st, uint8_t n, uint32_t now) {
    if (_screen == Screen::SPLASH || _screen == Screen::NOTICE || _st.estop) return;
    int8_t dirs[16];
    uint32_t gaps[16];
    uint8_t m = 0;
    // 지그재그(+3 -3 +3, 1초 안): 판정 전 칸은 평소처럼 입력에 들어가고, 판정되면 입력을 버린다.
    // 판정 뒤 이어 비트는 칸은 ZIGZAG_QUIET_MS 동안 멈출 때까지 버린다 (2026-11-25 시험)
    bool zig = false;
    for (uint8_t i = 0; i < n; i++) {
        if (_zigMute) {
            bool still = st[i].ms - _zigLastMs <= ZIGZAG_QUIET_MS;
            _zigLastMs = st[i].ms;
            if (still) continue;
            _zigMute = false;                // 잠깐 멈췄다가 다시 돌림: 새 입력
        }
        if (_zigzag.feed(st[i].dir, st[i].ms)) {
            zig = true;
            _zigMute = true;
            _zigLastMs = st[i].ms;
            continue;
        }
        if (m >= 15) continue;
        // 칸 사이 시간은 빨리 돌리기 판정에만 쓴다. 방향이 바뀌었거나 오래 쉬었으면 느린 칸으로 본다
        uint32_t gap = st[i].ms - _pendMs;
        bool same = _pendDir == st[i].dir && gap <= ENC_VALID_WINDOW_MS;
        dirs[m] = st[i].dir; gaps[m] = same ? gap : 1000; m++;
        _pendDir = st[i].dir;
        _pendMs = st[i].ms;
    }
    if (m) {
        if (_screen == Screen::MAIN) mainSteps(dirs, gaps, m, now);
        else menuSteps(dirs, gaps, m, now);
    }
    if (zig && _screen == Screen::MAIN && anyMoving()) {
        // 움직이는 중의 지그재그: 입력을 버리고 두 창 모두 정지 (2026-11-26, 전에는 짧게 누르기)
        Alert a = { AlertType::STOP_ALL, 0xFF, Cause::NONE };
        ControlTask::sendAlert(a);
        cancelEdit();
        _jobPending = false;
        // 자동이었으면 자동 그대로 둔다. 다음 판단 주기에 온도에 따라 다시 움직일 수 있다 (2026-11-26 변경)
        _snd.play(Snd::CANCEL);
        ActLog::add(ActLog::USER, "지그재그: 두 창 정지");
        if (Dbg::on(Dbg::ACTION)) Serial.println("[enc] zigzag: STOP ALL");
    } else if (zig && _screen == Screen::MAIN && (_editTemp || _editPos)) {
        cancelEdit();
        _snd.play(Snd::CANCEL);
        ActLog::add(ActLog::USER, "지그재그: 입력 취소");
        if (Dbg::on(Dbg::ACTION)) Serial.println("[enc] zigzag: input cancelled");
    } else if (zig) {
        if (Dbg::on(Dbg::ACTION)) Serial.println("[enc] zigzag (nothing to cancel)");
    }
}

// ============================================================
//  평소 화면
// ============================================================
void Ui::ackOne() {
    ErrorEntry e;
    if (_log.ackOldest(e)) {
        _logDirty = true;
        ActLog::add(ActLog::USER, "에러 확인: %s %s", e.window == 0 ? "공통" : (e.window == 1 ? "W1" : "W2"), ActText::cause(e.cause));
        if (e.window >= 1 && e.window <= 2) {
            uint8_t w = (uint8_t)(e.window - 1);
            if (isStopCause(e.cause)) {
                Alert a = { AlertType::CLEAR_FAULT, w, e.cause };
                ControlTask::sendAlert(a);
            } else if (e.cause == Cause::HOME_SENSOR) {
                Alert a = { AlertType::RECHECK_SENSOR, w, e.cause };
                ControlTask::sendAlert(a);
            }
        }
        return;
    }
    // 기록 없이 고장으로 선 창 (기록이 밀려난 경우)
    for (uint8_t w = 0; w < 2; w++) {
        if (_st.win[w].state == WinState::FAULT) {
            ActLog::add(ActLog::USER, "고장 확인: W%u %s", (unsigned)(w + 1), ActText::cause(_st.win[w].fault));
            Alert a = { AlertType::CLEAR_FAULT, w, _st.win[w].fault };
            ControlTask::sendAlert(a);
        }
    }
}

void Ui::sendMode() {
    int8_t m = _item == Item::TEMP ? TEMP_MODE_AUTO : (_item == Item::VAR ? TEMP_MODE_VAR : TEMP_MODE_MANUAL);
    if (m == _modeSent) return;
    Alert a = { m == TEMP_MODE_AUTO ? AlertType::MODE_AUTO : (m == TEMP_MODE_VAR ? AlertType::MODE_VAR : AlertType::MODE_MANUAL),
                0xFF, Cause::NONE };
    if (ControlTask::sendAlert(a)) {
        _modeSent = m;
        ActLog::add(ActLog::SYS, "모드: %s", m == TEMP_MODE_AUTO ? "자동" : (m == TEMP_MODE_VAR ? "변온관리" : "수동"));
        Serial.printf("[mode] %s\n", m == TEMP_MODE_AUTO ? "AUTO" : (m == TEMP_MODE_VAR ? "VAR TEMP" : "MANUAL"));
    }                                                       // 못 보냈으면 다음 주기에 다시
}

// 항목을 바꾼다. user가 true면 사용자가 고른 것이라 저장한다
void Ui::selectItem(Item it, bool user, uint32_t now) {
    (void)now;
    cancelEdit();
    _item = it;
    sendMode();
    if (user) {
        _tempFallback = false;
        uint8_t v = it == Item::TEMP ? SAVED_TEMP : (it == Item::VAR ? SAVED_VAR : SAVED_SYNC);
        if (v != _savedItem && Store::saveUiItem(v)) _savedItem = v;
    }
}

void Ui::cancelEdit() {
    _editTemp = false;
    _editPos = false;
    _editMask = 0;
}

bool Ui::canMove(uint8_t w) const {
    const WindowStatus& ws = _st.win[w];
    return ws.configured && ws.state != WinState::FAULT && ws.state != WinState::ESTOP
        && ws.state != WinState::CALIBRATING;
}

// 위치 동기에서 움직일 수 있는 창: 고장, 설정이 비어 있음, LINK 꺼짐은 건너뛴다
uint8_t Ui::syncMask() const {
    uint8_t m = 0;
    for (uint8_t w = 0; w < 2; w++)
        if (canMove(w) && _s.win[w].link) m |= (uint8_t)(1 << w);
    return m;
}

// 입력을 시작할 값: 움직이는 중이면 목표, 아니면 지금 위치. 0.5 단위로 맞춘다
pct_t Ui::startPct(uint8_t w) const {
    const WindowStatus& ws = _st.win[w];
    pct_t p;
    if (isMovingState(ws.state) && ws.state != WinState::CALIBRATING) p = Fmt::targetPct(ws);
    else p = Fmt::winPct(ws);
    if (p <= PCT_CLOSE) return PCT_CLOSE;                  // 모름도 CLOSE에서 시작
    p = (pct_t)((p + PCT_STEP / 2) / PCT_STEP * PCT_STEP);
    if (p < PCT_MIN) p = PCT_MIN;
    pct_t top = _s.win[w].limitPct;
    if (p > top) p = top;
    return p;
}

void Ui::mainShort(uint32_t now) {
    // 순서: 에러 확인, 그다음 입력 확정이나 다음 항목.
    // 움직이는 중의 정지는 짧게 누르기가 아니라 지그재그(취소 입력)로 한다 (2026-11-26 변경)
    if (_log.hasUnacked() || _st.win[0].state == WinState::FAULT || _st.win[1].state == WinState::FAULT) {
        ackOne();
        return;
    }
    if (_editTemp || _editPos) {
        // 입력 중에 누르면 2초를 기다리지 않고 바로 확정한다. 설정 메뉴처럼 "누르면 확인" (2026-11-25)
        if (_editTemp) commitTemp();
        else commitPos(now);
        return;
    }
    // 짧게 누르기는 수동 항목(1+2 → 1 → 2) 안에서만 넘긴다. 자동과 수동 사이는
    // 누른 채 돌리기로만 바꾼다 (2026-11-26 변경)
    Item next;
    switch (_item) {
    case Item::TEMP: case Item::VAR: return;
    case Item::SYNC: next = Item::W1; break;
    case Item::W1:   next = Item::W2; break;
    default:         next = Item::SYNC; break;
    }
    ActLog::add(ActLog::USER, "수동 항목: %s", next == Item::SYNC ? "1+2" : (next == Item::W1 ? "W1" : "W2"));
    selectItem(next, true, now);
}

void Ui::mainSteps(const int8_t* dirs, const uint32_t* gaps, uint8_t n, uint32_t now) {
    if (!_st.bootDone) return;
    if (errorScreen()) { _snd.play(Snd::ERROR_BEEP); return; }   // 에러를 먼저 확인한다
    bool changed = false, bumped = false;
    // 입력 중이 아니면 첫 칸은 값을 바꾸지 않고 입력을 시작만 한다.
    // 한 칸짜리 튀는 신호는 여기서 걸러지고, 2초 동안 더 돌리지 않으면 아무것도 하지 않고 끝난다
    bool arming = tempMode() ? !_editTemp : !_editPos;
    uint8_t first = arming ? 1 : 0;

    if (tempMode()) {
        // 설정 온도(자동) 또는 지금 단계의 온도(변온관리): 0.5도씩. 변온관리의 밤에는 바꿀 온도가 없다
        if (!_editTemp) {
            EditField f = tempField();
            if (f == EF_NONE) { _snd.play(Snd::BUMP); return; }
            Settings tmp = _s;
            _editField = f;
            _editTemp = true;
            _editSetT = *tempFieldPtr(tmp, f);
        }
        for (uint8_t i = first; i < n; i++) {
            int32_t v = _editSetT + dirs[i] * 5;
            if (v < RANGE_TEMP_MIN || v > RANGE_TEMP_MAX) { bumped = true; continue; }
            _editSetT = (int16_t)v;
            changed = true;
        }
    } else {
        if (!_editPos) {
            uint8_t mask;
            if (_item == Item::SYNC) mask = syncMask();
            else {
                uint8_t w = _item == Item::W1 ? 0 : 1;
                mask = canMove(w) ? (uint8_t)(1 << w) : 0;
            }
            if (!mask) { _snd.play(Snd::ERROR_BEEP); return; }    // 움직일 창이 없음
            _editPos = true;
            _editMask = mask;
            for (uint8_t w = 0; w < 2; w++) _edit[w] = _editBase[w] = startPct(w);
        }
        // 위치 동기는 두 창에 같은 증감을 더한다. 닫을 때 낮은 쪽이 0.0이 되어도 높은 쪽은 계속 내려가고,
        // 열 때 높은 쪽이 리밋에서 멈춰도 낮은 쪽은 계속 올라간다
        for (uint8_t i = first; i < n; i++) {
            // 1.0에 닿으면 잠깐 멈춘다 (빨리 돌려도 1.0을 지나 CLOSE로 넘어가지 않게, 2026-11-25)
            if ((int32_t)(now - _snapUntil) < 0) { bumped = true; _posRun = 0; continue; }
            // 가속: 이어 돌린 칸 수로 1111 222 555... (칸 사이 0.3초를 넘거나 방향이 바뀌면 처음부터)
            if (dirs[i] != _posRunDir || gaps[i] > POS_ACCEL_GAP_MS) _posRun = 0;
            _posRunDir = dirs[i];
            if (_posRun < 255) _posRun++;
            uint8_t mul = _posRun >= POS_ACCEL_X5_FROM ? 5 : (_posRun >= POS_ACCEL_X2_FROM ? 2 : 1);
            pct_t step = (pct_t)(PCT_STEP * mul);
            bool any = false, snap = false;
            for (uint8_t w = 0; w < 2; w++) {
                if (!((_editMask >> w) & 1)) continue;
                pct_t v = _edit[w], top = _s.win[w].limitPct;
                if (dirs[i] > 0) {
                    if (v == PCT_CLOSE) v = PCT_MIN;                 // CLOSE에서 한 칸 위는 1.0
                    else if (v >= top) continue;
                    else { v = (pct_t)(v + step); if (v > top) v = top; }
                } else {
                    if (v == PCT_CLOSE) continue;
                    if (v <= PCT_MIN) v = PCT_CLOSE;                 // 1.0 아래로 한 칸 더 돌리면 CLOSE
                    else { v = (pct_t)(v - step); if (v < PCT_MIN) v = PCT_MIN; }
                }
                if (v == PCT_MIN && _edit[w] != PCT_MIN) snap = true;
                _edit[w] = v;
                any = true;
            }
            if (any) changed = true; else bumped = true;
            if (snap) { _snapUntil = now + SNAP_HOME_MS; _posRun = 0; }
        }
    }
    _editMs = now;
    if (changed || arming) _snd.play(Snd::CLICK);   // 한 주기에 여러 칸이어도 한 번
    else if (bumped) _snd.play(Snd::BUMP);
}

// 온도 화면에서 돌려 바꿀 값 (2026-12-06): 자동은 설정 온도, 변온관리는 지금 단계의 온도.
// 아침과 오전 환기는 AM EARLY, 낮과 오후 환기는 DAY TEMP, 저녁은 EVE TEMP, 밤은 없음.
// 시계가 없어 변온관리가 자동처럼 도는 동안은 설정 온도
EditField Ui::tempField() const {
    if (_item == Item::TEMP) return EF_SET;
    switch ((VtStage)_st.temp.vtStage) {
    case VtStage::MOR: case VtStage::AMV: return EF_AMEARLY;
    case VtStage::DAY: case VtStage::PMV: return EF_DAY;
    case VtStage::EVE: return EF_EVE;
    case VtStage::NGT: return EF_NONE;
    default: return EF_SET;
    }
}

int16_t* Ui::tempFieldPtr(Settings& s, EditField f) const {
    switch (f) {
    case EF_AMEARLY: return &s.vt.amEarly;
    case EF_DAY: return &s.vt.dayT;
    case EF_EVE: return &s.vt.eveT;
    default: return &s.temp.setT;
    }
}

// 온도 입력 완료
void Ui::commitTemp() {
    _editTemp = false;
    int16_t* p = tempFieldPtr(_s, _editField);
    if (_editSetT != *p) {
        static const char* const K[] = { "-", "설정 온도", "아침 온도(AM EARLY)", "낮 온도(DAY TEMP)", "저녁 온도(EVE TEMP)" };
        char a[12], b[12];
        ActLog::add(ActLog::USER, "온도 화면: %s %s -> %s도", K[_editField], tenths(a, *p), tenths(b, _editSetT));
        *p = _editSetT;
        Store::saveSettings(_s);
        pushSettings(0, 0);
        _snd.play(Snd::COMMIT);
        static const char* const N[] = { "-", "T SET", "AM EARLY", "DAY TEMP", "EVE TEMP" };
        Serial.printf("[set] saved %s = %d.%d (temp screen)\n", N[_editField], _editSetT / 10, _editSetT % 10);
    }
}

// 입력 완료: 바뀐 창만 움직인다. 위치 동기는 창 칸이 "양쪽"인 잡 하나
void Ui::commitPos(uint32_t now) {
    (void)now;
    uint8_t mask = 0;
    cs_t t[2] = { 0, 0 };
    for (uint8_t w = 0; w < 2; w++) {
        if (!((_editMask >> w) & 1) || _edit[w] == _editBase[w]) continue;
        mask |= (uint8_t)(1 << w);
        char a[12], b[12];
        ActLog::add(ActLog::USER, "위치 입력%s: W%u %s -> %s%%%s", _item == Item::SYNC ? "(1+2)" : "", (unsigned)(w + 1), tenths(a, _editBase[w]),
                    tenths(b, _edit[w]), _edit[w] == PCT_CLOSE ? " (닫기)" : "");
        t[w] = _edit[w] == PCT_CLOSE ? -1 : SettingsRules::posFromPct(_edit[w], _st.win[w].home, _st.win[w].maxPos);
    }
    _editPos = false;
    _editMask = 0;
    if (!mask) return;
    Job j = {};
    j.source = JobSource::ENCODER;
    if (_item == Item::SYNC) {
        j.type = JobType::MOVE;
        j.window = JOB_BOTH;
        j.bothMask = mask;
        j.target = t[0];
        j.target2 = t[1];
    } else {
        uint8_t w = mask & 1 ? 0 : 1;
        j.window = w;
        if (t[w] < 0) j.type = JobType::CLOSE;
        else { j.type = JobType::MOVE; j.target = t[w]; }
    }
    _pendingJob = j;
    _jobPending = !ControlTask::sendJob(j);
    _snd.play(Snd::COMMIT);
}

void Ui::mainTick(uint32_t now) {
    // 온도 센서가 없으면 온도 항목이 없다 (저장한 값은 그대로 둔다)
    if (tempMode() && _st.bootDone && !hasTemp()) { selectItem(Item::SYNC, false, now); _tempFallback = true; }
    // 센서가 없어 수동으로 와 있었으면, 센서가 돌아왔을 때 저장된 모드로 되돌린다 (2026-12-12)
    else if (_tempFallback && hasTemp()) {
        _tempFallback = false;
        selectItem(_savedItem == SAVED_TEMP ? Item::TEMP : (_savedItem == SAVED_VAR ? Item::VAR : Item::SYNC), false, now);
    }

    // 입력 확정: 2초 동안 변경 없음
    if (_editTemp && now - _editMs >= INPUT_COMMIT_MS) commitTemp();
    if (_editPos && now - _editMs >= INPUT_COMMIT_MS) commitPos(now);

    // 개별 항목은 저절로 위치 동기로 돌아가지 않는다. 짧게 눌러 항목을 바꿀 때만 바뀐다 (2026-11-25)
}

// 사용자 글자를 화면에 맞게 넣는다. 큰 글씨는 획 6개와 소수 자리 반쪽 2개, 개별 화면은 숫자 반쪽 8개
void Ui::useGlyphs(Glyphs g) {
    if (g == Glyphs::BIG) {
        for (uint8_t i = 0; i < Fmt::BIG_GLYPH_COUNT; i++) _lcd.setGlyph(i, Fmt::BIG_GLYPHS[i]);
    } else if (g == Glyphs::WIDE && _glyphs != Glyphs::WIDE) {
        for (uint8_t p = 0; p < 4; p++) _wide.digit[p] = -1;      // 다른 글자로 덮였으므로 처음부터
    }
    _glyphs = g;
}

void Ui::drawMain() {
    bool homing = _st.win[0].state == WinState::HOMING || _st.win[1].state == WinState::HOMING;
    // 확인하지 않은 고장이나 에러, 원점 찾기는 작은 글씨 화면 (입력 중이면 입력 화면을 보인다)
    if (errorScreen() || (homing && !_editPos && !_editTemp)) drawSmall();
    else if (tempMode()) drawBig();
    else drawWide();                // 1+2(둘 다), 1, 2는 모두 개별 화면 (2026-11-25, 큰 글씨 MAN 화면 없앰)
}

void Ui::drawSmall() {
    char line[17];
    Cause t = tempWarnOnly();
    if (t != Cause::NONE) {
        snprintf(line, sizeof(line), "%-16s", Fmt::faultLong(t));
        _lcd.setLine(0, line);
        // 센서가 돌아왔으면 돌아왔다고 보인다
        _lcd.setLine(1, _st.temp.found && _st.temp.valid ? "SENSOR OK NOW   " : "TEMP CTRL STOP  ");
        return;
    }
    for (uint8_t i = 0; i < 2; i++) {
        Fmt::smallLine(line, _st.win[i], (uint8_t)(i + 1), warnFor(i));
        _lcd.setLine(i, line);
    }
}

// 큰 글씨의 소수 자리 숫자 반쪽을 사용자 글자 6, 7번에 넣는다 (바뀐 것만 보낸다)
void Ui::bigDecimal(int8_t digit) {
    uint8_t g[8];
    Fmt::bigDecHalf(digit, 0, g); _lcd.setGlyph(Fmt::BIG_DEC_SLOT, g);
    Fmt::bigDecHalf(digit, 1, g); _lcd.setGlyph(Fmt::BIG_DEC_SLOT + 1, g);
}

// 온도 화면 (2026-12-06 변경): 큰 숫자는 현재 온도(돌려 바꾸는 동안만 바꾸는 목표), 단위는 쓰지 않는다.
// 윗줄 7~11칸 [단계] (자동이면 [---]), 13~15칸 남은 초: 움직이는 중은 이동 끝까지, 환기로 열어 둔 동안은
// 닫을 때까지, 쉬는 중은 다음 판단까지 (멈춘 동안은 비움). 아랫줄 11~15칸 →목표 (밤은 비움)
void Ui::drawBig() {
    useGlyphs(Glyphs::BIG);
    char r0[17], r1[17];
    memset(r0, ' ', 16); memset(r1, ' ', 16);
    r0[16] = 0; r1[16] = 0;
    bool valid = _st.temp.valid;
    bigDecimal(Fmt::bigNumber(r0, r1, _editTemp ? _editSetT : (valid ? _st.temp.temp : -1)));

    int32_t remain = -1;
    for (uint8_t w = 0; w < 2; w++) {
        int32_t r = Fmt::moveRemainS(_st.win[w], _st.win[w].maxPos, _s.win[w].downTime);
        if (r == -1) continue;
        if (r == -2 || remain == -2) remain = -2;
        else if (r > remain) remain = r;
    }
    int32_t secs = Fmt::SECS_NONE;
    if (remain == -2) secs = Fmt::SECS_UNKNOWN;                  // 원점을 잡는 중처럼 남은 시간을 모름
    else if (remain >= 0) secs = remain;
    else if (_st.temp.ventLeftS != VENT_LEFT_NONE) secs = _st.temp.ventLeftS;
    else if (valid && !_st.temp.paused) secs = _st.temp.nextS;
    const char* stage = _item == Item::VAR ? VarTempRules::stageName((VtStage)_st.temp.vtStage) : "---";
    int16_t target = _editTemp ? _editSetT : _st.temp.target;
    Fmt::bigRight(r0, r1, stage, secs, target, _st.win[0].resync || _st.win[1].resync);
    _lcd.setLine(0, r0);
    _lcd.setLine(1, r1);
}

// 개별 화면: 윗줄 창1, 아랫줄 창2. 고른 창은 번호 옆에 *. 1+2(둘 다)는 함께 움직이는 창 모두에 *
void Ui::drawWide() {
    useGlyphs(Glyphs::WIDE);
    uint8_t selMask;
    if (_item == Item::SYNC) selMask = _editPos ? _editMask : syncMask();
    else selMask = _item == Item::W1 ? 1 : 2;
    pct_t v[2];
    bool need[10] = {};
    for (uint8_t w = 0; w < 2; w++) {
        v[w] = (_editPos && ((_editMask >> w) & 1)) ? _edit[w] : Fmt::winPct(_st.win[w]);
        Fmt::wideNeed(need, v[w]);
    }
    Fmt::wideAssign(_wide, need);
    for (uint8_t p = 0; p < 4; p++) {
        if (_wide.digit[p] < 0) continue;
        uint8_t g[8];
        Fmt::wideHalf((uint8_t)_wide.digit[p], 0, g); _lcd.setGlyph((uint8_t)(2 * p), g);
        Fmt::wideHalf((uint8_t)_wide.digit[p], 1, g); _lcd.setGlyph((uint8_t)(2 * p + 1), g);
    }

    // 2026-12-06: 목표와 CLOSE 글자는 빼고(닫힘은 0.0), 위치 숫자 바로 뒤(8칸)에 상태 글자(움직이면 깜빡임),
    // 윗줄 오른쪽 끝(11~15칸)에 현재 온도 "18.3C". 아랫줄 9~15칸은 비운다
    bool blinkOn = (millis() / MANUAL_BLINK_MS) % 2 == 0;
    char line[17];
    for (uint8_t w = 0; w < 2; w++) {
        Fmt::wideLine(line, (uint8_t)(w + 1), v[w], _wide, (selMask >> w) & 1, nullptr);
        line[8] = Fmt::manualMark(_st.win[w], blinkOn);
        if (w == 0 && hasTemp()) {
            char t[8];
            Fmt::tempC(t, _st.temp.temp, _st.temp.valid);
            memcpy(line + 11, t, 5);
        }
        _lcd.setLine(w, line);
    }
}

void Ui::drawEstop() {
    _lcd.setLine(0, " *** E-STOP *** ");
    _lcd.setLine(1, " RELEASE BUTTON ");
}

void Ui::drawSplash() {
    char top[17];
    Fmt::splashTop(top, PRODUCT_NAME, FW_VERSION_MAJOR, FW_VERSION_MINOR);
    _lcd.setLine(0, top);
#ifdef WINCTRL_UISIM
    _lcd.setLine(1, "  UI SIM BUILD  ");    // 가짜 장치로 도는 시험 빌드
#else
    _lcd.setLine(1, _dateLine);
#endif
}

// 켤 때의 경고 (스펙 7절). 기본 구성 경고는 처음 한 번만, 모터 정보 경고는 기본값을 쓰는 동안 매번
void Ui::buildNotices() {
    _noticeN = 0;
    _noticeIdx = 0;
    _noticeBasic = false;
    if (!_s.basicAcked) {
        if (!_s.relayUse) _notice[_noticeN++] = NP_MC;
        if (!_s.win[0].homeSensAuto || !_s.win[1].homeSensAuto) _notice[_noticeN++] = NP_HOME;
        if (!_s.temp.sensorAuto) _notice[_noticeN++] = NP_TEMP;
        _noticeBasic = _noticeN > 0;
    }
    _noticeMask = (uint8_t)((_st.win[0].defaults ? 1 : 0) | (_st.win[1].defaults ? 2 : 0));
    if (_noticeMask) _notice[_noticeN++] = NP_MOTOR;
}

void Ui::nextNotice() {
    if (++_noticeIdx < _noticeN) return;
    ActLog::add(ActLog::USER, "켤 때 경고 확인함");
    _screen = Screen::MAIN;
    if (_noticeBasic && !_s.basicAcked) {
        _s.basicAcked = true;
        Store::saveSettings(_s);
        pushSettings(0, 0);
    }
}

void Ui::drawNotice() {
    char r0[17], r1[17];
    uint8_t p = _notice[_noticeIdx < _noticeN ? _noticeIdx : 0];
    if (p == NP_MOTOR) Fmt::notSetLines(r0, r1, _noticeMask);
    else {
        uint8_t noHome = (uint8_t)((_s.win[0].homeSensAuto ? 0 : 1) | (_s.win[1].homeSensAuto ? 0 : 2));
        Fmt::basicLines(r0, r1, p, noHome, _noticeIdx + 1 >= _noticeN);
    }
    _lcd.setLine(0, r0);
    _lcd.setLine(1, r1);
}

// ============================================================
//  설정 메뉴
// ============================================================
void Ui::enterMenu(uint32_t now) {
    ActLog::add(ActLog::USER, "설정 메뉴 들어감 (온도제어 멈춤)");
    cancelEdit();
    _screen = Screen::MENU;
    _lv = Level::TOP;
    _top = 0;
    _menuDirect = false;
    _lastInputMs = now;
    Alert a = { AlertType::MENU_ENTER, 0xFF, Cause::NONE };
    ControlTask::sendAlert(a);
}

// 변온관리에서 누른 채 왼쪽: 설정의 변온관리 부분으로 바로. BACK이면 메뉴를 나가 온도 화면으로 (2026-12-06)
void Ui::enterVarMenu(uint32_t now) {
    enterMenu(now);
    _top = TOP_VAR;
    _list = ListKind::VAR;
    _idx = 0;
    _lv = Level::LIST;
    _menuDirect = true;
}

void Ui::exitMenu() {
    ActLog::add(ActLog::USER, "설정 메뉴 나감%s", _menuTimeout ? " (조작 없이 2분)" : "");
    _menuTimeout = false;
    _screen = Screen::MAIN;
    _lv = Level::TOP;
    _menuDirect = false;
    Alert a = { AlertType::MENU_EXIT, 0xFF, Cause::NONE };
    ControlTask::sendAlert(a);
}

void Ui::message(const char* l0, const char* l1, uint32_t now, bool waitPress, Level next) {
    strncpy(_msg0, l0, 16); _msg0[16] = 0;
    strncpy(_msg1, l1, 16); _msg1[16] = 0;
    _msgWait = waitPress;
    _msgUntil = now + MSG_MS;
    _msgNext = next;
    _lv = Level::MSG;
    if (strcmp(l0, "SAVED") != 0) ActLog::add(ActLog::USER, "메뉴 알림: %s %s", l0, l1);
}

void Ui::header(char* out, const char* left, uint16_t idx, uint16_t total) const {
    char cnt[8];
    snprintf(cnt, sizeof(cnt), "%u/%u", (unsigned)idx, (unsigned)total);
    memset(out, ' ', 16);
    out[16] = 0;
    size_t n = strlen(left);
    memcpy(out, left, n > 16 ? 16 : n);
    size_t m = strlen(cnt);
    memcpy(out + 16 - m, cnt, m);
}

uint8_t Ui::listCount() const {
    switch (_list) {
    case ListKind::WIN:  return W_COUNT;
    case ListKind::TEMP: return T_COUNT;
    case ListKind::HW:   return HW_COUNT;
    case ListKind::CLOCK: return C_COUNT;
    case ListKind::VAR:  return V_COUNT;
    default:             return S_COUNT;
    }
}

const FieldDef& Ui::fieldOf(ListKind k, uint8_t i) {
    switch (k) {
    case ListKind::WIN:  return WIN_FIELDS[i];
    case ListKind::TEMP: return TEMP_FIELDS[i];
    case ListKind::HW:   return HW_FIELDS[i];
    case ListKind::CLOCK: return CLOCK_FIELDS[i];
    case ListKind::VAR:  return VAR_FIELDS[i];
    default:             return SOUND_FIELDS[i];
    }
}

int32_t Ui::getFieldOf(ListKind k, uint8_t win, const Settings& s, uint8_t i) const {
    if (k == ListKind::VAR) {
        const VarTempSettings& v = s.vt;
        switch (i) {
        case V_RISE: return v.riseMin;
        case V_SET: return v.setMin;
        case V_AM: return v.amMin;
        case V_AMEARLY: return v.amEarly;
        case V_AMOPEN: return v.amOpenS;
        case V_AMDROP: return v.amDrop;
        case V_AMHOLD: return v.amHoldMin;
        case V_DAY: return v.dayT;
        case V_PM: return v.pmMin;
        case V_PMOPEN: return v.pmOpenS;
        case V_PMDROP: return v.pmDrop;
        case V_PMHOLD: return v.pmHoldMin;
        case V_EVE: return v.eveT;
        default: return v.minT;
        }
    }
    if (k == ListKind::CLOCK) {
        switch (i) {
        case C_YEAR: return _clkEdit.year;
        case C_MONTH: return _clkEdit.month;
        case C_DAY: return _clkEdit.day;
        case C_HOUR: return _clkEdit.hour;
        default: return _clkEdit.minute;
        }
    }
    if (k == ListKind::WIN) {
        const WindowSettings& w = s.win[win];
        switch (i) {
        case W_UP: return w.upTime;
        case W_DOWN: return w.downTime;
        case W_HOMETIME: return w.homeTime;
        case W_BACKOFF: return w.backoff;
        case W_LIMIT: return w.limitPct;
        case W_IMAXUP: return w.iMaxUp;
        case W_IMAXDN: return w.iMaxDn;
        case W_MAXRUN: return w.maxRunS;
        case W_DRIFT: return w.driftDn;
        default: return w.link ? 1 : 0;
        }
    }
    if (k == ListKind::TEMP) {
        const TempSettings& t = s.temp;
        switch (i) {
        case T_SET: return t.setT;
        case T_4: return t.t4;
        case T_20: return t.t20;
        case T_VENTEXP: return s.ventExp;
        default: return t.offset;
        }
    }
    if (k == ListKind::HW) {
        switch (i) {
        case HW_MC: return s.relayUse ? 1 : 0;
        case HW_HOME1: return s.win[0].homeSensAuto ? 1 : 0;
        case HW_HOME2: return s.win[1].homeSensAuto ? 1 : 0;
        default: return s.temp.sensorAuto ? 1 : 0;
        }
    }
    return i == S_CLICK ? (s.clickSound ? 1 : 0) : (s.alarmSound ? 1 : 0);
}

void Ui::setFieldOf(ListKind k, uint8_t win, Settings& s, uint8_t i, int32_t v) const {
    if (k == ListKind::VAR) {
        VarTempSettings& t = s.vt;
        switch (i) {
        case V_RISE: t.riseMin = (uint8_t)v; break;
        case V_SET: t.setMin = (uint8_t)v; break;
        case V_AM: t.amMin = (uint8_t)v; break;
        case V_AMEARLY: t.amEarly = (int16_t)v; break;
        case V_AMOPEN: t.amOpenS = (uint8_t)v; break;
        case V_AMDROP: t.amDrop = (int16_t)v; break;
        case V_AMHOLD: t.amHoldMin = (uint8_t)v; break;
        case V_DAY: t.dayT = (int16_t)v; break;
        case V_PM: t.pmMin = (uint8_t)v; break;
        case V_PMOPEN: t.pmOpenS = (uint8_t)v; break;
        case V_PMDROP: t.pmDrop = (int16_t)v; break;
        case V_PMHOLD: t.pmHoldMin = (uint8_t)v; break;
        case V_EVE: t.eveT = (int16_t)v; break;
        default: t.minT = (int16_t)v; break;
        }
        return;
    }
    if (k == ListKind::CLOCK) {
        switch (i) {
        case C_YEAR: _clkEdit.year = (uint16_t)v; break;
        case C_MONTH: _clkEdit.month = (uint8_t)v; break;
        case C_DAY: _clkEdit.day = (uint8_t)v; break;
        case C_HOUR: _clkEdit.hour = (uint8_t)v; break;
        default: _clkEdit.minute = (uint8_t)v; break;
        }
        (void)s;
        return;
    }
    if (k == ListKind::WIN) {
        WindowSettings& w = s.win[win];
        switch (i) {
        case W_UP: w.upTime = v; break;
        case W_DOWN: w.downTime = v; break;
        case W_HOMETIME: w.homeTime = v; break;
        case W_BACKOFF: w.backoff = v; break;
        case W_LIMIT: w.limitPct = (pct_t)v; break;
        case W_IMAXUP: w.iMaxUp = v; break;
        case W_IMAXDN: w.iMaxDn = v; break;
        case W_MAXRUN: w.maxRunS = (int16_t)v; break;
        case W_DRIFT: w.driftDn = v; break;
        default: w.link = v != 0; break;
        }
        return;
    }
    if (k == ListKind::TEMP) {
        TempSettings& t = s.temp;
        switch (i) {
        case T_SET: t.setT = (int16_t)v; break;
        case T_4: t.t4 = (int16_t)v; break;
        case T_20: t.t20 = (int16_t)v; break;
        case T_VENTEXP: s.ventExp = (int16_t)v; break;
        default: t.offset = (int16_t)v; break;
        }
        return;
    }
    if (k == ListKind::HW) {
        switch (i) {
        case HW_MC: s.relayUse = v != 0; break;
        case HW_HOME1: s.win[0].homeSensAuto = v != 0; break;
        case HW_HOME2: s.win[1].homeSensAuto = v != 0; break;
        default: s.temp.sensorAuto = v != 0; break;
        }
        return;
    }
    if (i == S_CLICK) s.clickSound = v != 0;
    else s.alarmSound = v != 0;
}

void Ui::fmtFieldOf(ListKind k, uint8_t win, char* out, uint8_t i, int32_t v) const {
    const FieldDef& f = fieldOf(k, i);
    char b[16];
    switch (f.fmt) {
    case F_TIME:
        Fmt::secs(b, v, 5); snprintf(out, 16, "%ss", b); break;
    case F_TIME2:
        Fmt::secs2(b, v); snprintf(out, 16, "%ss", b); break;
    case F_PCT:
        if (v >= PCT_MAX) strcpy(out, "OFF");
        else { Fmt::pct4(b, (pct_t)v); snprintf(out, 16, "%s", b[0] == ' ' ? b + 1 : b); }
        break;
    case F_AMPS:
        Fmt::amps(b, v); snprintf(out, 16, "%s", v < 0 ? "--.-A" : b); break;
    case F_MAXRUN:
        if (v < 0) strcpy(out, "AUTO");
        else snprintf(out, 16, "%lds", (long)v);
        break;
    case F_SENS: {
        const char* r;
        if (k == ListKind::HW && i == HW_TSENS) r = _st.temp.found ? "FOUND" : "NONE";
        else {
            const WindowStatus& w = _st.win[k == ListKind::HW ? (uint8_t)(i - HW_HOME1) : win];
            r = w.sensorFound ? "FOUND" : (w.sensorAbsent ? "NONE" : "WAIT");   // WAIT: ON이나 하한을 아직 못 봄
        }
        snprintf(out, 16, "%-6s %s", v ? "AUTO" : "OFF", r);
        break;
    }
    case F_TEMP: {
        long a = v < 0 ? -v : v;
        snprintf(out, 16, "%s%ld.%ldC", v < 0 ? "-" : "", a / 10, a % 10);
        break;
    }
    case F_OFFSET:
        Fmt::tenthsSigned(b, v); snprintf(out, 16, "%sC", b); break;
    case F_HAVE:
        strcpy(out, v ? "USED" : "NONE"); break;
    case F_NUM:
        snprintf(out, 16, "%ld", (long)v); break;
    case F_MINP:
    case F_MINM: {
        // 기준: 일출 보정은 계산한 일출, 일몰 보정은 계산한 일몰, 오전 환기는 보정 일출, 오후 환기는 보정 일몰
        int n = snprintf(out, 16, "%c%ldm", f.fmt == F_MINP ? '+' : '-', (long)v);
        VtDay d;
        if (vtDay(d, _s.vt)) {
            uint32_t base = i == V_RISE ? d.rise : (i == V_SET ? d.set : (i == V_AM ? d.riseC : d.setC));
            uint32_t at = f.fmt == F_MINP ? base + (uint32_t)v * 60 : (base > (uint32_t)v * 60 ? base - (uint32_t)v * 60 : 0);
            snprintf(out + n, 16 - n, " %02lu:%02lu", (unsigned long)(at / 3600 % 24), (unsigned long)(at / 60 % 60));
        }
        break;
    }
    case F_OPEN: {
        // home에서 v초 연 위치를 창마다 백분율로 (상승 시간이 달라 서로 다르다)
        int n = snprintf(out, 16, "%lds", (long)v);
        for (uint8_t w = 0; w < 2 && n < 15; w++) {
            const WindowStatus& ws = _st.win[w];
            if (ws.maxPos <= ws.home) { n += snprintf(out + n, 16 - n, "%s--", w ? "/" : " "); continue; }
            cs_t at = ws.home + (cs_t)v * 100;
            if (at > ws.maxPos) at = ws.maxPos;
            pct_t p = SettingsRules::pctFromPos(at, ws.home, ws.maxPos);
            n += snprintf(out + n, 16 - n, "%s%d%%", w ? "/" : " ", (p + 5) / 10);
        }
        break;
    }
    case F_MINUTES:
        snprintf(out, 16, "%ldm", (long)v); break;
    default:
        strcpy(out, v ? "ON" : "OFF"); break;
    }
}

// 메뉴에서 연 목록의 항목. 텔레그램 /set은 목록을 직접 넘겨 같은 함수를 쓴다 (2026-12-15)
const FieldDef& Ui::field(uint8_t i) const { return fieldOf(_list, i); }
int32_t Ui::getField(const Settings& s, uint8_t i) const { return getFieldOf(_list, _listWin, s, i); }
void Ui::setField(Settings& s, uint8_t i, int32_t v) const { setFieldOf(_list, _listWin, s, i, v); }
void Ui::fmtField(char* out, uint8_t i, int32_t v) const { fmtFieldOf(_list, _listWin, out, i, v); }

int32_t Ui::stepField(uint8_t i, int32_t v, int8_t dir, int32_t mul, bool& bumped) const {
    const FieldDef& f = field(i);
    if (f.fmt == F_SENS || f.fmt == F_ONOFF || f.fmt == F_HAVE) return v ? 0 : 1;

    if (f.fmt == F_PCT) {
        // 1.0~99.9를 0.5씩. 99.9(OFF)에서 내리면 99.5부터
        if (v < f.min || v > f.max) return f.max;
        int32_t n = (v == f.max && dir < 0) ? 1000 - mul : v + dir * mul;
        if (n < f.min) { bumped = v == f.min; n = f.min; }
        if (n > f.max) { bumped = v == f.max; n = f.max; }
        return n;
    }
    if (f.fmt == F_MAXRUN) {
        if (v < 0) { if (dir < 0) { bumped = true; return v; } return f.min; }
        int32_t n = v + dir * mul;
        if (n < f.min) return -1;                  // 아래 끝은 AUTO
        if (n > f.max) { bumped = v == f.max; n = f.max; }
        return n;
    }
    if (v < f.min || v > f.max) {                  // 비어 있던 값은 아래 끝에서 시작
        return f.min;
    }
    int32_t n = v + dir * mul;
    if (n < f.min) { bumped = v == f.min; n = f.min; }
    if (n > f.max) { bumped = v == f.max; n = f.max; }
    return n;
}

void Ui::saveField(uint32_t now) {
    if (_list == ListKind::CLOCK) { saveClockField(now); return; }
    Settings tmp = _s;
    setField(tmp, _idx, _val);
    uint8_t times = 0;
    // 원점 센서 사용은 HARDWARE에 있지만 그 창의 시간 값처럼 다룬다
    bool homeSens = _list == ListKind::HW && (_idx == HW_HOME1 || _idx == HW_HOME2);
    bool winList = _list == ListKind::WIN;
    if (winList || homeSens) {
        uint8_t w = homeSens ? (uint8_t)(_idx - HW_HOME1) : _listWin;
        bool active = sensorActive(w, tmp);
        bool timeField = homeSens || (winList && (_idx == W_UP || _idx == W_DOWN || _idx == W_BACKOFF
                                                  || _idx == W_HOMETIME));
        // 센서를 켠 창은 되내림이 바뀌면 원점 시간을 다시 계산해 둔다 (스펙 10절)
        if (active && (homeSens || (winList && (_idx == W_BACKOFF || _idx == W_UP || _idx == W_DOWN))))
            SettingsRules::recomputeHomeTime(tmp.win[w]);
        if (!SettingsRules::validWindow(tmp.win[w])) {
            _snd.play(Snd::ERROR_BEEP);
            message("NOT SAVED", "OUT OF RANGE", now, false, Level::EDIT);
            return;
        }
        if (timeField && getField(_s, _idx) != _val) times = (uint8_t)(1 << w);
    } else if (_list == ListKind::VAR) {
        if (!SettingsRules::validVar(tmp.vt)) {
            _snd.play(Snd::ERROR_BEEP);
            message("NOT SAVED", "OUT OF RANGE", now, false, Level::EDIT);
            return;
        }
    } else if (_list == ListKind::TEMP || _list == ListKind::HW) {
        if (!SettingsRules::validTemp(tmp.temp) || !SettingsRules::validVentExp(tmp.ventExp)) {
            _snd.play(Snd::ERROR_BEEP);
            message("NOT SAVED", "OUT OF RANGE", now, false, Level::EDIT);
            return;
        }
    }
    if (_list == ListKind::HW) tmp.basicAcked = true;   // 구성을 직접 정했으면 처음 경고는 필요 없다
    int32_t oldVal = getField(_s, _idx);
    char oldText[17] = {};
    fmtField(oldText, _idx, oldVal);
    _s = tmp;
    bool saved = Store::saveSettings(_s);
    _snd.play(saved ? Snd::COMMIT : Snd::ERROR_BEEP);
    {
        char v[17] = {};
        fmtField(v, _idx, _val);
        const char* pre = _list == ListKind::WIN ? (_listWin == 0 ? "W1 " : "W2 ") : "";
        ActLog::add(ActLog::USER, "설정 저장%s: %s%s %s -> %s", saved ? "" : " 실패", pre, field(_idx).name, oldText, v);
        Serial.printf("[set] saved %s%s = %s\n", pre, field(_idx).name, v);
    }
    pushSettings(times, 0);
    _lv = Level::LIST;
}

void Ui::saveCalibration(uint32_t now) {
    uint8_t w = _calWin;
    Settings tmp = _s;
    WindowSettings& ws = tmp.win[w];
    ws.upTime = _calRes.upTime;              // bottom → top
    ws.downTime = _calRes.downTime;          // top → bottom
    ws.iMaxUp = _calRes.iMaxUp;              // 잰 값 × 1.3
    ws.iMaxDn = _calRes.iMaxDn;
    // 한 번 설 때 하강 흘러내림. 음수(다시 출발이 더 느림)는 0으로, 범위를 넘으면 끝값으로 (2026-12-10)
    ws.driftDn = _calRes.drift < 0 ? 0 : (_calRes.drift > RANGE_DRIFT_MAX ? RANGE_DRIFT_MAX : _calRes.drift);
    if (_calRes.sensorMode) {                // 센서로 잰 측정은 원점 시간을 계산해 넣는다
        ws.sensorRun = _calRes.sensorRun;
        SettingsRules::recomputeHomeTime(ws);
    }
    if (!SettingsRules::validWindow(ws)) {
        _snd.play(Snd::ERROR_BEEP);
        message("NOT SAVED", "OUT OF RANGE", now, true, Level::TOP);
        return;
    }
    _s = tmp;
    Store::saveSettings(_s);
    pushSettings((uint8_t)(1 << w), (uint8_t)(1 << w));
    _snd.play(Snd::COMMIT);
    ActLog::add(ActLog::USER, "측정 결과 저장: W%u", (unsigned)(w + 1));
    Serial.printf("[set] saved W%u calibration: up %ld cs, down %ld cs, Imax up %ld dn %ld mA, drift dn %ld cs\n",
                  (unsigned)(w + 1), (long)ws.upTime, (long)ws.downTime, (long)ws.iMaxUp, (long)ws.iMaxDn,
                  (long)ws.driftDn);
    // 측정은 리밋을 풀어야 시작하므로 끝나면 다시 넣으라고 안내한다
    message("SAVED", "SET LIMIT AGAIN", now, true, Level::TOP);
}

void Ui::menuShort(uint32_t now) {
    switch (_lv) {
    case Level::TOP:
        switch (_top) {
        case 0: _list = ListKind::HW; _idx = 0; _lv = Level::LIST; break;
        case 1: case 2:
            _list = ListKind::WIN; _listWin = (uint8_t)(_top - 1); _idx = 0; _lv = Level::LIST; break;
        case 3: _idx = 0; _lv = Level::CAL_SELECT; break;
        case 4: _list = ListKind::TEMP; _idx = 0; _lv = Level::LIST; break;
        case TOP_VAR: _list = ListKind::VAR; _idx = 0; _lv = Level::LIST; break;
        case 6: _page = 0; _lv = Level::DIAG; break;
        case 7: _list = ListKind::SOUND; _idx = 0; _lv = Level::LIST; break;
        case 8: _page = 0; _lv = Level::LOG; break;
        case 9: _page = 0; _lv = Level::INFO; break;
        case 10:
            // 지금 시각에서 시작한다 (RTC가 없거나 맞춘 적이 없으면 2026-01-01 00:00)
            if (!clockNow(millis(), _clkEdit)) _clkEdit = { 2026, 1, 1, 0, 0, 0 };
            _list = ListKind::CLOCK; _idx = 0; _lv = Level::LIST; break;
        case 11: _page = 0; _lv = Level::WIFI; break;
        default: exitMenu(); break;
        }
        break;
    case Level::LIST:
        if (_idx >= listCount()) {                                  // BACK
            if (_menuDirect) exitMenu();                            // 변온관리에서 바로 들어왔으면 온도 화면으로
            else _lv = Level::TOP;
            break;
        }
        _val = getField(_s, _idx);
        _lv = Level::EDIT;
        break;
    case Level::EDIT:
        saveField(now);
        break;
    case Level::CAL_SELECT: {
        if (_idx >= 2) { _lv = Level::TOP; break; }
        uint8_t w = _idx;
        _calWin = w;
        const WindowSettings& ws = _s.win[w];
        if (ws.limitPct < PCT_MAX) { message("CALIBRATE", "LIMIT IS ON", now, false, Level::CAL_SELECT); break; }
        if (_st.win[w].state == WinState::FAULT) { message("CALIBRATE", "CLEAR FAULT", now, false, Level::CAL_SELECT); break; }
        _lv = Level::CAL_CONFIRM;
        break;
    }
    case Level::CAL_CONFIRM: {
        Job j = {};
        j.type = JobType::CALIBRATE;
        j.source = JobSource::ENCODER;
        j.window = _calWin;
        ActLog::add(ActLog::USER, "측정 시작: W%u", (unsigned)(_calWin + 1));
        if (!ControlTask::sendJob(j)) { _snd.play(Snd::ERROR_BEEP); break; }
        _calSeen = false;
        _calStartMs = now;
        _lv = Level::CAL_RUN;
        break;
    }
    case Level::CAL_RUN: {
        Alert a = { AlertType::STOP_ALL, 0xFF, Cause::NONE };     // 짧게 누르면 측정 중단
        ActLog::add(ActLog::USER, "측정 중단: W%u", (unsigned)(_calWin + 1));
        ControlTask::sendAlert(a);
        break;
    }
    case Level::CAL_RESULT:
        _calYes = true;
        _lv = Level::CAL_SAVE;
        break;
    case Level::CAL_SAVE:
        if (_calYes) saveCalibration(now);
        else message("NOT SAVED", "", now, false, Level::TOP);
        break;
    case Level::DIAG:
    case Level::LOG:
    case Level::INFO:
        _lv = Level::TOP;
        break;
    case Level::WIFI:
        // 3쪽(WPS)에서 누르면 WPS 시작, 다른 쪽은 돌아간다 (2026-12-03)
        if (_page == 2) { ActLog::add(ActLog::USER, "WPS 시작 (메뉴)"); Net::startWps(); _snd.play(Snd::COMMIT); }
        else _lv = Level::TOP;
        break;
    case Level::MSG:
        if (_msgWait) _lv = _msgNext;
        break;
    }
}

void Ui::menuSteps(const int8_t* dirs, const uint32_t* gaps, uint8_t n, uint32_t now) {
    (void)now;
    bool changed = false, bumped = false;
    for (uint8_t k = 0; k < n; k++) {
        int8_t d = dirs[k];
        switch (_lv) {
        case Level::TOP: {
            int t = _top + d;
            if (t < 0 || t >= TOP_COUNT) { bumped = true; break; }
            _top = (uint8_t)t; changed = true; break;
        }
        case Level::LIST: {
            int t = _idx + d;                      // 마지막 칸은 BACK
            if (t < 0 || t > listCount()) { bumped = true; break; }
            _idx = (uint8_t)t; changed = true; break;
        }
        case Level::EDIT: {
            const FieldDef& f = field(_idx);
            int32_t mul = stepSize(f.step, gaps[k]);
            bool b = false;
            int32_t v = stepField(_idx, _val, d, mul, b);
            if (b) bumped = true;
            if (v != _val) { _val = v; changed = true; }
            break;
        }
        case Level::CAL_SELECT: {
            int t = _idx + d;
            if (t < 0 || t > 2) { bumped = true; break; }
            _idx = (uint8_t)t; changed = true; break;
        }
        case Level::CAL_RESULT: {
            int t = _page + d;
            if (t < 0 || t > CAL_PAGES - 1) { bumped = true; break; }
            _page = (uint8_t)t; changed = true; break;
        }
        case Level::CAL_SAVE:
            _calYes = !_calYes; changed = true; break;
        case Level::DIAG: {
            uint8_t pages = _st.temp.found ? 5 : 3;
            int t = _page + d;
            if (t < 0 || t >= pages) { bumped = true; break; }
            _page = (uint8_t)t; changed = true; break;
        }
        case Level::LOG: {
            int t = _page + d;
            if (t < 0 || t >= (_log.count() ? _log.count() : 1)) { bumped = true; break; }
            _page = (uint8_t)t; changed = true; break;
        }
        case Level::INFO:
        case Level::WIFI: {
            int t = _page + d;
            if (t < 0 || t > 2) { bumped = true; break; }
            _page = (uint8_t)t; changed = true; break;
        }
        default:
            break;
        }
    }
    if (changed) _snd.play(Snd::CLICK);
    else if (bumped) _snd.play(Snd::BUMP);
}

void Ui::menuTick(uint32_t now) {
    if (_lv == Level::MSG && !_msgWait && (int32_t)(now - _msgUntil) >= 0) _lv = _msgNext;

    if (_lv == Level::CAL_RUN) {
        const WindowStatus& w = _st.win[_calWin];
        if (w.state == WinState::CALIBRATING) _calSeen = true;
        char l0[17];
        if (_calSeen && w.state != WinState::CALIBRATING) {
            _calRes = w.cal;
            if (_calRes.phase == CalPhase::DONE && !_calRes.outOfRange) {
                _page = 0;
                _lv = Level::CAL_RESULT;
            } else if (_calRes.outOfRange) {
                // 끝까지 갔지만 값이 범위 밖 (2층은 phase를 FAILED, 원인을 NONE으로 둔다)
                snprintf(l0, sizeof(l0), "CAL W%u FAILED", (unsigned)(_calWin + 1));
                message(l0, "OUT OF RANGE", now, true, Level::TOP);
            } else if (_calRes.failCause == Cause::NONE) {
                snprintf(l0, sizeof(l0), "CAL W%u STOPPED", (unsigned)(_calWin + 1));
                message(l0, "", now, true, Level::TOP);
            } else {
                snprintf(l0, sizeof(l0), "CAL W%u FAILED", (unsigned)(_calWin + 1));
                message(l0, Fmt::faultLong(_calRes.failCause), now, true, Level::TOP);
            }
        } else if (!_calSeen && now - _calStartMs > 3000) {
            snprintf(l0, sizeof(l0), "CAL W%u FAILED", (unsigned)(_calWin + 1));
            message(l0, "NOT ACCEPTED", now, true, Level::TOP);
        }
        _lastInputMs = now;                        // 측정 중에는 메뉴 시간 제한을 두지 않는다
    }

    // 2분 동안 조작이 없으면 저장하지 않고 나간다
    if (now - _lastInputMs >= MENU_TIMEOUT_MS && !anyMoving()) { _menuTimeout = true; exitMenu(); }
}

void Ui::drawMenu() {
    char l0[17], l1[17], b[17];
    memset(l1, 0, sizeof(l1));

    switch (_lv) {
    case Level::TOP:
        header(l0, "SETUP", (uint16_t)(_top + 1), TOP_COUNT);
        snprintf(l1, sizeof(l1), "%s", TOP_ITEMS[_top]);
        break;
    case Level::LIST:
    case Level::EDIT: {
        char left[17];
        const char* prefix = _list == ListKind::WIN ? (_listWin == 0 ? "W1 " : "W2 ")
                           : (_list == ListKind::CLOCK ? "CLK " : "");
        if (_idx >= listCount()) {
            const char* title = _list == ListKind::WIN ? (_listWin == 0 ? "WINDOW 1" : "WINDOW 2")
                              : _list == ListKind::VAR ? "VAR TEMP"
                              : (_list == ListKind::TEMP ? "TEMP CONTROL"
                              : (_list == ListKind::HW ? "HARDWARE"
                              : (_list == ListKind::CLOCK ? "CLOCK" : "SOUND")));
            snprintf(l0, sizeof(l0), "%-16s", title);
            strcpy(l1, "BACK");
            break;
        }
        snprintf(left, sizeof(left), "%s%s", prefix, field(_idx).name);
        header(l0, left, (uint16_t)(_idx + 1), listCount());
        // 값을 바꾸는 중에는 값 앞에 >를 붙인다
        fmtField(b, _idx, _lv == Level::EDIT ? _val : getField(_s, _idx));
        snprintf(l1, sizeof(l1), "%s%s", _lv == Level::EDIT ? ">" : "", b);
        break;
    }
    case Level::CAL_SELECT:
        snprintf(l0, sizeof(l0), "CALIBRATE");
        snprintf(l1, sizeof(l1), "%s", _idx == 0 ? "WINDOW 1" : (_idx == 1 ? "WINDOW 2" : "BACK"));
        break;
    case Level::CAL_CONFIRM:
        snprintf(l0, sizeof(l0), "CAL W%u", (unsigned)(_calWin + 1));
        strcpy(l1, "PRESS TO START");
        break;
    case Level::CAL_RUN: {
        const WindowStatus& w = _st.win[_calWin];
        const char* ph = "START";
        switch (w.cal.phase) {
        case CalPhase::DOWN_FIRST: ph = "DOWN"; break;
        case CalPhase::WAIT_1: case CalPhase::WAIT_2: case CalPhase::WAIT_3: case CalPhase::WAIT_4: ph = "WAIT"; break;
        case CalPhase::UP: ph = "UP"; break;
        case CalPhase::DOWN: ph = "DOWN"; break;
        case CalPhase::UP2: ph = "UP2"; break;
        default: break;
        }
        char phb[9];
        if (w.cal.phase == CalPhase::DOWN2 || w.cal.phase == CalPhase::PAUSE) {
            // 몇 번째로 끊었는지: DN 3/10 (쉬는 동안은 줄 끝 방향 글자가 빈칸)
            snprintf(phb, sizeof(phb), "DN %u/%u", (unsigned)w.cal.pauses, (unsigned)CAL_PAUSE_COUNT);
            ph = phb;
        }
        snprintf(l0, sizeof(l0), "CAL W%u %-8s", (unsigned)(_calWin + 1), ph);
        l0[15] = w.dir > 0 ? '^' : (w.dir < 0 ? 'v' : ' ');
        l0[16] = 0;
        char t[8], a[10];
        Fmt::secs(t, w.cal.elapsed, 5);
        Fmt::amps(a, w.cal.currentMa);
        snprintf(l1, sizeof(l1), " %ss %7s", t, a);
        break;
    }
    case Level::CAL_RESULT: {
        // 상승, 하강, 원점(센서로 잰 측정만), 최대 운전 전류(잰 값 × 1.3), 평균 전류, 저장
        // 두 번째 상승은 확인용이라 저장하지 않는다. 하강 흘러내림은 저장해 위치 계산에 쓴다 (2026-12-10)
        static const char* const NAMES[CAL_PAGES] = { "UP TIME", "DOWN TIME", "HOME TIME", "I MAX", "I AVG",
                                                      "UP2", "DRIFT DN", "SAVE" };
        char left[17];
        snprintf(left, sizeof(left), "W%u %s", (unsigned)(_calWin + 1), NAMES[_page]);
        header(l0, left, (uint16_t)(_page + 1), CAL_PAGES);
        char x[10], y[10];
        switch (_page) {
        case 0: Fmt::secs2(b, _calRes.upTime); snprintf(l1, sizeof(l1), " %ss", b); break;
        case 1: Fmt::secs2(b, _calRes.downTime); snprintf(l1, sizeof(l1), " %ss", b); break;
        case 2:
            if (_calRes.sensorMode) {
                WindowSettings t = _s.win[_calWin];
                t.upTime = _calRes.upTime; t.downTime = _calRes.downTime; t.sensorRun = _calRes.sensorRun;
                SettingsRules::recomputeHomeTime(t);
                Fmt::secs2(b, t.homeTime); snprintf(l1, sizeof(l1), " %ss", b);
            } else {
                strcpy(l1, " NO SENSOR");
            }
            break;
        case 3: Fmt::amps(x, _calRes.iMaxUp); Fmt::amps(y, _calRes.iMaxDn); snprintf(l1, sizeof(l1), "^%s v%s", x, y); break;
        case 4: Fmt::amps(x, _calRes.iAvgUp); Fmt::amps(y, _calRes.iAvgDn); snprintf(l1, sizeof(l1), "^%s v%s", x, y); break;
        case 5: Fmt::secs2(b, _calRes.upTime2); snprintf(l1, sizeof(l1), " %ss", b); break;
        case 6: {
            cs_t d = _calRes.drift < 0 ? -_calRes.drift : _calRes.drift;
            Fmt::secs2(b, d);
            snprintf(l1, sizeof(l1), " %s%ss x%u", _calRes.drift < 0 ? "-" : "", b, (unsigned)_calRes.pauses);
            break;
        }
        default: strcpy(l1, " PRESS TO SAVE"); break;
        }
        break;
    }
    case Level::CAL_SAVE:
        snprintf(l0, sizeof(l0), "W%u SAVE RESULT?", (unsigned)(_calWin + 1));
        // 고른 쪽을 [ ]로 감싼다
        strcpy(l1, _calYes ? "[YES]  NO" : " YES  [NO]");
        break;
    case Level::DIAG: {
        uint8_t pages = _st.temp.found ? 5 : 3;
        if (_page == 0) {
            header(l0, "DIAG SENSOR", 1, pages);
            const char* s[2];
            for (uint8_t i = 0; i < 2; i++) {
                const WindowStatus& w = _st.win[i];
                if (!_s.win[i].homeSensAuto || w.sensorAbsent) s[i] = "--";
                else if (w.sensorError) s[i] = "ERR";
                else if (w.sensor == SensorState::PRESENT) s[i] = "ON";
                else if (w.sensor == SensorState::ABSENT) s[i] = "OFF";
                else s[i] = "--";
            }
            snprintf(l1, sizeof(l1), "S1 %-4s S2 %s", s[0], s[1]);
        } else if (_page <= 2) {
            uint8_t i = (uint8_t)(_page - 1);
            const WindowStatus& w = _st.win[i];
            char left[17];
            snprintf(left, sizeof(left), "DIAG W%u I", (unsigned)(i + 1));
            header(l0, left, _page + 1, pages);
            char m[10], u[10], d[10];
            Fmt::amps(m, w.moveMaxMa);
            Fmt::amps(u, w.overloadUpMa);
            Fmt::amps(d, w.overloadDnMa);
            snprintf(l1, sizeof(l1), "%s ^%s v%s", m, u, d);
        } else if (_page == 4) {
            // 마지막 동작 (2026-12-22): "W14 40.0% G" 이유 번호, 목표 환기량, G 선 뒤 기다림, M 움직이는 중, 밤이면 N
            header(l0, "DIAG MOVE", 5, pages);
            char s[10];
            fmtFixed(s, sizeof(s), _st.temp.step, 10, false);
            uint8_t w = (uint8_t)(_st.temp.why >> 8);
            snprintf(l1, sizeof(l1), "W%u %s%%%s%s", (unsigned)(_st.temp.why & 0xFF), s,
                     (w & 1) ? " G" : ((w & 2) ? " M" : ""), (_st.temp.flags & 8) ? " N" : "");
        } else {
            // 속도와 예측 (2026-12-22): "V+0.123 P25.68", P는 그대로 두면 12분 뒤, 6분 모이기 전은 -
            header(l0, "DIAG TEMP", 4, pages);
            char v[10], p[10];
            bool rdy = _st.temp.flags & 1;
            fmtFixed(v, sizeof(v), _st.temp.vel, 1000, !rdy);
            fmtFixed(p, sizeof(p), _st.temp.pred, 100, !rdy);
            snprintf(l1, sizeof(l1), "V%s%s P%s", rdy && _st.temp.vel >= 0 ? "+" : "", v, p);
        }
        break;
    }
    case Level::LOG:
        if (_log.count() == 0) {
            strcpy(l0, "ERROR LOG");
            strcpy(l1, "NO ERRORS");
        } else {
            const ErrorEntry& e = _log.newest(_page);
            const char* w = e.window == 1 ? "W1" : (e.window == 2 ? "W2" : "ALL");
            snprintf(l0, sizeof(l0), "LOG %u/%u  %s", (unsigned)(_page + 1), (unsigned)_log.count(), w);
            snprintf(l1, sizeof(l1), "%-15s%c", Fmt::causeLog(e.cause), e.acked ? ' ' : '*');
        }
        break;
    case Level::INFO:
        if (_page == 0) {
            Fmt::splashTop(l0, PRODUCT_NAME, FW_VERSION_MAJOR, FW_VERSION_MINOR);
            strcpy(l1, _dateLine);
        } else if (_page == 1) {
            header(l0, "BUILD TIME", 2, 3);
            snprintf(l1, sizeof(l1), "%s", _time);
        } else {
            header(l0, "INFO", 3, 3);
            strcpy(l1, _model == Model::W50 ? "MODEL 50W" : "MODEL 300W");
        }
        break;
    case Level::WIFI: {
        Net::Info n = Net::info();
        if (_page == 0) {
            const char* st = n.state == Net::State::CONNECTED ? "WIFI OK" : n.state == Net::State::CONNECTING ? "WIFI NO LINK"
                           : n.state == Net::State::WPS ? "WIFI WPS" : "WIFI NOT SET";
            if (n.state == Net::State::CONNECTED) snprintf(l0, sizeof(l0), "%-10s%4ddB", st, n.rssi);
            else snprintf(l0, sizeof(l0), "%s", st);
            snprintf(l1, sizeof(l1), "%.16s", n.state == Net::State::CONNECTED ? n.ip : n.ssid);
        } else if (_page == 1) {
            header(l0, "TELEGRAM", 2, 3);
            if (n.otaRunning) snprintf(l1, sizeof(l1), "UPDATE %u%%", (unsigned)n.otaPct);
            else strcpy(l1, !n.botSet ? "BOT NOT SET" : (n.botOk ? "BOT OK" : "BOT NO REPLY"));
        } else {
            header(l0, "WPS", 3, 3);
            strcpy(l1, n.state == Net::State::WPS ? "PRESS ROUTER WPS" : "PRESS TO START");
        }
        break;
    }
    case Level::MSG:
        strcpy(l0, _msg0);
        strcpy(l1, _msg1);
        break;
    }
    _lcd.setLine(0, l0);
    _lcd.setLine(1, l1);
}

}  // namespace

namespace UiTask {

void begin(Model model, const Settings& s, const ErrorLog& log, uint16_t bootCount,
           const char* buildDate, const char* buildTime) {
    s_ui.begin(model, s, log, bootCount, buildDate, buildTime);
}

}  // namespace UiTask
