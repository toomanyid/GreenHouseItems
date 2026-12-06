#pragma once
#include <stdint.h>

// ============================================================
//  공통: 해의 고도 (온도제어 하우스 모형, 2026-12-03). 하드웨어를 부르지 않는다.
//  온도제어 모형 쪽만 float를 쓴다 (2026-12-03 사용자 결정, 칼만필터 때문).
//  s = 2000-01-01 00:00:00부터 지난 초 (RTC의 현지 시각), tzH = 시간대 (한국 9)
// ============================================================
namespace Sun {
    // 해의 고도 sin 값. 0 이하면 해가 진 것
    float sinElevation(uint32_t s, float latDeg, float lonDeg, float tzH);
    // 맑은 날 일사 패턴 S(t) = max(0, 고도 sin)
    inline float pattern(uint32_t s, float latDeg, float lonDeg, float tzH) {
        float v = sinElevation(s, latDeg, lonDeg, tzH);
        return v > 0 ? v : 0;
    }
    // 그날(s가 속한 날) 해 지는 시각 (그날 0시부터 지난 초, 1분 단위). 해가 지지 않으면 86400
    uint32_t sunsetOfDay(uint32_t s, float latDeg, float lonDeg, float tzH);
    // 그날 해 뜨는 시각 (그날 0시부터 지난 초, 1분 단위: 고도가 처음 0보다 커지는 분). 해가 뜨지 않으면 0
    uint32_t sunriseOfDay(uint32_t s, float latDeg, float lonDeg, float tzH);
}
