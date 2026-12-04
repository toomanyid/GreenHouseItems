#pragma once
#include <stdint.h>

// ============================================================
//  4층: 온도제어 성적 (개발 시험용, 2026-11-28). 하드웨어를 부르지 않는다.
//  화면 태스크가 1초마다 상태 복사본에서 한 칸을 넣는다.
//   - 최근 10분 (계속 밀려감): 2004 LCD 아래 두 줄에 보인다
//   - 30초 원본 (32바이트): 플래시에만 30일 (Store). 10분 요약과 PSRAM 기록은 뺐다 (2026-12-03 사용자 결정)
//  성적은 자동이고 온도 센서가 정상인 동안만 센다. 창이 이미 끝에 있어 원하는 온도로 갈 수 없는 동안
//  (추운데 모두 CLOSE, 더운데 모두 상한 리밋이나 top)도 뺀다 (2026-11-28).
// ============================================================

struct StatSample {          // 1초 한 칸
    bool    active;          // 자동이고 온도 센서 정상 (성적에 셈)
    int16_t temp;            // 0.1도
    int16_t setT;
    int16_t deadband;
    bool    moving;          // 어느 창이든 구동 중
    bool    moveStart;       // 이번 초에 움직이기 시작함
    int16_t pos1, pos2;      // 0.1%, 모르면 -1
    int32_t gain;            // 효과의 세기 (0 = 모름)
    bool    warn;            // 미확인 경고가 있음
    bool    saturated;       // 창이 끝에 있어 원하는 온도로 갈 수 없음 (성적에서 뺌)
};

#pragma pack(push, 1)
struct StatRaw {             // 30초 원본 (플래시, 32바이트, 2026-12-03)
    uint32_t time;           // Clock 초. RTC가 없으면 켠 뒤 초 | 0x80000000
    int16_t  temp;           // 0.1도, 센서가 없거나 끊기면 -32768
    int16_t  setT;
    int16_t  pos1, pos2;     // 0.1%, 모르면 -1
    int16_t  slope;          // 지금 온도제어(app_TempControl)의 기울기, 분당 0.01도
    uint16_t gain10;         // 지금 온도제어의 효과의 세기 ÷ 10
    // 새 온도제어(하우스 모형)를 그림자로 돌린 값. 창을 움직이지 않는다 (2026-12-03)
    int16_t  alpha;          // α̂ × 1000 (℃/분)
    uint16_t b;              // b̂ × 10000 (/분). 2026-12-04 전 기록은 × 1000
    uint16_t sigmaB;         // b̂의 불확실성 × 10000 (2026-12-04 전 × 1000)
    int16_t  beta;           // β̂ (평균 외기) × 100 (℃)
    int16_t  d;              // d̂ × 10000 (℃/분)
    int16_t  q;              // 마지막 판단의 Q* × 1000 (℃/분)
    uint16_t uCmd;           // 마지막 판단의 개도 명령 0.1% (두 창 평균)
    uint8_t  flags;          // 비트 0 모형 돌아감, 1 단순 규칙, 2 한 창, 3 밤, 4 긴급 닫기, 5 RTC 시각
    uint8_t  spare;
};
#pragma pack(pop)

struct StatRolling {         // 최근 10분
    uint16_t n;              // 센 초
    uint16_t rmsC;           // 0.01도
    uint8_t  inBand;         // %
    int16_t  maxOver, maxUnder;   // 0.1도
    uint8_t  moves;
    uint16_t motorS;
};

const uint32_t STAT_TIME_UPTIME = 0x80000000u;   // RTC가 없을 때 시각 표시

class Stats {
public:
    static const uint16_t WINDOW = 600;          // 10분
    void second(const StatSample& s);
    StatRolling rolling() const;

private:
    struct Cell { int16_t err; uint8_t flags; };   // 비트 0 센 초, 1 불감대 안, 2 구동, 3 움직임 시작
    Cell     _ring[WINDOW] = {};
    uint16_t _head = 0;
    uint16_t _filled = 0;
};

namespace StatMath {
    uint32_t isqrt(uint64_t v);
}
