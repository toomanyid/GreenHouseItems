#include "Sun.h"
#include "Clock.h"
#include <math.h>

namespace Sun {

static const float PI_F = 3.14159265f;
static const float DEG = PI_F / 180.0f;

// NOAA 근사식 (분 단위 오차, 이 용도에 충분)
float sinElevation(uint32_t s, float latDeg, float lonDeg, float tzH) {
    DateTime t = Clock::fromSeconds(s);
    DateTime jan1 = { t.year, 1, 1, 0, 0, 0 };
    uint32_t doy = (s - Clock::toSeconds(jan1)) / 86400;          // 0부터
    float h = t.hour + t.minute / 60.0f + t.second / 3600.0f;
    float g = 2 * PI_F / 365.0f * (doy + (h - 12) / 24.0f);
    float eqt = 229.18f * (0.000075f + 0.001868f * cosf(g) - 0.032077f * sinf(g)
                           - 0.014615f * cosf(2 * g) - 0.040849f * sinf(2 * g));
    float decl = 0.006918f - 0.399912f * cosf(g) + 0.070257f * sinf(g) - 0.006758f * cosf(2 * g)
               + 0.000907f * sinf(2 * g) - 0.002697f * cosf(3 * g) + 0.00148f * sinf(3 * g);
    float tst = h * 60 + eqt + 4 * lonDeg - 60 * tzH;              // 진태양시 (분)
    float ha = (tst / 4 - 180) * DEG;
    float lat = latDeg * DEG;
    return sinf(lat) * sinf(decl) + cosf(lat) * cosf(decl) * cosf(ha);
}

uint32_t sunsetOfDay(uint32_t s, float latDeg, float lonDeg, float tzH) {
    uint32_t day0 = s - s % 86400;
    for (uint32_t m = 12 * 60; m < 24 * 60; m++)
        if (sinElevation(day0 + m * 60, latDeg, lonDeg, tzH) <= 0) return m * 60;
    return 86400;
}

uint32_t sunriseOfDay(uint32_t s, float latDeg, float lonDeg, float tzH) {
    uint32_t day0 = s - s % 86400;
    for (uint32_t m = 0; m < 12 * 60; m++)
        if (sinElevation(day0 + m * 60, latDeg, lonDeg, tzH) > 0) return m * 60;
    return 0;
}

}  // namespace Sun
