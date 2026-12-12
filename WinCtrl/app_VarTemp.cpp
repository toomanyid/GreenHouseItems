#include "app_VarTemp.h"
#include "app_TempEstimator.h"
#include "Sun.h"

namespace {
const uint32_t OPEN_SETTLE_MS = 1000;     // 연 뒤 창이 움직이기 시작할 때까지 기다림
const uint32_t OPEN_TIMEOUT_MS = 300000;  // 여는 데 이보다 오래 걸리면 다 연 것으로 본다
const cs_t     OPEN_TOL_CS = 30;          // 이만큼 모자라도 이미 열린 것으로 본다 (온도제어와 같음)
}

namespace VarTempRules {

void applyShift(VtDay& d, const VarTempSettings& v) {
    d.riseC = d.rise + v.riseMin * 60u;
    d.setC = d.set > v.setMin * 60u ? d.set - v.setMin * 60u : 0;
    d.am = d.riseC + v.amMin * 60u;
    d.pm = d.setC > v.pmMin * 60u ? d.setC - v.pmMin * 60u : 0;
}

VtDay dayTimes(uint32_t clockS, const VarTempSettings& v) {
    TmParams p;
    VtDay d = {};
    d.rise = Sun::sunriseOfDay(clockS, p.latDeg, p.lonDeg, p.tzH);
    d.set = Sun::sunsetOfDay(clockS, p.latDeg, p.lonDeg, p.tzH);
    applyShift(d, v);
    return d;
}

const char* stageName(VtStage s) {
    switch (s) {
    case VtStage::MOR: return "MOR";
    case VtStage::AMV: return "AMV";
    case VtStage::DAY: return "DAY";
    case VtStage::PMV: return "PMV";
    case VtStage::EVE: return "EVE";
    case VtStage::NGT: return "NGT";
    default:           return "---";
    }
}

}  // namespace VarTempRules

static bool sameShift(const VarTempSettings& a, const VarTempSettings& b) {
    return a.riseMin == b.riseMin && a.setMin == b.setMin && a.amMin == b.amMin && a.pmMin == b.pmMin;
}

void VarTemp::startVent(bool pm, uint32_t now, bool tempValid, int16_t temp, const VarTempSettings& s,
                        const WinView v[2], Out& o) {
    uint8_t& st = pm ? _pm : _am;
    VentWhy& why = pm ? _whyPm : _whyAm;
    why = VentWhy::NONE;
    // 시작할 때 하한 아래면 하지 않는다 (온도를 모르면 하한을 볼 수 없으므로 하지 않는다)
    if (!tempValid || temp < s.minT) { st = VENT_SKIP; why = VentWhy::COLD; return; }
    cs_t open = (cs_t)(pm ? s.pmOpenS : s.amOpenS) * 100;
    uint8_t n = 0;
    for (uint8_t i = 0; i < 2; i++) {
        const WinView& w = v[i];
        if (!w.eligible) continue;          // 위치를 모르는 창은 원점부터 잡고 그만큼 연다 (2026-12-12)
        cs_t t = w.home + open;
        if (t > w.limit) t = w.limit;
        cs_t cur = w.posState == PosState::VALID ? w.pos : 0;
        if (cur >= t - OPEN_TOL_CS) continue;            // 이미 그만큼 이상 열림
        Job j = {};
        j.type = JobType::MOVE;
        j.source = JobSource::TEMP_CONTROL;
        j.window = i;
        j.target = t;
        o.jobs[n++] = j;
    }
    if (!n) { st = VENT_SKIP; why = VentWhy::OPEN_ALREADY; return; }                   // 이미 열려 있음 (또는 움직일 창이 없음)
    o.nJobs = n;
    st = VENT_RUN;
    _phase = OPENING;
    _ventPm = pm;
    _t0 = temp;
    _t0Valid = true;
    _openMs = now;
}

void VarTemp::endVent(VentWhy why, const WinView v[2], Out& o) {
    uint8_t n = 0;
    for (uint8_t i = 0; i < 2; i++) {
        const WinView& w = v[i];
        if (!w.eligible || w.posState == PosState::CLOSED) continue;
        Job j = {};
        j.type = JobType::CLOSE;
        j.source = JobSource::TEMP_CONTROL;
        j.window = i;
        j.target = -1;
        o.jobs[n++] = j;
    }
    o.nJobs = n;
    (_ventPm ? _pm : _am) = VENT_DONE;
    (_ventPm ? _whyPm : _whyAm) = why;
    _phase = IDLE;
}

VarTemp::Out VarTemp::tick(uint32_t now, uint32_t clockS, bool tempValid, int16_t temp, bool menu,
                           const VarTempSettings& s, const WinView v[2]) {
    Out o = {};
    o.ventLeftS = VENT_LEFT_NONE;
    o.target = TARGET_NONE;
    uint32_t day = clockS / 86400, tod = clockS % 86400;
    if (day != _day) {
        bool first = _day == 0xFFFFFFFF;
        _day = day;
        _t = VarTempRules::dayTimes(clockS, s);
        _shiftFor = s;
        // 켜거나 변온관리로 바꿨을 때 이미 지난 환기는 건너뛴다. 새 날(0시)은 둘 다 기다림
        _am = first && tod >= _t.am ? VENT_SKIP : VENT_WAIT;
        _pm = first && tod >= _t.pm ? VENT_SKIP : VENT_WAIT;
        _whyAm = _whyPm = VentWhy::PASSED;
    } else if (!sameShift(s, _shiftFor)) {
        VarTempRules::applyShift(_t, s);
        _shiftFor = s;
    }

    // 하던 환기: 다 연 뒤 holdMin분, 또는 열 때 온도에서 drop만큼 떨어지면 닫는다
    if (_phase != IDLE) {
        int16_t drop = _ventPm ? s.pmDrop : s.amDrop;
        uint32_t holdMs = (uint32_t)(_ventPm ? s.pmHoldMin : s.amHoldMin) * 60000u;
        if (_phase == OPENING) {
            bool moving = false;
            for (uint8_t i = 0; i < 2; i++) if (v[i].eligible && v[i].moving) moving = true;
            if ((now - _openMs >= OPEN_SETTLE_MS && !moving) || now - _openMs >= OPEN_TIMEOUT_MS) {
                _phase = HOLD;
                _holdMs = now;
            }
        }
        bool dropped = _t0Valid && tempValid && _t0 - temp >= drop;
        if (dropped || (_phase == HOLD && now - _holdMs >= holdMs)) {
            endVent(dropped ? VentWhy::DROPPED : VentWhy::HELD, v, o);
        } else {
            o.vent = true;
            if (_phase == HOLD) o.ventLeftS = (uint16_t)((holdMs - (now - _holdMs) + 999) / 1000);
        }
    }

    VtStage stage;
    if (o.vent) {
        stage = _ventPm ? VtStage::PMV : VtStage::AMV;
    } else if (tod < _t.riseC || tod >= _t.setC) {
        stage = VtStage::NGT;
        if (tod >= _t.setC) {                              // 하지 못한 환기는 오늘 건너뜀
            if (_am == VENT_WAIT) _am = VENT_SKIP;
            if (_pm == VENT_WAIT) _pm = VENT_SKIP;
        }
    } else {
        if (_am == VENT_WAIT && o.nJobs == 0) {
            if (tod >= _t.pm) _am = VENT_SKIP;             // 오후 환기 시각이 먼저 옴
            else if (!menu && ((tempValid && temp >= s.amEarly) || tod >= _t.am))
                startVent(false, now, tempValid, temp, s, v, o);
        }
        if (_phase == IDLE && o.nJobs == 0 && _am != VENT_WAIT && _pm == VENT_WAIT && tod >= _t.pm && !menu)
            startVent(true, now, tempValid, temp, s, v, o);
        if (_phase != IDLE) { o.vent = true; stage = _ventPm ? VtStage::PMV : VtStage::AMV; }
        else stage = _am == VENT_WAIT ? VtStage::MOR : (_pm == VENT_WAIT ? VtStage::DAY : VtStage::EVE);
    }

    o.stage = stage;
    switch (stage) {
    case VtStage::MOR: case VtStage::AMV: o.setT = s.amEarly; o.target = s.amEarly; break;
    case VtStage::DAY: case VtStage::PMV: o.setT = s.dayT; o.target = s.dayT; break;
    case VtStage::EVE: o.setT = s.eveT; o.target = s.eveT; break;
    default:           o.setT = s.eveT; break;             // 밤: 하우스 모형 제어가 닫는다 (목표 없음)
    }
    o.pauseReg = stage == VtStage::MOR || stage == VtStage::AMV || stage == VtStage::PMV;
    o.am = _am;
    o.pm = _pm;
    return o;
}
