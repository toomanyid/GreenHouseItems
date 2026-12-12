#pragma once
#include <stddef.h>
#include "ctl_Act.h"

// ============================================================
//  4층: 동작 이벤트(ctl_Act.h)를 로그의 글로 바꾼다. 하드웨어를 부르지 않는다 (2026-12-12)
// ============================================================
namespace ActText {
    void format(const ActEvent& e, char* out, size_t n);
    const char* cause(Cause c);
}
