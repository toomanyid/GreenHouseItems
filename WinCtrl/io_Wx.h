#pragma once
#include <stdint.h>
#include <stddef.h>

// ============================================================
//  4층: 기상 기록 (2026-12-22 사용자 결정). 하드웨어를 부르지 않는다.
//  기상청 지상 관측(ASOS 284 거창, 시간 자료)과 거창군 동네예보(남상면 격자 77,85)를 한 시간에 한 건씩 남긴다.
//  **제어에는 쓰지 않는다.** 기록과 /status, /wx 보기에만 쓴다 (나중에 온도제어를 견줄 때 쓸 자료).
//  시각은 한국 시각(KST), 2000-01-01부터 지난 초 (Clock과 같음).
//  빈 값은 WX_NONE (16비트), WX_NONE8 (8비트).
// ============================================================
const int16_t WX_NONE = -32768;
const int8_t  WX_NONE8 = -128;

#pragma pack(push, 1)
struct WxRec {
    uint32_t time;       // 관측 시각 (정시, KST 초)
    // 관측 (기상청 ASOS)
    int16_t  ta;         // 기온 × 10 (℃)
    int16_t  hm;         // 습도 × 10 (%)
    int16_t  ws;         // 풍속 × 10 (m/s)
    int16_t  wd;         // 풍향 (기상청 값 그대로: 16방위 × 2, 0~36)
    int16_t  rn;         // 1시간 강수 × 10 (mm). 비가 없으면 0
    int16_t  ss;         // 1시간 일조 × 100 (시간)
    int16_t  si;         // 1시간 일사 × 100 (MJ/m²)
    int8_t   ca;         // 전운량 (0~10)
    // 예보 (거창군 동네예보, 관측 시각에 가장 가까운 것)
    int8_t   fcDh;       // 예보 시각 − 관측 시각 (시간)
    int8_t   ft;         // 기온 (℃, 정수)
    uint8_t  sky;        // 하늘 1 맑음, 3 구름 많음, 4 흐림 (0 없음)
    uint8_t  pty;        // 강수 형태 0 없음, 1 비, 2 비/눈, 3 눈, 4 소나기 (255 없음)
    uint8_t  pop;        // 강수 확률 % (255 없음)
    uint8_t  reh;        // 습도 % (255 없음)
    uint8_t  flags;      // 1 관측 있음, 2 예보 있음
    int16_t  wsd;        // 풍속 × 10 (m/s)
    int16_t  vec;        // 풍향 (도)
    uint8_t  ver;        // 기록 모양 (WX_VERSION)
    uint8_t  pad;
};
#pragma pack(pop)
const uint8_t WX_VERSION = 1;

namespace Wx {
    void clear(WxRec& r, uint32_t time);    // 모두 빈 값으로
    // 기상청 kma_sfctm2.php 답(글 표)에서 자료 줄 하나를 읽어 관측 칸과 time을 채운다. 자료 줄이 없으면 false
    bool parseKma(const char* text, WxRec& r);
    // 거창군 hour3forecast 답(JSON 배열)에서 예보 시각이 r.time에 가장 가까운 것(±3시간 안)으로 예보 칸을 채운다
    bool parseForecast(const char* json, WxRec& r);
    // "YYYYMMDDHHMI" → KST 초. 틀리면 0
    uint32_t parseStamp(const char* s, size_t n);
    // 한 줄 글 (CSV 머리글과 줄, /status 한 줄)
    const char* csvHeader();
    int  csvLine(const WxRec& r, char* out, size_t n);
    int  shortText(const WxRec& r, char* out, size_t n);   // "12-22 19시 0.8도 79% 0.9m/s, 예보 맑음 1도"
}
