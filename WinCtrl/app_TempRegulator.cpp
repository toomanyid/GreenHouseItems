#include "app_TempRegulator.h"
#include "Clock.h"
#include "Sun.h"
#include <math.h>

static_assert(sizeof(TempRec) == 64, "TempRec은 64바이트");

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void TempRegulator::begin(const TmParams& ep, const TrParams& rp, float beta0, float gamma) {
    _ep = ep; _r = rp;
    _est.begin(ep, _set, beta0, gamma);
    _started = false;
    _rawN = 0; _sumT = _sumU = 0; _n = 0; _histN = 0; _opened = false;
    _integ = 0; _one = false; _fallback = false;
    _deficit = 0; _sunsetDay = 0xFFFFFFFF;
    _decideNow = false; _recNew = false;
}

float TempRegulator::openingOf(const WinView& w) const {
    if (w.posState != PosState::VALID || w.limit <= w.home) return 0;
    return clampf((float)(w.pos - w.home) / (float)(w.limit - w.home), 0, 1);
}

uint8_t TempRegulator::tick(uint32_t now, uint32_t clockS, bool valid, int16_t temp, bool paused,
                            const WinView v[2], Job jobs[2]) {
    _uNow = 0.5f * (openingOf(v[0]) + openingOf(v[1]));
    if (!valid) { _rawN = 0; _n = 0; _sumT = _sumU = 0; _lastEstMs = now; return 0; }

    // 짧은 가운데값(3개)으로 튀는 값을 거른다
    _raw[2] = _raw[1]; _raw[1] = _raw[0]; _raw[0] = temp;
    if (_rawN < 3) _rawN++;
    int16_t m = temp;
    if (_rawN == 3) {
        int16_t a = _raw[0], b = _raw[1], c = _raw[2];
        m = (a > b) ? ((b > c) ? b : (a > c ? c : a)) : ((a > c) ? a : (b > c ? c : b));
    }
    _sumT += m / 10.0f; _sumU += _uNow; _n++;
    if (now - _lastEstMs < _r.estMs) return 0;

    // --- 10초: 평균 → 추정기 ---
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
    _deficit = 0;
}

uint32_t TempRegulator::setC() const {
    if (_sunsetS >= 86400) return 86400;
    uint32_t sh = _r.setShiftMin * 60u;
    return _sunsetS > sh ? _sunsetS - sh : 0;
}

float TempRegulator::sunNow(uint32_t clockS) {
    dayRefresh(clockS);
    uint32_t tod = clockS % 86400;
    // 보정이 0이면 계산한 해 그대로 (2026-12-06 전과 같은 값)
    if (_r.riseShiftMin && tod < _sunriseS + _r.riseShiftMin * 60u) return 0;
    if (_r.setShiftMin && tod >= setC()) return 0;
    return Sun::pattern(clockS, _ep.latDeg, _ep.lonDeg, _ep.tzH);
}

void TempRegulator::setClimate(float beta, float gamma) {
    if (!_started) _est.begin(_ep, _set, beta, gamma);
    else _est.setGamma(gamma);
}

uint8_t TempRegulator::step10(uint32_t now, uint32_t dtMs, uint32_t clockS, float Tm, float uAvg, bool paused,
                              const WinView v[2], Job jobs[2]) {
    _uNow = 0.5f * (openingOf(v[0]) + openingOf(v[1]));
    if (dtMs > 65535) dtMs = 65535;                // 기록 칸 크기 (다시 돌릴 때와 같게)
    float dt = dtMs / 60000.0f;
    _Tm = Tm;
    float S = 0, hour = 12;
    if (clockS) {
        S = sunNow(clockS);
        hour = (clockS % 86400) / 3600.0f;
    }
    if (!_started) {
        TmParams p = _ep;
        _est.begin(p, _Tm, _est.beta(), _est.gamma());
        _started = true;
        _lastCtlMs = now;
    } else if (clockS) {
        _est.step(dt, _Tm, uAvg, S, hour);
    }
    for (uint8_t i = HIST_N - 1; i > 0; i--) _hist[i] = _hist[i - 1];
    _hist[0] = _Tm;
    if (_histN < HIST_N) _histN++;

    uint8_t n = 0;
    bool decided = false;
    if (paused) {
        _lastCtlMs = now;
    } else {
        // 긴급 닫기: 30초 동안 0.5℃ 넘게 떨어지면 닫는 쪽만 바로 판단
        if (_histN > _r.emgSteps && _hist[0] - _hist[_r.emgSteps] <= -_r.emgDrop) {
            n = decide(now, clockS, v, jobs, true);
            decided = true;
        }
        if (!n && (_decideNow || now - _lastCtlMs >= _r.ctlMs)) {
            _decideNow = false;
            _lastCtlMs = now;
            n = decide(now, clockS, v, jobs, false);
            decided = true;
        }
    }
    _rec.dtMs = (uint16_t)dtMs;
    fillRec(now, clockS, Tm, uAvg, paused, decided, v, jobs, n);
    return n;
}

uint16_t TempRegulator::nextDecisionS(uint32_t now) const {
    uint32_t gone = now - _lastCtlMs;
    if (!_started || gone >= _r.ctlMs) return 0;
    return (uint16_t)((_r.ctlMs - gone + 999) / 1000);
}

uint8_t TempRegulator::decide(uint32_t now, uint32_t clockS, const WinView v[2], Job jobs[2], bool closeOnly) {
    const float dtCtl = _r.ctlMs / 60000.0f;
    Log& L = _log;
    L = Log();
    L.ms = now; L.Tset = _set; L.uNow = _uNow; L.emergency = closeOnly;

    // 해 (일출·일몰 보정), 그날의 해 지는 시각(보정)과 그 2시간 전의 해
    float S = 0, hour = 12;
    uint32_t sunset = 86400;
    if (clockS) {
        S = sunNow(clockS);
        hour = (clockS % 86400) / 3600.0f;
        sunset = setC();
        uint32_t ref = sunset > _r.sunsetLeadS ? sunset - _r.sunsetLeadS : 0;
        _sRef = Sun::pattern(clockS - clockS % 86400 + ref, _ep.latDeg, _ep.lonDeg, _ep.tzH);
    }
    L.S = S;

    // 밤: 닫고 멈춘다
    if (clockS && S <= 0) {
        L.night = true; L.T = _Tm; L.uMax = 0; L.uCmd = 0;
        _integ = 0;
        _logged = true;
        return makeJobs(0, true, v, jobs);
    }

    // 추정기가 이상하면 단순 규칙으로, 추정기는 처음부터
    if (!_est.healthy() && !_fallback) {
        _fallback = true; _fbUntil = now + _r.fbHoldMs;
        _est.begin(_ep, _Tm, _est.beta(), _est.gamma());
        _integ = 0;
    }
    if (_fallback && (int32_t)(now - _fbUntil) >= 0 && _est.healthy()) _fallback = false;
    bool fb = _fallback || !clockS;
    L.fallback = fb;

    float uMax = 1;
    uint32_t tod = clockS % 86400;
    if (clockS && sunset < 86400 && tod + _r.sunsetLeadS >= sunset && _sRef > 0)
        uMax = clampf(S / _sRef, 0, 1);
    L.uMax = uMax;

    float uT;
    float T = fb ? _Tm : _est.T();
    // 앞으로 될 온도로 판단: 최근 2분 기울기만큼 앞당긴다 (창 효과가 1~2.5분 늦게 보이므로)
    uint8_t w = _r.slopeSteps < HIST_N ? _r.slopeSteps : HIST_N - 1;
    if (_r.leadMin > 0 && w > 0 && _histN > w) {
        float slope = clampf((_hist[0] - _hist[w]) / (w * (_r.estMs / 60000.0f)), -_r.slopeMax, _r.slopeMax);
        T += slope * _r.leadMin;
    }
    L.T = T;
    // 불감대 안이면 그대로 둔다 (긴급 닫기는 빼고)
    bool hold = !closeOnly && fabsf(T - (_set + _r.setMargin)) <= _r.band;
    L.hold = hold;
    if (fb) {
        uT = _uNow;
        if (_Tm >= _set + _r.fbHigh) uT = _uNow + _r.fbStep;
        else if (_Tm <= _set) uT = _uNow - 2 * _r.fbStep;
        uT = clampf(uT, 0, uMax);
        L.Q = 0;
    } else {
        float target = _set + _r.setMargin;
        float e = T - target;
        float kp = e < 0 ? _r.Kp * _r.asym : _r.Kp;
        float ki = e < 0 ? _r.Ki * _r.asym : _r.Ki;
        float To = _est.tout(hour);
        float qff = _est.alpha() * S + _est.d() - _est.UA() * (target - To);
        float bUp = _est.b() + _r.kSigma * _est.sigmaB();
        float dT = T - To;
        if (dT < _r.dTMin) dT = _r.dTMin;
        float inew = (closeOnly || hold) ? _integ : clampf(_integ + ki * e * dtCtl, -_r.iMax, _r.iMax);
        float Q = qff + kp * e + inew;
        float ucmd = Q / (bUp * dT);
        // 한계에 닿아 있고 명령이 바깥 방향이면 적분을 멈춘다
        if ((ucmd >= uMax && e > 0) || (ucmd <= 0 && e < 0)) {
            Q = qff + kp * e + _integ;
            ucmd = Q / (bUp * dT);
        } else {
            _integ = inew;
        }
        uT = clampf(ucmd, 0, uMax);
        L.alpha = _est.alpha(); L.b = _est.b(); L.sigmaB = _est.sigmaB(); L.beta = _est.beta();
        L.d = _est.d(); L.tout = To; L.Q = Q;
        // 열 부족량: 창으로 해결할 수 없는 것
        if (!closeOnly && Q < 0) _deficit += -Q * dtCtl;
        // 센 바람이면 한 창 (b̂ 문턱 두 개)
        if (!_one && _est.b() >= _r.bOneOn) _one = true;
        else if (_one && _est.b() <= _r.bOneOff) _one = false;
    }
    L.oneWin = _one;

    // 열기는 천천히, 닫기는 빠르게
    uT = clampf(uT, _uNow - _r.closeRate * dtCtl, _uNow + _r.openRate * dtCtl);
    if (closeOnly && uT > _uNow) uT = _uNow;
    // 더 연 뒤 openHoldMs 동안은 더 열지 않는다 (그 효과가 보일 때까지)
    if (uT > _uNow && _opened && now - _lastOpenMs < _r.openHoldMs) uT = _uNow;
    if (hold) uT = _uNow;
    L.uCmd = uT;
    _logged = true;
    if (hold) return 0;
    bool toZero = uT <= 0.0005f && _uNow > 0.0005f;
    bool closeHard = uT <= 0.0005f && T < _set - _r.closeBelow;
    if (fabsf(uT - _uNow) < _r.duMin && !toZero && !closeHard) return 0;
    if (uT > _uNow) { _lastOpenMs = now; _opened = true; }
    return makeJobs(uT, closeHard, v, jobs);
}

uint8_t TempRegulator::makeJobs(float uT, bool closeHard, const WinView v[2], Job jobs[2]) {
    float u[2] = { openingOf(v[0]), openingOf(v[1]) };
    float rem = 2 * uT;
    uint8_t nE = 0;
    for (uint8_t i = 0; i < 2; i++) { if (v[i].eligible) nE++; else rem -= u[i]; }
    if (rem < 0) rem = 0;
    float want[2] = { u[0], u[1] };
    if (nE == 2) {
        if (_one) {
            uint8_t a = _r.oneWin & 1, b = a ^ 1;
            want[a] = clampf(rem, 0, 1);
            want[b] = clampf(rem - 1, 0, 1);
        } else {
            want[0] = want[1] = clampf(rem / 2, 0, 1);
        }
    } else if (nE == 1) {
        for (uint8_t i = 0; i < 2; i++) if (v[i].eligible) want[i] = clampf(rem, 0, 1);
    }

    uint8_t n = 0;
    for (uint8_t i = 0; i < 2; i++) {
        const WinView& w = v[i];
        if (!w.eligible) continue;          // 위치를 모르는 창도 넣는다: 창이 원점부터 잡고 목표로 간다 (2026-12-12)
        Job j = {};
        j.source = JobSource::TEMP_CONTROL;
        j.window = i;
        if (closeHard) {
            if (w.posState == PosState::CLOSED) continue;
            j.type = JobType::CLOSE; j.target = -1;
        } else {
            cs_t t = (cs_t)lroundf(w.home + want[i] * (w.limit - w.home));
            if (w.posState == PosState::VALID && (t - w.pos < 30 && w.pos - t < 30)) continue;
            if (w.posState == PosState::CLOSED && want[i] <= 0) continue;
            j.type = JobType::MOVE; j.target = t;
        }
        jobs[n++] = j;
    }
    return n;
}

static int16_t s16(float v) { return (int16_t)lroundf(clampf(v, -32767, 32767)); }
static uint16_t u16(float v) { return (uint16_t)lroundf(clampf(v, 0, 65535)); }

void TempRegulator::fillRec(uint32_t now, uint32_t clockS, float Tm, float uAvg, bool paused, bool decided,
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
    r.alpha = s16(_est.alpha() * 1000);
    r.b = u16(_est.b() * 10000);
    r.sigmaB = u16(_est.sigmaB() * 10000);
    r.beta = s16(_est.beta() * 100);
    r.d = s16(_est.d() * 10000);
    r.innov = s16(_est.innov() * 1000);
    r.q = s16(_log.Q * 1000);
    r.uCmd = u16(_log.uCmd * 1000);
    r.flags = (uint8_t)((_started ? 1 : 0) | (_log.fallback ? 2 : 0) | (_log.oneWin ? 4 : 0)
                        | (_log.night ? 8 : 0) | (decided && _log.emergency ? 16 : 0) | (clockS ? 32 : 0)
                        | (decided ? 64 : 0) | (paused ? 128 : 0));
    r.mode = (uint8_t)(TEMP_STEP_VERSION << 4);
    _recNew = true;
}

bool TempRecPack::add(const TempRec& r, TempRec& out) {
    _last = r;
    _T += r.Tm;
    _u += r.uAvg;
    _innov += r.innov;
    _dt += r.dtMs;
    _flags |= r.flags & (64 | 16);
    for (uint8_t i = 0; i < 2; i++) _win[i] |= r.win[i] & (8 | 16);
    _n++;
    // 10초 단계는 조금씩 늦으므로 3개로 센다. 센서가 끊겨 단계가 길었으면 시간으로
    return (_n >= 3 || _dt >= 30000) ? flush(out) : false;
}

bool TempRecPack::flush(TempRec& out) {
    if (_n == 0) return false;
    out = _last;
    out.Tm = _T / _n;
    out.uAvg = _u / _n;
    out.innov = (int16_t)(_innov / _n);
    out.dtMs = (uint16_t)(_dt > 65535 ? 65535 : _dt);
    out.flags |= _flags;
    for (uint8_t i = 0; i < 2; i++) { out.win[i] |= _win[i]; _win[i] = 0; }
    out.mode = (uint8_t)((out.mode & 0x0F) | (TEMP_REC_VERSION << 4));
    _T = _u = 0;
    _innov = 0;
    _dt = 0;
    _n = 0;
    _flags = 0;
    return true;
}
