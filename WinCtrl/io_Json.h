#pragma once
#include <stdint.h>
#include <stddef.h>

// ============================================================
//  4층: 아주 작은 JSON 읽개 (텔레그램 응답용, 2026-12-03). 하드웨어를 부르지 않는다.
//  글을 고치지 않고 위치(포인터)만 돌려준다. 바깥 라이브러리를 쓰지 않으려고 만들었다.
// ============================================================
namespace Json {
    // 값 하나를 건너뛴 다음 위치 (틀린 글이면 nullptr)
    const char* skip(const char* p);
    // 객체(p는 '{' 또는 그 앞 공백)에서 키의 값 위치. "a.b.c"처럼 점으로 안쪽 객체를 따라간다
    const char* get(const char* obj, const char* path);
    // 배열(p는 '[')의 첫 값, 그다음 값 (없으면 nullptr)
    const char* first(const char* arr);
    const char* next(const char* item);
    bool toInt(const char* v, int64_t& out);
    // 문자열 값을 out에 (이스케이프 풀고 UTF-8로). 넘치면 잘라 넣고 false
    bool toStr(const char* v, char* out, size_t n);
    bool toBool(const char* v, bool& out);
}
