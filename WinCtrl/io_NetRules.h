#pragma once
#include <stdint.h>
#include <stddef.h>
#include "config.h"

// ============================================================
//  4층: 텔레그램으로 받은 메시지를 어떻게 할지 (2026-12-03). 하드웨어를 부르지 않는다.
//  - 주인 채팅(chat id)을 정하지 않았으면 누구에게든 그 사람의 chat id만 알려 준다 (업데이트 안 받음)
//  - 주인이 아닌 채팅은 답하지 않는다
//  - 주인이 보낸 .bin 파일은 펌웨어 업데이트. 이름이 FW_PREFIX(winctrl_<구성>_)로 시작해야 받는다 (2026-12-25,
//    같은 기판에 드라이버 구성과 MC 구성이 있어 다른 구성의 펌웨어를 막는다). 그 밖에 /status는 상태, 그 밖은 도움말
//  - 시리얼 명령을 텔레그램에서도 (2026-12-05 사용자 결정): /time, /raw, /err, /wifi, /tg를 화면 태스크에 맡긴다.
//    d1 d2 d3는 시리얼 전용. 연결 설정은 보기만 (/wifi, /tg 뒤에 값을 붙이거나 /wps는 시리얼과 메뉴에서만):
//    원격에서 바꾸다 연결이 끊기면 되돌릴 수 없다
//  - 설정 보기·바꾸기 /set, 모드 /mode (2026-12-15 사용자 결정). 바꿀 수 있는 항목은 화면 태스크가 정한다
//    (온도, 소리만. 창과 구성은 보기만)
//  - 모든 명령 뒤 '?'는 쓰는 법 (/?, /set ?, /set tmp ?, /log ? ...). 연결 설정 명령도 '?'는 보기라 받는다
// ============================================================
namespace NetRules {
    enum class TgAct : uint8_t { IGNORE, TELL_ID, HELP, STATUS, OTA, BAD_FILE, WRONG_FW, TOO_BIG, COMMAND, SERIAL_ONLY };

    struct TgMsg {
        int64_t  updateId;
        int64_t  chat;
        bool     hasFile;
        uint32_t fileSize;
        char     text[64];
        char     fileId[128];
        char     fileName[64];
    };

    const uint32_t MIN_FW = 64 * 1024;   // 이보다 작은 .bin은 펌웨어가 아니다
    const char* const FW_PREFIX = "winctrl_" FW_VARIANT "_";   // 받는 펌웨어 파일 이름의 앞 (대소문자 무시)

    TgAct decide(const TgMsg& m, int64_t owner, uint32_t maxSize);
    // 텔레그램 글을 시리얼 명령 줄로: 앞의 '/'와 첫 낱말 뒤 '@봇이름'을 빼고 첫 낱말은 소문자로.
    // "/raw@WinCtrl_001_bot 24" → "raw 24"
    void toCommand(const char* text, char* line, size_t n);
    // getUpdates 응답의 첫 업데이트를 읽는다. 업데이트가 없으면 false. message가 아닌 것은 updateId만 채운다
    bool parseUpdate(const char* body, TgMsg& m);
    // getFile 응답의 file_path
    bool parseFilePath(const char* body, char* out, size_t n);
    // /set 값 읽기 (2026-12-15). 앞뒤 빈칸 없이 전체가 맞아야 true
    bool parseTenths(const char* s, int32_t& v);     // "20" "20.5" "-1.5" → 0.1 단위 (소수 한 자리까지)
    bool parseInt(const char* s, int32_t& v);        // "30" "-5"
    bool parseOnOff(const char* s, int32_t& v);      // on/off, 1/0, 켬/끔 → 1/0
    // URL에 넣을 글 (UTF-8 그대로 %XX로). 넘치면 잘라 넣고 false
    bool urlEncode(const char* in, char* out, size_t n);
}
