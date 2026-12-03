#pragma once
#include <stdint.h>
#include <stddef.h>

// ============================================================
//  4층: 텔레그램으로 받은 메시지를 어떻게 할지 (2026-12-03). 하드웨어를 부르지 않는다.
//  - 주인 채팅(chat id)을 정하지 않았으면 누구에게든 그 사람의 chat id만 알려 준다 (업데이트 안 받음)
//  - 주인이 아닌 채팅은 답하지 않는다
//  - 주인이 보낸 .bin 파일은 펌웨어 업데이트, /status는 상태, 그 밖은 도움말
// ============================================================
namespace NetRules {
    enum class TgAct : uint8_t { IGNORE, TELL_ID, HELP, STATUS, OTA, BAD_FILE, TOO_BIG };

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

    TgAct decide(const TgMsg& m, int64_t owner, uint32_t maxSize);
    // getUpdates 응답의 첫 업데이트를 읽는다. 업데이트가 없으면 false. message가 아닌 것은 updateId만 채운다
    bool parseUpdate(const char* body, TgMsg& m);
    // getFile 응답의 file_path
    bool parseFilePath(const char* body, char* out, size_t n);
    // URL에 넣을 글 (UTF-8 그대로 %XX로). 넘치면 잘라 넣고 false
    bool urlEncode(const char* in, char* out, size_t n);
}
