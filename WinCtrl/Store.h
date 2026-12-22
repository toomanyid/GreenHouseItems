#pragma once
#include <stdint.h>
#include "Types.h"
#include "ErrorLog.h"
#include "app_TempRegulator.h"
#include "io_Wx.h"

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

    // 온도제어 30초 기록 (2026-12-12, 전에는 10초 3일): 빈 플래시 영역(spiffs, 약 3.3MB)에 LittleFS 파일로 3일분 (사용자 결정).
    // 한 건 64바이트(TempRec), 하루 2880건 약 184KB. 20건(10분)을 모아 쓰고, 동작 로그를 쓸 때도 같이 쓴다
    // (Ui::logFlush). 전원이 꺼지면 아직 안 쓴 것(최대 10분)은 잃는다.
    // 6시간마다 새 파일에 이어 쓰기만 하고, 12개(3일)를 넘으면 가장 오래된 파일을 지운다.
    // (LittleFS는 파일 중간을 고치면 그 뒤를 다시 쓰므로 한 파일 고리는 쓰지 않는다)
    // 처음 쓸 때 영역을 포맷한다 (몇 초 걸림). 옛 10초, 30초 기록과 10분 요약 파일은 지운다
    const uint32_t RAW_CHUNK = 720;                // 한 파일 = 30초 × 6시간
    const uint32_t RAW_CHUNKS = 12;                // 3일
    const uint32_t RAW_CAP = RAW_CHUNK * RAW_CHUNKS;
    const uint32_t RAW_PER_HOUR = 120;
    const uint8_t  RAW_BATCH = 20;                 // 이만큼 모이면 쓴다 (10분)
    bool     rawBegin();
    void     rawAppend(const TempRec& r);          // 모아 두었다가 RAW_BATCH마다 쓴다
    bool     rawFlush();                           // 모아 둔 것을 지금 쓴다
    uint32_t rawCount();                           // 플래시 + 아직 안 쓴 것
    // 가장 최근 n건을 오래된 것부터 fn으로 넘긴다 (아직 안 쓴 것까지)
    void     rawEach(uint32_t n, void (*fn)(const TempRec&, void*), void* ctx);

    // 동작 로그 (2026-12-12): 줄 단위 글, 64KB 파일 24개 (약 1.5MB, 사용자 결정).
    // 실제 하루(창 이동 166번)로 셈하면 하루 약 100KB라 2주쯤. 넘치면 가장 오래된 파일을 지운다.
    // rawBegin() 뒤에 부른다
    const uint32_t LOG_CHUNK = 65536;
    const uint32_t LOG_CHUNKS = 24;
    const size_t   LOG_LINE = 260;                 // 읽을 때 한 줄 최대 (넘는 뒤는 버림)
    bool     logBegin();
    bool     logAppend(const char* s, size_t n);   // 줄바꿈으로 끝나는 줄들
    uint32_t logBytes();
    // 시각이 from 이상, until 이하인 줄을 오래된 것부터 (앞글자 비교라 "2026-12-12 13"처럼 짧아도 된다).
    // 빈 글이면 그쪽 끝이 없다. 시각이 없는 줄(up+...)은 앞 줄을 따라간다
    void     logEach(const char* from, const char* until, void (*fn)(const char* line, size_t n, void*), void* ctx);

    // 기상 기록 (2026-12-22, 제어에는 쓰지 않음): 한 시간에 한 건(WxRec 32바이트), 달마다 파일 하나(/wYYYYMM.bin),
    // 12달을 넘으면 새 달 파일을 만들 때 가장 오래된 것을 지운다 (한 달 약 24KB, 12달 약 290KB).
    // rawBegin() 뒤에 부른다
    const uint8_t  WX_MONTHS = 12;
    bool     wxBegin();
    bool     wxAppend(const WxRec& r);             // 마지막 것보다 앞이거나 같은 시각이면 쓰지 않는다 (false)
    bool     wxLast(WxRec& r);                     // 마지막에 쓴 것
    uint32_t wxCount();                            // 남아 있는 건수
    // 시각이 from 이상, until 이하인 것을 오래된 것부터
    void     wxEach(uint32_t from, uint32_t until, void (*fn)(const WxRec&, void*), void* ctx);
}
