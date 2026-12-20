#include "app_TempRegulator.h"
#include "Clock.h"
#include "Sun.h"
#include <math.h>

static_assert(sizeof(TempRec) == 64, "TempRec은 64바이트");

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

const char* trWhyName(uint8_t w) {
    static const char* const N[] = { "없음", "home까지 닫기", "닫기", "닫기(반응)", "닫기(나빠짐)", "닫기(상한)",
                                     "열기", "열기(반응)", "열기(나빠짐)", "열기(상한)", "다 닫기", "밤 닫기",
                                     "해 지기 전 낮춤", "긴급 닫기" };
    return w < sizeof(N) / sizeof(N[0]) ? N[w] : "?";
}

void TempRegulator::begin(const TmParams& ep, const TrParams& rp) {
    _ep = ep; _r = rp;
    if (_r.slopeN > HIST_N) _r.slopeN = HIST_N;
    _rawN = 0; _sumT = _sumU = 0; _n = 0; _histN = 0; _estStarted = false;
    _tNow = _vel = _pred = 0;
    _wOpen = _wClose = false; _acted = false; _actMs = 0; _vAct = _pAct = _stepAct = 0;
    _why = TrWhy::NONE;
    for (uint8_t i = 0; i < 2; i++) { _sentTgt[i] = -2; _sentMs[i] = 0; }
    _sunsetDay = 0xFFFFFFFF; _night = false;
    _recNew = false;
}

float TempRegulator::openingOf(const WinView& w) const {
    if (w.posState != PosState::VALID || w.limit <= w.home) return 0;
    return clampf((float)(w.pos - w.home) / (float)(w.limit - w.home), 0, 1);
}

uint8_t TempRegulator::tick(uint32_t now, uint32_t clockS, bool valid, int16_t temp, bool paused,
                            const WinView v[2], Job jobs[2]) {
    float uNow = 0.5f * (openingOf(v[0]) + openingOf(v[1]));
    // 센서가 끊긴 동안은 모으지 않는다. 끊긴 시간은 다음 단계의 dtMs에 들어가 처음부터 모으게 한다
    if (!valid) { _rawN = 0; _n = 0; _sumT = _sumU = 0; return 0; }
    if (!_estStarted) { _estStarted = true; _lastEstMs = now; }

    // 짧은 가운데값(3개)으로 튀는 값을 거른다
    _raw[2] = _raw[1]; _raw[1] = _raw[0]; _raw[0] = temp;
    if (_rawN < 3) _rawN++;
    int16_t m = temp;
    if (_rawN == 3) {
        int16_t a = _raw[0], b = _raw[1], c = _raw[2];
        m = (a > b) ? ((b > c) ? b : (a > c ? c : a)) : ((a > c) ? a : (b > c ? c : b));
    }
    _sumT += m / 10.0f; _sumU += uNow; _n++;
    if (now - _lastEstMs < _r.estMs) return 0;

    float Tm = _sumT / _n;
    float uAvg = _sumU / _n;
    _sumT = _sumU = 0; _n = 0;
    uint32_t dtMs = now - _lastEstMs;
    _lastEstMs = now;
    return step10(now, dtMs, clockS, Tm, uAvg, paused, v, jobs);
}

void TempRegulator::dayRefresh(uint32_t clockS) {
    uint32_t day = clockS / 86400;
    if (day == _sunsetDay) return;
    _sunsetDay = day;
    _sunsetS = Sun::sunsetOfDay(clockS, _ep.latDeg, _ep.lonDeg, _ep.tzH);
    _sunriseS = Sun::sunriseOfDay(clockS, _ep.latDeg, _ep.lonDeg, _ep.tzH);
}

uint32_t TempRegulator::setC() const {
    if (_sunsetS >= 86400) return 86400;
    uint32_t sh = _r.setShiftMin * 60u;
    return _sunsetS > sh ? _sunsetS - sh : 0;
}

float TempRegulator::sunNow(uint32_t clockS) {
    dayRefresh(clockS);
    uint32_t tod = clockS % 86400;
    if (_r.riseShiftMin && tod < _sunriseS + _r.riseShiftMin * 60u) return 0;
    if (_r.setShiftMin && tod >= setC()) return 0;
    return Sun::pattern(clockS, _ep.latDeg, _ep.lonDeg, _ep.tzH);
}

// 최근 slopeN개 10초 값의 가중 직선 기울기 (반감기 halfLifeS), ℃/분
float TempRegulator::slope() const {
    float sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    const float stepS = _r.estMs / 1000.0f;
    for (uint8_t k = 0; k < _r.slopeN; k++) {
        float age = k * stepS;
        float w = powf(0.5f, age / _r.halfLifeS);
        float x = -age / 60.0f, y = _hist[k];
        sw += w; sx += w * x; sy += w * y; sxx += w * x * x; sxy += w * x * y;
    }
    float den = sw * sxx - sx * sx;
    return den != 0 ? (sw * sxy - sx * sy) / den : 0;
}

uint8_t TempRegulator::step10(uint32_t now, uint32_t dtMs, uint32_t clockS, float Tm, float uAvg, bool paused,
                              const WinView v[2], Job jobs[2]) {
    if (dtMs > 65535) dtMs = 65535;                    // 기록 칸 크기 (다시 돌릴 때와 같게)
    if (dtMs > _r.estMs + _r.estMs / 2) _histN = 0;    // 센서가 끊겼다 돌아옴: 처음부터 6분 모은다
    for (uint8_t i = HIST_N - 1; i > 0; i--) _hist[i] = _hist[i - 1];
    _hist[0] = Tm;
    if (_histN < HIST_N) _histN++;
    uint8_t k3 = _histN < 3 ? _histN : 3;
    float s = 0;
    for (uint8_t i = 0; i < k3; i++) s += _hist[i];
    _tNow = s / k3;
    if (ready()) { _vel = slope(); _pred = _tNow + _vel * _r.predMin; }
    else { _vel = 0; _pred = _tNow; }

    _why = TrWhy::NONE;
    uint8_t n = 0;
    bool emg = false;
    if (!paused) {
        emg = _histN > _r.emgSteps && _hist[0] - _hist[_r.emgSteps] <= -_r.emgDrop;
        n = decide(now, clockS, emg, v, jobs);
    }
    _rec.dtMs = (uint16_t)dtMs;
    fillRec(now, clockS, Tm, uAvg, paused, emg && _why == TrWhy::EMERGENCY, v, jobs, n);
    return n;
}

uint16_t TempRegulator::nextDecisionS(uint32_t now) const {
    if ((_wOpen || _wClose) && _acted) {
        uint32_t cap = (_wOpen && _tNow > _set + _r.band) ? _r.capOverMs : _r.capMs;
        uint32_t gone = now - _actMs;
        if (gone < cap) return (uint16_t)((cap - gone + 999) / 1000);
    }
    uint32_t gone = now - _lastEstMs;
    return gone >= _r.estMs ? 0 : (uint16_t)((_r.estMs - gone + 999) / 1000);
}

// 잡 하나. 같은 목표를 resendMs 안에 다시 넣지 않는다 (home이나 CLOSE로 가는 동안 10초마다 다시 넣지 않게)
uint8_t TempRegulator::put(uint32_t now, uint8_t i, JobType type, cs_t target, Job jobs[2], uint8_t n) {
    cs_t key = type == JobType::CLOSE ? -1 : target;
    if (_sentTgt[i] == key && now - _sentMs[i] < _r.resendMs) return n;
    Job j = {};
    j.source = JobSource::TEMP_CONTROL;
    j.window = i;
    j.type = type;
    j.target = type == JobType::CLOSE ? -1 : target;
    jobs[n++] = j;
    _sentTgt[i] = key;
    _sentMs[i] = now;
    return n;
}

uint8_t TempRegulator::decide(uint32_t now, uint32_t clockS, bool emg, const WinView v[2], Job jobs[2]) {
    // 열림: home보다 위 (0.3초 넘게). 위치를 모르는 창은 열려 있을 수 있는 것으로 본다 (닫기 쪽은 home으로 보내 위치를 잡는다)
    bool open[2], any = false;
    for (uint8_t i = 0; i < 2; i++) {
        const WinView& w = v[i];
        open[i] = w.eligible && (w.posState == PosState::UNKNOWN || (w.posState == PosState::VALID && w.pos > w.home + 30));
        if (open[i]) any = true;
    }
    uint8_t n = 0;

    // 해: 밤이면 닫는다. 해 지기 2시간 전부터는 최대 개도를 해의 높이에 맞춰 낮춘다
    float uMax = 1;
    if (clockS) {
        float S = sunNow(clockS);
        if (S <= 0) {
            _night = true;
            _wOpen = _wClose = false;
            for (uint8_t i = 0; i < 2; i++)
                if (v[i].eligible && v[i].posState != PosState::CLOSED) n = put(now, i, JobType::CLOSE, -1, jobs, n);
            if (n) _why = TrWhy::NIGHT;
            return n;
        }
        _night = false;
        uint32_t sunset = setC(), tod = clockS % 86400;
        if (sunset < 86400 && tod + _r.sunsetLeadS >= sunset) {
            uint32_t ref = sunset > _r.sunsetLeadS ? sunset - _r.sunsetLeadS : 0;
            float sRef = Sun::pattern(clockS - tod + ref, _ep.latDeg, _ep.lonDeg, _ep.tzH);
            if (sRef > 0) uMax = clampf(S / sRef, 0, 1);
        }
    } else {
        _night = false;
    }
    cs_t maxPos[2];
    for (uint8_t i = 0; i < 2; i++) maxPos[i] = (cs_t)lroundf(v[i].home + uMax * (v[i].limit - v[i].home));
    if (uMax < 1) {
        for (uint8_t i = 0; i < 2; i++)
            if (v[i].eligible && v[i].posState == PosState::VALID && v[i].pos > maxPos[i] + 30)
                n = put(now, i, JobType::MOVE, maxPos[i], jobs, n);
        if (n) {
            _why = TrWhy::SUNSET;
            _wClose = true; _wOpen = false;
            _acted = true; _actMs = now; _vAct = _vel; _pAct = _pred; _stepAct = 0;
            return n;
        }
    }

    if (!ready()) return 0;
    const float L = _set - _r.band, H = _set + _r.band;
    TrWhy why = TrWhy::NONE;
    bool closing = false;
    float step = 0;

    if (any && _tNow < L) {                                         // ① home까지
        for (uint8_t i = 0; i < 2; i++) if (open[i]) n = put(now, i, JobType::MOVE, v[i].home, jobs, n);
        why = TrWhy::HOME; closing = true;
    } else if (any && _pred < L) {                                  // ② 닫기
        if (!_wClose) why = emg ? TrWhy::EMERGENCY : TrWhy::CLOSE;
        else if (emg) why = TrWhy::EMERGENCY;
        else if (_vel - _vAct >= _r.bend) why = TrWhy::CLOSE_REACT;
        else if (_pred < _pAct - _r.worsen) why = TrWhy::CLOSE_WORSE;
        else if (now - _actMs >= _r.capMs) why = TrWhy::CLOSE_CAP;
        else return 0;
        step = _r.closeS;
        for (uint8_t i = 0; i < 2; i++) {
            if (!open[i]) continue;
            cs_t t = v[i].home;
            if (v[i].posState == PosState::VALID) {
                t = v[i].pos - (cs_t)lroundf(_r.closeS * 100);
                if (t < v[i].home) t = v[i].home;
            }
            n = put(now, i, JobType::MOVE, t, jobs, n);
        }
        closing = true;
    } else if (_tNow >= _set && _pred > H && _vel >= -1e-4f) {          // ③ 열기 (-1e-4: 같은 값이 이어질 때 계산 끝자리)
        if (!_wOpen) why = TrWhy::OPEN;
        else if (_vAct - _vel >= _r.bend) why = TrWhy::OPEN_REACT;
        else if (_pred > _pAct + _r.worsen) why = TrWhy::OPEN_WORSE;
        else if (now - _actMs >= (_tNow > H ? _r.capOverMs : _r.capMs)) why = TrWhy::OPEN_CAP;
        else return 0;
        step = clampf(_r.openMinS * _vel / _r.openRefV, _r.openMinS, _r.openMaxS);
        for (uint8_t i = 0; i < 2; i++) {
            const WinView& w = v[i];
            if (!w.eligible) continue;
            cs_t base = (w.posState == PosState::VALID && w.pos > w.home) ? w.pos : w.home;
            cs_t t = base + (cs_t)lroundf(step * 100);
            if (t > maxPos[i]) t = maxPos[i];
            if (w.posState == PosState::VALID && t <= w.pos + 30) continue;     // 이미 최대
            n = put(now, i, JobType::MOVE, t, jobs, n);
        }
    } else if (!any && _tNow < L) {                                 // ④ 다 닫기
        for (uint8_t i = 0; i < 2; i++)
            if (v[i].eligible && v[i].posState == PosState::VALID) n = put(now, i, JobType::CLOSE, -1, jobs, n);
        if (n) _why = TrWhy::FULL_CLOSE;
        return n;
    } else {
        return 0;
    }
    if (!n) return 0;
    _why = why;
    _acted = true; _actMs = now; _vAct = _vel; _pAct = _pred; _stepAct = step;
    if (closing) { _wClose = true; _wOpen = false; }
    else { _wOpen = true; _wClose = false; }
    return n;
}

static int16_t s16(float v) { return (int16_t)lroundf(clampf(v, -32767, 32767)); }
static uint16_t u16(float v) { return (uint16_t)lroundf(clampf(v, 0, 65535)); }

void TempRegulator::fillRec(uint32_t now, uint32_t clockS, float Tm, float uAvg, bool paused, bool emergency,
                            const WinView v[2], const Job* jobs, uint8_t n) {
    TempRec& r = _rec;
    uint16_t dtMs = r.dtMs;
    r = TempRec();
    r.dtMs = dtMs;
    r.time = clockS ? clockS : ((now / 1000) | TEMP_REC_UPTIME);
    r.ms = now;
    r.Tm = Tm;
    r.uAvg = uAvg;
    r.setT = _setT10;
    for (uint8_t i = 0; i < 2; i++) {
        r.pos[i] = v[i].pos; r.home[i] = v[i].home; r.limit[i] = v[i].limit;
        r.win[i] = (uint8_t)((v[i].eligible ? 1 : 0) | (((uint8_t)v[i].posState & 3) << 1));
    }
    for (uint8_t k = 0; k < n; k++) {
        uint8_t w = jobs[k].window & 1;
        r.win[w] |= jobs[k].type == JobType::CLOSE ? 16 : 8;
    }
    r.alpha = s16(_vel * 1000);
    r.b = (uint16_t)((uint8_t)_why | (((_wOpen ? 1 : 0) | (_wClose ? 2 : 0)) << 8));
    r.sigmaB = _acted ? u16((now - _actMs) / 1000.0f) : 65535;
    r.beta = s16(_pred * 100);
    r.d = s16(_tNow * 100);
    r.innov = s16(_vAct * 1000);
    r.q = s16(_pAct * 100);
    r.uCmd = u16(_stepAct * 10);
    r.flags = (uint8_t)((ready() ? 1 : 0) | (_night ? 8 : 0) | (emergency ? 16 : 0) | (clockS ? 32 : 0)
                        | (n ? 64 : 0) | (paused ? 128 : 0));
    r.mode = (uint8_t)(TEMP_STEP_VERSION << 4);
    _recNew = true;
}

bool TempRecPack::add(const TempRec& r, TempRec& out) {
    _last = r;
    _sumTm += r.Tm;
    _u += r.uAvg;
    _dt += r.dtMs;
    _flags |= r.flags & (64 | 16);
    if (r.b & 0xFF) _why = (uint8_t)(r.b & 0xFF);
    for (uint8_t i = 0; i < 2; i++) _win[i] |= r.win[i] & (8 | 16);
    _n++;
    // 10초 단계는 조금씩 늦으므로 3개로 센다. 센서가 끊겨 단계가 길었으면 시간으로
    return (_n >= 3 || _dt >= 30000) ? flush(out) : false;
}

bool TempRecPack::flush(TempRec& out) {
    if (_n == 0) return false;
    out = _last;
    out.Tm = _sumTm / _n;
    out.uAvg = _u / _n;
    out.dtMs = (uint16_t)(_dt > 65535 ? 65535 : _dt);
    out.flags |= _flags;
    out.b = (uint16_t)((out.b & 0xFF00) | _why);
    for (uint8_t i = 0; i < 2; i++) { out.win[i] |= _win[i]; _win[i] = 0; }
    out.mode = (uint8_t)((out.mode & 0x0F) | (TEMP_REC_VERSION << 4));
    _sumTm = _u = 0;
    _dt = 0;
    _n = 0;
    _flags = 0;
    _why = 0;
    return true;
}
