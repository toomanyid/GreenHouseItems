#pragma once
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>

// ============================================================
//  4층: 동작 로그 (2026-12-12 사용자 결정). 시각이 붙은 글 한 줄씩 플래시에 남긴다.
//  어느 태스크에서든 add()로 메모리 고리에 넣고, 화면 태스크가 2초 안에 꺼내(pop) Store::logAppend로 쓴다.
//  그래서 갑자기 꺼져도 마지막 2초쯤만 잃는다. 시리얼 `log`, 텔레그램 `/log`로 읽는다.
//  - 되풀이되는 메시지는 넣지 않는다. 고장으로 쏟아지면(비상정지 선 떨림 등) 갈래마다 따로 막아
//    다른 갈래의 기록을 밀어내지 않게 하고, 막은 줄 수를 남긴다.
//  - 봇 토큰, 와이파이 비밀번호는 넣지 않는다.
// ============================================================
namespace ActLog {
    enum Cat : uint8_t { SYS, WIN1, WIN2, TEMP, INPUT_, USER, NET, CAT_COUNT };
    const uint8_t  RING = 48;
    const uint16_t LINE_MAX_ = 200;          // 글 길이 (바이트, 한글은 3). 넘으면 자른다
    const uint16_t OUT_MAX = LINE_MAX_ + 40; // pop이 채우는 한 줄 (시각, 갈래, 줄바꿈 포함)
    const uint8_t  BURST = 100;              // 갈래마다 한꺼번에 이만큼
    const uint32_t REFILL_MS = 20000;        // 그다음은 이만큼에 한 줄

    void begin();
    // 시계 (RTC 초와 그때의 millis). 0이면 시계 없음: 켠 뒤 초로 적는다. 시각은 꺼낼 때 계산한다
    void setClock(uint32_t clockS, uint32_t ms);
    void add(Cat c, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
    void addAt(uint32_t ms, Cat c, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
    // 한 줄을 꺼낸다. out은 OUT_MAX 이상. 길이를 돌려준다 (없으면 0)
    size_t pop(char* out, size_t n);
    uint8_t count();
}
