#pragma once
#include <stdint.h>
#include "Clock.h"

// ============================================================
//  1층: ESP32 시스템 시각 (2026-12-22). NTP(네트워크 태스크)가 맞추고, RTC나 시리얼·메뉴로도 넣는다.
//  한국 시각(KST, UTC+9, 서머타임 없음)으로 읽고 쓴다. 2024년 전이면 맞춰지지 않은 것으로 본다.
//  ESP32는 소프트웨어 재시작(업데이트 뒤 다시 켜기 등)에는 시각을 이어 가고, 전원이 꺼지면 잃는다.
// ============================================================
namespace SysClock {
    const int32_t TZ_S = 9 * 3600;               // KST
    bool read(DateTime& t);                     // 맞춰져 있으면 true
    bool write(const DateTime& t);
    // NTP를 켠다 (네트워크 태스크, 와이파이 전에 불러도 된다). 붙으면 스스로 맞추고 1시간마다 다시
    void startNtp();
    uint32_t ntpCount();                        // NTP로 맞춘 횟수
    uint32_t ntpLastMs();                       // 마지막으로 맞춘 millis() (없으면 0)
}
