#pragma once
#include <stdint.h>
#include <stddef.h>
#include "io_Wx.h"

// ============================================================
//  4층: 와이파이와 텔레그램 펌웨어 업데이트 (2026-12-03 사용자 결정)
//  자기 태스크(코어 0, 화면 태스크보다 낮은 우선순위)에서 돈다. 모터, MC, 창, LCD, 플래시 저장은 만지지 않는다.
//  - 와이파이: 늘 켜고 끊기면 다시 연결. 이름과 비밀번호는 WPS나 시리얼 `wifi 이름 비밀번호`로,
//    ESP32가 자기 저장소에 기억한다. 연결이 없어도 제어는 그대로 돈다
//  - 텔레그램 봇: 주인 채팅이 보낸 .bin 파일을 받아 펌웨어를 바꾸고 다시 켠다 (창이 움직이는 중에도 받는다,
//    사용자 결정). /status는 상태. 봇 토큰과 주인 chat id는 시리얼 `tg token ...`, `tg chat ...`
//  - 시리얼 명령(time, log, raw, err, wifi/tg 보기)도 받는다 (2026-12-05): 글을 화면 태스크에 맡기고
//    (takeCommand) 그 답(putReply)을 메시지로, raw와 긴 답(log)은 파일로 보낸다
//  - 다시 켜기는 화면 태스크가 한다 (모아 둔 기록과 로그를 플래시에 쓴 뒤): restartRequested()
//  - 텔레그램 서버 인증서는 Go Daddy Root G2(2037년까지)로 확인한다
//  - NTP로 시스템 시각을 맞추고(2026-12-22), 한 시간에 한 번 기상청 관측과 거창군 예보를 받아 기록에 넘긴다.
//    둘 다 기록용이고 제어에는 쓰지 않는다. 기상청 키는 secrets.h (git에 없음)
// ============================================================
namespace Net {
    enum class State : uint8_t { NOT_SET, CONNECTING, CONNECTED, WPS };

    struct Info {
        State    state;
        char     ssid[33];
        char     ip[16];
        int8_t   rssi;
        bool     botSet;         // 토큰과 주인이 있음
        bool     botOk;          // 마지막 텔레그램 연결이 됨
        bool     otaRunning;
        uint8_t  otaPct;
        char     last[24];       // 마지막 일 (화면, 시리얼용 짧은 글)
    };

    // setup() 맨 앞에서 한 번: 텔레그램 업데이트 뒤 시험 (켠 횟수, 넘으면 이전 펌웨어로)
    void bootCheck();
    // 화면 태스크에서 Store를 읽은 뒤 한 번
    void begin(const char* token, int64_t owner);
    // 아래는 화면 태스크에서 부른다 (네트워크 태스크가 처리)
    void setBot(const char* token, int64_t owner);
    void connect(const char* ssid, const char* pass);
    void forget();
    void startWps();
    void setStatusText(const char* text);   // /status 답에 넣을 상태 글 (화면 태스크가 1초마다)
    Info info();
    // 텔레그램 명령 (2026-12-05). 화면 태스크가 주기마다 takeCommand를 보고, 있으면 처리해 putReply로 답한다.
    // buf는 malloc/ps_malloc한 것이고 네트워크 태스크가 보낸 뒤 푼다 (기다리다 그만뒀으면 putReply가 바로 푼다)
    bool takeCommand(char* line, size_t n);
    // 주인 채팅에 알림을 보낸다 (새 에러, 2026-12-05). 화면 태스크에서. 연결이 없으면 붙은 뒤 보낸다.
    // NOTIFY_MAX개까지 쌓고, 넘치면 새 것을 버리고 그 수를 다음 알림에 적는다
    void notify(const char* text);
    void putReply(char* buf, size_t len, bool cut);
    bool restartRequested();
    // 기상 기록 (2026-12-22, 제어에는 쓰지 않음): 한 시간에 한 건. 화면 태스크가 받아 플래시에 쓴다
    bool takeWx(WxRec& r);
    bool kmaKeySet();
}
