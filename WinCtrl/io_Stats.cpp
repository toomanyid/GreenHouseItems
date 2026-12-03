#include "io_Stats.h"

static_assert(sizeof(StatRaw) == 32, "StatRaw는 32바이트");

namespace StatMath {
uint32_t isqrt(uint64_t v) {
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (uint32_t)r;
}
}

void Stats::second(const StatSample& in) {
    StatSample s = in;
    if (s.active && s.saturated) s.active = false;   // 끝에 있어 갈 수 없는 동안은 세지 않는다
    int16_t err = (int16_t)(s.temp - s.setT);
    bool band = s.active && (err <= s.deadband && err >= -s.deadband);
    Cell c = { err, (uint8_t)((s.active ? 1 : 0) | (band ? 2 : 0) | (s.moving ? 4 : 0) | (s.moveStart ? 8 : 0)) };
    _ring[_head] = c;
    _head = (uint16_t)((_head + 1) % WINDOW);
    if (_filled < WINDOW) _filled++;
}

StatRolling Stats::rolling() const {
    StatRolling r = {};
    int64_t sq = 0;
    uint16_t band = 0;
    bool first = true;
    for (uint16_t i = 0; i < _filled; i++) {
        const Cell& c = _ring[i];
        if (c.flags & 4) r.motorS++;
        if (c.flags & 8) r.moves++;
        if (!(c.flags & 1)) continue;
        if (first) { r.maxOver = c.err; r.maxUnder = c.err; first = false; }
        if (c.err > r.maxOver) r.maxOver = c.err;
        if (c.err < r.maxUnder) r.maxUnder = c.err;
        sq += (int64_t)c.err * c.err;
        if (c.flags & 2) band++;
        r.n++;
    }
    if (r.n) {
        r.rmsC = (uint16_t)StatMath::isqrt((uint64_t)sq * 100 / r.n);     // 0.1도² → 0.01도
        r.inBand = (uint8_t)(band * 100u / r.n);
    }
    return r;
}
