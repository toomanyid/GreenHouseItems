#pragma once
#include <stdint.h>
#include "Types.h"

// ============================================================
//  3층: 온도 센서 전류(4~20mA)를 온도로 바꾼다. 하드웨어를 부르지 않는다.
//  (2026-12-04, 옛 app_TempControl에서 옮김)
// ============================================================
namespace TempConv {
    // 온도 = 4mA 온도 + (전류 − 4mA) × (20mA 온도 − 4mA 온도) ÷ 16mA + 보정값. 0.1도, −99.9~150.0
    int16_t toTemp(int32_t ua, const TempSettings& t);
}
