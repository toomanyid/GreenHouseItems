#pragma once
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// ============================================================
//  4층: 명령의 답을 쓸 곳 (2026-12-05). 같은 명령을 시리얼에도, 텔레그램(메모리에 모아 보냄)에도 답한다.
//  하드웨어를 부르지 않는다. 시리얼 쪽은 화면 태스크가 Out을 이어 만든다.
// ============================================================
struct Out {
    virtual void write(const char* s, size_t n) = 0;
    virtual ~Out() {}
    int printf(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        char b[256];
        va_list a;
        va_start(a, fmt);
        int n = vsnprintf(b, sizeof(b), fmt, a);
        va_end(a);
        if (n > 0) write(b, (size_t)n < sizeof(b) ? (size_t)n : sizeof(b) - 1);
        return n;
    }
    void print(const char* s) { write(s, strlen(s)); }
    void println(const char* s) { write(s, strlen(s)); write("\n", 1); }
};

// 미리 잡은 메모리에 모은다. 넘치면 거기서 자르고 full을 세운다 (끝에 0을 늘 둔다)
struct BufOut : Out {
    char*  buf;
    size_t cap, len = 0;
    bool   full = false;
    BufOut(char* b, size_t c) : buf(b), cap(c) { if (buf && cap) buf[0] = 0; }
    void write(const char* s, size_t n) override {
        if (!buf || cap == 0) { full = full || n > 0; return; }
        size_t room = cap - 1 - len;
        if (n > room) { n = room; full = true; }
        memcpy(buf + len, s, n);
        len += n;
        buf[len] = 0;
    }
};
