#include "Settings.h"
#include "config.h"
#include <string.h>

namespace SettingsRules {

void defaultsWindow(WindowSettings& w) {
    w.upTime       = CS_EMPTY;   // 비어 있으면 모델 기본값 (fillModelDefaults)
    w.downTime     = CS_EMPTY;
    w.homeTime     = CS_EMPTY;
    w.backoff      = 150;        // 1.5초
    w.sensorRun    = CS_EMPTY;
    w.limitPct     = PCT_MAX;    // 99.9 = 리밋 없음
    w.iMaxUp       = -1;
    w.iMaxDn       = -1;
    w.maxRunS      = -1;         // 상승 시간의 1.2배
    w.homeSensAuto = false;      // 원점 센서는 기본으로 쓰지 않는다 (2026-11-22)
    w.link         = true;
    w.driftDn      = 0;          // 하강 흘러내림 없음 (측정하면 채워짐, 2026-12-10)
}

void defaultsTemp(TempSettings& t) {
    t.sensorAuto = false;     // 기본 구성은 온도 센서 없음 (2026-11-28)
    t.setT       = 280;
    t.deadband   = 5;
    t.periodS    = 60;
    t.step       = 500;
    t.stepAdd    = 250;
    t.stepMax    = 3000;
    t.slopeMin   = 3;          // 효과가 3분이면 끝나서 5분에서 줄임 (2026-12-02)
    t.aheadMin   = 3;
    t.t4         = 0;
    t.t20        = 500;
    t.offset     = 0;
}

// 변온관리 기본값 (2026-12-06 사용자 결정). 일출·일몰 보정 30분, 환기는 20초 열고 2도나 3분
void defaultsVar(VarTempSettings& v) {
    v.riseMin   = 30;
    v.setMin    = 30;
    v.amMin     = 120;
    v.pmMin     = 120;
    v.amOpenS   = 20;
    v.pmOpenS   = 20;
    v.amHoldMin = 3;
    v.pmHoldMin = 3;
    v.amDrop    = 20;
    v.pmDrop    = 20;
    v.amEarly   = 200;
    v.dayT      = 250;
    v.eveT      = 200;
    v.minT      = 150;
}

void defaults(Settings& s) {
    s.version = SETTINGS_VERSION;
    defaultsWindow(s.win[0]);
    defaultsWindow(s.win[1]);
    defaultsTemp(s.temp);
    s.clickSound = true;
    s.alarmSound = true;
    s.relayUse   = false;     // 기본 구성은 MC 없음 (2026-11-28)
    s.basicAcked = false;
    defaultsVar(s.vt);
    s.ventExp    = 0;         // 개도 그대로 (2026-12-22)
}

bool fillModelDefaults(WindowSettings& w, Model m) {
    bool w300 = m == Model::W300;
    bool used = false;
    cs_t travel = w300 ? DEFAULT_TRAVEL_CS_300W : DEFAULT_TRAVEL_CS_50W;
    int32_t imax = w300 ? DEFAULT_IMAX_MA_300W : DEFAULT_IMAX_MA_50W;
    if (w.upTime < 0)   { w.upTime = travel; used = true; }
    if (w.downTime < 0) { w.downTime = travel; used = true; }
    if (w.homeTime < 0) { w.homeTime = w300 ? DEFAULT_HOME_CS_300W : DEFAULT_HOME_CS_50W; used = true; }
    if (w.iMaxUp < 0)   { w.iMaxUp = imax; used = true; }
    if (w.iMaxDn < 0)   { w.iMaxDn = imax; used = true; }
    return used;
}

static bool inRangeOrEmpty(cs_t v, cs_t lo, cs_t hi) {
    return v == CS_EMPTY || (v >= lo && v <= hi);
}

cs_t sensorPoint(const WindowSettings& w) {
    cs_t home = w.homeTime > 0 ? w.homeTime : 0;
    if (w.backoff <= 0) return home;
    if (w.upTime <= 0 || w.downTime <= 0) return home + w.backoff;
    return home + (cs_t)((int64_t)w.backoff * w.upTime / w.downTime);   // 되내림은 하강이므로 상승 기준으로
}

bool validWindow(const WindowSettings& w) {
    if (!inRangeOrEmpty(w.upTime, RANGE_TIME_MIN, RANGE_TIME_MAX)) return false;
    if (!inRangeOrEmpty(w.downTime, RANGE_TIME_MIN, RANGE_TIME_MAX)) return false;
    if (!inRangeOrEmpty(w.homeTime, 0, RANGE_HOME_MAX)) return false;
    if (w.backoff < 0 || w.backoff > RANGE_BACKOFF_MAX) return false;
    if (w.iMaxUp != -1 && (w.iMaxUp < RANGE_IMAX_MIN || w.iMaxUp > RANGE_IMAX_MAX)) return false;
    if (w.iMaxDn != -1 && (w.iMaxDn < RANGE_IMAX_MIN || w.iMaxDn > RANGE_IMAX_MAX)) return false;
    if (w.maxRunS != -1 && (w.maxRunS < RANGE_MAXRUN_MIN || w.maxRunS > RANGE_MAXRUN_MAX)) return false;
    if (w.limitPct < PCT_MIN || w.limitPct > PCT_MAX) return false;
    if (w.driftDn < 0 || w.driftDn > RANGE_DRIFT_MAX) return false;
    if (w.homeTime >= 0 && w.upTime >= 0 && w.homeTime >= w.upTime) return false;
    if (w.maxRunS != -1 && w.upTime >= 0 && (cs_t)w.maxRunS * 100 < w.upTime) return false;
    return true;
}

bool validTemp(const TempSettings& t) {
    if (t.setT < 0 || t.setT > 500) return false;
    if (t.deadband < 5 || t.deadband > 50) return false;
    if (t.periodS < 10 || t.periodS > 600) return false;
    if (t.step < 50 || t.step > 6000) return false;
    if (t.stepAdd < 0 || t.stepAdd > 3000) return false;
    if (t.stepMax < 50 || t.stepMax > 12000) return false;
    if (t.stepMax < t.step) return false;
    if (t.slopeMin < 1 || t.slopeMin > 30) return false;
    if (t.aheadMin > 15) return false;
    if (t.t4 < -500 || t.t4 > 500) return false;
    if (t.t20 < 0 || t.t20 > 1500) return false;
    if (t.t20 <= t.t4) return false;
    if (t.offset < -50 || t.offset > 50) return false;
    return true;
}

static bool minutesOk(uint8_t m) { return m <= RANGE_VT_MIN_MAX && m % RANGE_VT_MIN_STEP == 0; }
static bool tempOk(int16_t t) { return t >= RANGE_TEMP_MIN && t <= RANGE_TEMP_MAX; }

bool validVar(const VarTempSettings& v) {
    if (!minutesOk(v.riseMin) || !minutesOk(v.setMin) || !minutesOk(v.amMin) || !minutesOk(v.pmMin)) return false;
    if (v.amOpenS < RANGE_VT_OPEN_MIN || v.amOpenS > RANGE_VT_OPEN_MAX) return false;
    if (v.pmOpenS < RANGE_VT_OPEN_MIN || v.pmOpenS > RANGE_VT_OPEN_MAX) return false;
    if (v.amHoldMin < RANGE_VT_HOLD_MIN || v.amHoldMin > RANGE_VT_HOLD_MAX) return false;
    if (v.pmHoldMin < RANGE_VT_HOLD_MIN || v.pmHoldMin > RANGE_VT_HOLD_MAX) return false;
    if (v.amDrop < RANGE_VT_DROP_MIN || v.amDrop > RANGE_VT_DROP_MAX) return false;
    if (v.pmDrop < RANGE_VT_DROP_MIN || v.pmDrop > RANGE_VT_DROP_MAX) return false;
    return tempOk(v.amEarly) && tempOk(v.dayT) && tempOk(v.eveT) && tempOk(v.minT);
}

bool validVentExp(int16_t e) { return e >= RANGE_VENTEXP_MIN && e <= RANGE_VENTEXP_MAX; }

bool valid(const Settings& s) {
    return validWindow(s.win[0]) && validWindow(s.win[1]) && validTemp(s.temp) && validVar(s.vt) && validVentExp(s.ventExp);
}

// ------------------------------------------------------------
//  저장 모양의 역사. 옛 모양은 그때의 구조체를 그대로 얼려 둔다.
//  WindowSettings나 TempSettings의 모양이 바뀌면 그 옛 모양도 여기에 따로 얼려 둔다.
// ------------------------------------------------------------
namespace {
struct WindowSettingsV5 {           // 3, 4, 5의 창 설정 (2026-11-22 ~ 2026-12-09)
    cs_t     upTime;
    cs_t     downTime;
    cs_t     homeTime;
    cs_t     backoff;
    cs_t     sensorRun;
    int16_t  limitPct;
    int32_t  iMaxUp;
    int32_t  iMaxDn;
    int16_t  maxRunS;
    bool     homeSensAuto;
    bool     link;
};

struct SettingsV5 {                 // 2026-12-06 ~ 2026-12-09
    uint16_t         version;
    WindowSettingsV5 win[2];
    TempSettings     temp;          // 3 ~ 6 같은 모양
    bool             clickSound;
    bool             alarmSound;
    bool             relayUse;
    bool             basicAcked;
    VarTempSettings  vt;            // 5, 6 같은 모양
};

struct SettingsV6 {                 // 2026-12-10 ~ 2026-12-21
    uint16_t         version;
    WindowSettings   win[2];        // 6, 7 같은 모양
    TempSettings     temp;
    bool             clickSound;
    bool             alarmSound;
    bool             relayUse;
    bool             basicAcked;
    VarTempSettings  vt;
};

struct SettingsV3 {                 // 2026-11-22 ~ 2026-11-27
    uint16_t         version;
    WindowSettingsV5 win[2];        // 3, 4, 5는 같은 모양
    TempSettings   temp;            // 3과 4는 같은 모양
    bool           clickSound;
    bool           alarmSound;
};

struct SettingsV4 {                 // 2026-11-28 ~ 2026-12-06
    uint16_t         version;
    WindowSettingsV5 win[2];        // 3, 4, 5는 같은 모양
    TempSettings   temp;            // 3, 4, 5는 같은 모양
    bool           clickSound;
    bool           alarmSound;
    bool           relayUse;
    bool           basicAcked;
};

// 3 → 4: 구성 항목이 생김. 새 항목은 기본 구성 값(MC 없음, 경고 확인 전)
void v3to4(const SettingsV3& o, SettingsV4& s) {
    Settings d;
    defaults(d);
    s.version = 4;
    s.win[0] = o.win[0];
    s.win[1] = o.win[1];
    s.temp = o.temp;
    s.clickSound = o.clickSound;
    s.alarmSound = o.alarmSound;
    s.relayUse = d.relayUse;
    s.basicAcked = d.basicAcked;
}

// 4 → 5: 변온관리가 생김. 경고 없이 기본값으로 채운다 (2026-12-06 사용자 결정)
void v4to5(const SettingsV4& o, SettingsV5& s) {
    Settings d;
    defaults(d);
    s.version = 5;
    s.win[0] = o.win[0];
    s.win[1] = o.win[1];
    s.temp = o.temp;
    s.clickSound = o.clickSound;
    s.alarmSound = o.alarmSound;
    s.relayUse = o.relayUse;
    s.basicAcked = o.basicAcked;
    s.vt = d.vt;
}

// 5 → 6: 창별 하강 흘러내림이 생김. 0(보정 없음)으로 채운다 (2026-12-10)
void win5to6(const WindowSettingsV5& o, WindowSettings& w) {
    w.upTime = o.upTime;
    w.downTime = o.downTime;
    w.homeTime = o.homeTime;
    w.backoff = o.backoff;
    w.sensorRun = o.sensorRun;
    w.limitPct = o.limitPct;
    w.iMaxUp = o.iMaxUp;
    w.iMaxDn = o.iMaxDn;
    w.maxRunS = o.maxRunS;
    w.homeSensAuto = o.homeSensAuto;
    w.link = o.link;
    w.driftDn = 0;
}

void v6to7(const SettingsV6& o, Settings& s) {
    defaults(s);
    s.win[0] = o.win[0];
    s.win[1] = o.win[1];
    s.temp = o.temp;
    s.clickSound = o.clickSound;
    s.alarmSound = o.alarmSound;
    s.relayUse = o.relayUse;
    s.basicAcked = o.basicAcked;
    s.vt = o.vt;
    s.ventExp = 0;
}

void v5to6(const SettingsV5& o, SettingsV6& s) {
    s.version = 6;
    win5to6(o.win[0], s.win[0]);
    win5to6(o.win[1], s.win[1]);
    s.temp = o.temp;
    s.clickSound = o.clickSound;
    s.alarmSound = o.alarmSound;
    s.relayUse = o.relayUse;
    s.basicAcked = o.basicAcked;
    s.vt = o.vt;
}
}  // namespace

static_assert(sizeof(Settings) <= SETTINGS_RAW_MAX && sizeof(SettingsV3) <= SETTINGS_RAW_MAX
              && sizeof(SettingsV4) <= SETTINGS_RAW_MAX && sizeof(SettingsV5) <= SETTINGS_RAW_MAX
              && sizeof(SettingsV6) <= SETTINGS_RAW_MAX,
              "SETTINGS_RAW_MAX를 늘린다");

LoadResult load(const void* raw, size_t n, Settings& out) {
    if (raw == nullptr || n < sizeof(uint16_t)) return LOAD_NONE;
    uint16_t ver;
    memcpy(&ver, raw, sizeof(ver));
    Settings s;
    if (ver == SETTINGS_VERSION) {
        if (n != sizeof(Settings)) return LOAD_NONE;
        memcpy(&s, raw, sizeof(s));
    } else if (ver == 6) {
        if (n != sizeof(SettingsV6)) return LOAD_NONE;
        SettingsV6 o;
        memcpy(&o, raw, sizeof(o));
        v6to7(o, s);
    } else if (ver == 5) {
        if (n != sizeof(SettingsV5)) return LOAD_NONE;
        SettingsV5 o;
        memcpy(&o, raw, sizeof(o));
        SettingsV6 m6;
        v5to6(o, m6);
        v6to7(m6, s);
    } else if (ver == 4) {
        if (n != sizeof(SettingsV4)) return LOAD_NONE;
        SettingsV4 o;
        memcpy(&o, raw, sizeof(o));
        SettingsV5 m5;
        v4to5(o, m5);
        SettingsV6 m6;
        v5to6(m5, m6);
        v6to7(m6, s);
    } else if (ver == 3) {
        if (n != sizeof(SettingsV3)) return LOAD_NONE;
        SettingsV3 o;
        memcpy(&o, raw, sizeof(o));
        SettingsV4 m;
        v3to4(o, m);
        SettingsV5 m5;
        v4to5(m, m5);
        SettingsV6 m6;
        v5to6(m5, m6);
        v6to7(m6, s);
        // 다음 버전이 생기면: 7 → 8을 여기와 위에 이어 부른다
    } else {
        return LOAD_NONE;            // 2 이하, 또는 이 펌웨어보다 새 버전
    }
    s.version = SETTINGS_VERSION;
    if (!valid(s)) return LOAD_NONE;
    out = s;
    return ver == SETTINGS_VERSION ? LOAD_OK : LOAD_MIGRATED;
}

bool calInRange(const CalStatus& c) {
    if (c.upTime < RANGE_TIME_MIN || c.upTime > RANGE_TIME_MAX) return false;
    if (c.downTime < RANGE_TIME_MIN || c.downTime > RANGE_TIME_MAX) return false;
    if (c.sensorMode && (c.sensorRun < 0 || c.sensorRun >= c.upTime)) return false;
    if (c.iMaxUp < RANGE_IMAX_MIN || c.iMaxUp > RANGE_IMAX_MAX) return false;
    if (c.iMaxDn < RANGE_IMAX_MIN || c.iMaxDn > RANGE_IMAX_MAX) return false;
    return true;
}

pct_t pctFromPos(cs_t pos, cs_t home, cs_t top) {
    // bottom과 home 사이는 0.0~1.0으로 비례해서 보인다 (2026-11-25 변경). 0보다 위면 적어도 0.1
    if (pos < home) {
        if (pos <= 0) return PCT_CLOSE;
        pct_t p = (pct_t)(((int64_t)pos * PCT_MIN * 2 + home) / (2 * (int64_t)home));
        return p < 1 ? 1 : (p > PCT_MIN ? PCT_MIN : p);
    }
    cs_t span = top - home;
    if (span <= 0 || pos <= home) return PCT_MIN;
    int64_t p = PCT_MIN + ((int64_t)(pos - home) * (PCT_MAX - PCT_MIN) * 2 + span) / (2 * (int64_t)span);
    if (p > PCT_MAX) p = PCT_MAX;
    return (pct_t)p;
}

cs_t posFromPct(pct_t pct, cs_t home, cs_t top) {
    cs_t span = top - home;
    if (pct <= PCT_MIN || span <= 0) return home;
    if (pct >= PCT_MAX) return top;
    return home + (cs_t)(((int64_t)(pct - PCT_MIN) * span * 2 + (PCT_MAX - PCT_MIN)) / (2 * (PCT_MAX - PCT_MIN)));
}

cs_t limitPos(const WindowSettings& w, cs_t home, cs_t top) {
    if (w.limitPct >= PCT_MAX) return top;
    return posFromPct(w.limitPct, home, top);
}

void recomputeHomeTime(WindowSettings& w) {
    if (w.sensorRun < 0 || w.upTime <= 0 || w.downTime <= 0) return;
    cs_t back = (cs_t)((int64_t)w.backoff * w.upTime / w.downTime);
    cs_t h = w.sensorRun - back;
    if (h < 0) h = 0;
    if (h > RANGE_HOME_MAX || h >= w.upTime) return;
    w.homeTime = h;
}

}  // namespace SettingsRules
