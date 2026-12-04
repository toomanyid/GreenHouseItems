#include "app_TempConv.h"

namespace TempConv {
int16_t toTemp(int32_t ua, const TempSettings& t) {
    int32_t v = t.t4 + (int32_t)((int64_t)(ua - 4000) * (t.t20 - t.t4) / 16000) + t.offset;
    if (v < -999) v = -999;
    if (v > 1500) v = 1500;
    return (int16_t)v;
}
}
