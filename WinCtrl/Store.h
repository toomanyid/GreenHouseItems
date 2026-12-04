#pragma once
#include <stdint.h>
#include "Types.h"
#include "ErrorLog.h"
#include "app_TempRegulator.h"

// ============================================================
//  플래시 저장 (NVS). 화면 태스크만 부른다.
//  설정, 에러 저장, 전원을 켠 횟수.
// ============================================================
namespace Store {
    void     begin();
    // 저장된 설정을 읽는다. 없거나 버전이 다르거나 범위 밖이면 기본값으로 채우고 false
    bool     loadSettings(Settings& s);
    bool     saveSettings(const Settings& s);
    void     loadErrors(ErrorLog& log);
    bool     saveErrors(const ErrorLog& log);
    uint16_t bumpBootCount();        // 1 늘려 저장하고 돌려준다
    // 마지막으로 고른 조작 항목 (스펙 7절, 8절). 없으면 dflt
    uint8_t  loadUiItem(uint8_t dflt);
    bool     saveUiItem(uint8_t item);
    // 텔레그램 봇 토큰과 주인 chat id (2026-12-03). 없으면 빈 글, 0
    void     loadBot(char* token, size_t n, int64_t& owner);
    bool     saveBot(const char* token, int64_t owner);

    // 온도제어 10초 기록 (2026-12-04, 전에는 30초 원본 30일): 빈 플래시 영역(spiffs, 약 3.3MB)에 LittleFS 파일로 3일분.
    // 한 건 64바이트(TempRec), 하루 8640건 약 0.55MB. 플래시 수명을 위해 메모리에 60건(10분)을 모았다가 한 번에 쓴다.
    // 전원이 꺼지면 아직 안 쓴 것(최대 10분)은 잃는다.
    // 6시간마다 새 파일에 이어 쓰기만 하고, 12개(3일)를 넘으면 가장 오래된 파일을 지운다.
    // (LittleFS는 파일 중간을 고치면 그 뒤를 다시 쓰므로 한 파일 고리는 쓰지 않는다)
    // 처음 쓸 때 영역을 포맷한다 (몇 초 걸림). 옛 30초 원본과 10분 요약 파일은 지운다
    const uint32_t RAW_CHUNK = 2160;               // 한 파일 = 10초 × 6시간
    const uint32_t RAW_CHUNKS = 12;                // 3일
    const uint32_t RAW_CAP = RAW_CHUNK * RAW_CHUNKS;
    const uint8_t  RAW_BATCH = 60;                 // 이만큼 모이면 쓴다 (10분)
    bool     rawBegin();
    void     rawAppend(const TempRec& r);          // 모아 두었다가 RAW_BATCH마다 쓴다
    bool     rawFlush();                           // 모아 둔 것을 지금 쓴다
    uint32_t rawCount();                           // 플래시 + 아직 안 쓴 것
    // 가장 최근 n건을 오래된 것부터 fn으로 넘긴다 (아직 안 쓴 것까지)
    void     rawEach(uint32_t n, void (*fn)(const TempRec&, void*), void* ctx);
}
