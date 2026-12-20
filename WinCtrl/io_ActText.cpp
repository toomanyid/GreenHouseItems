#include "io_ActText.h"
#include "app_VarTemp.h"
#include "app_TempRegulator.h"
#include <stdio.h>
#include <string.h>

namespace ActText {

// 정수를 소수로. "12.34"
struct Num {
    char s[16];
    Num(int32_t v, int32_t div) {
        int32_t a = v < 0 ? -v : v;
        int digits = div >= 10000 ? 4 : div >= 1000 ? 3 : div >= 100 ? 2 : 1;
        snprintf(s, sizeof(s), "%s%ld.%0*ld", v < 0 ? "-" : "", (long)(a / div), digits, (long)(a % div));
    }
};
// 위치: "45.0%(31.50초)", 닫힘, 모름
struct Pos {
    char s[40];
    Pos(int32_t cs, int32_t pct) {
        if (pct < 0) snprintf(s, sizeof(s), "모름");
        else if (cs <= 0) snprintf(s, sizeof(s), "닫힘");
        else snprintf(s, sizeof(s), "%s%%(%s초)", Num(pct, 10).s, Num(cs, 100).s);
    }
};
struct Temp {
    char s[16];
    explicit Temp(int32_t t) {
        if (t == TARGET_NONE) snprintf(s, sizeof(s), "모름");
        else snprintf(s, sizeof(s), "%s도", Num(t, 10).s);
    }
};

const char* cause(Cause c) {
    static const char* const N[] = { "없음", "과부하", "전류 없음", "리밋에 닿음", "드라이버 고장 신호", "시간 초과",
                                     "원점 센서", "MC 이상", "원점 센서 이상", "온도 센서 끊김", "온도 센서 범위 밖" };
    uint8_t i = (uint8_t)c;
    return i < sizeof(N) / sizeof(N[0]) ? N[i] : "?";
}

static const char* cutText(uint8_t c, bool down) {
    switch ((Cut)c) {
    case Cut::ARRIVED:    return "목표 도착";
    case Cut::LIMIT:      return "상한 리밋 설정에 닿음";
    case Cut::END_STOP:   return down ? "하한에 닿음(전류 끊김)" : "상한에 닿음(전류 끊김)";
    case Cut::REVERSE:    return "방향 전환";
    case Cut::USER:       return "사용자 정지";
    case Cut::ESTOP:      return "비상정지";
    case Cut::TEMP_LOST:  return "온도 센서 끊김";
    case Cut::NO_CURRENT: return "전류 없음";
    case Cut::TIMEOUT:    return "시간 초과";
    case Cut::OVERLOAD:   return "과부하";
    case Cut::DRIVER:     return "드라이버 고장 신호";
    case Cut::SENSOR:     return "원점 센서 이상";
    case Cut::CAL_PAUSE:  return "흘러내림 재기, 쉼";
    case Cut::BACKOFF:    return "되돌림 끝";
    case Cut::NONE:       return "움직이지 않음";
    default:              return "그 밖";
    }
}

static const char* source(uint8_t s) { return (JobSource)s == JobSource::ENCODER ? "사용자" : "온도제어"; }

static const char* stateText(uint8_t s) {
    switch ((WinState)s) {
    case WinState::IDLE:        return "쉼";
    case WinState::LIMIT:       return "상한 리밋에서 쉼";
    case WinState::FAULT:       return "고장으로 멈춤";
    case WinState::ESTOP:       return "비상정지로 멈춤";
    case WinState::CALIBRATING: return "측정 중";
    default:                    return "움직이는 중";
    }
}

static const char* calText(uint8_t p) {
    switch ((CalPhase)p) {
    case CalPhase::DOWN_FIRST: return "측정 1 하한까지 내림";
    case CalPhase::UP:         return "측정 2 상승 시간";
    case CalPhase::DOWN:       return "측정 3 하강 시간";
    case CalPhase::UP2:        return "측정 4 다시 올림";
    case CalPhase::DOWN2:      return "측정 5 끊으며 내림";
    default:                   return "측정";
    }
}

static const char* homeText(uint8_t p) {     // Window::HomePhase 순서
    static const char* const N[] = { "원점 잡기, 센서까지", "원점 잡기, 센서 아래로 더", "원점 잡기, 센서 지점 찾기", "원점 잡기, 하한까지" };
    return p < 4 ? N[p] : "원점 잡기";
}

static const char* vent(bool pm) { return pm ? "오후 환기" : "오전 환기"; }
static const char* both(uint8_t m) { return m == 3 ? "W1,W2" : (m == 1 ? "W1" : (m == 2 ? "W2" : "-")); }

static void flagText(char* out, size_t n, uint8_t f) {
    snprintf(out, n, "%s", (f & 8) ? " 밤" : "");
}

void format(const ActEvent& e, char* out, size_t n) {
    const int32_t* v = e.v;
    const char* way = e.c ? "하강" : "상승";
    switch (e.act) {
    case Act::JOB:
        if ((JobType)e.a == JobType::CALIBRATE) snprintf(out, n, "시도: 이동 시간 측정 (지금 %s)", Pos(v[0], v[1]).s);
        else snprintf(out, n, "%s: %s, %s -> %s%s", e.c ? "목표 바뀜" : "시도", source(e.b), Pos(v[0], v[1]).s, Pos(v[2], v[3]).s,
                      (JobType)e.a == JobType::HOME ? " (원점부터)" : "");
        return;
    case Act::JOB_NONE: snprintf(out, n, "사용자 목표: 이미 그 자리라 움직이지 않음 (%s)", Pos(v[0], v[1]).s); return;
    case Act::REJECT:
        snprintf(out, n, "거절: %s의 %s, %s", source(e.b), (JobType)e.a == JobType::CALIBRATE ? "측정" : "이동", stateText(e.c));
        return;
    case Act::DRIVE: {
        const char* what = "";
        char t[64];
        switch ((WinState)e.a) {
        case WinState::HOMING:      what = homeText(e.b); break;
        case WinState::CLOSING:     what = "닫기"; break;
        case WinState::FAULT:       what = "과부하 되돌림"; break;
        case WinState::CALIBRATING:
            if ((CalPhase)e.b == CalPhase::DOWN2) { snprintf(t, sizeof(t), "%s %ld구간", calText(e.b), (long)v[2] + 1); what = t; }
            else what = calText(e.b);
            break;
        default:                    what = "목표로"; break;
        }
        snprintf(out, n, "모터 %s 시작: %s, 위치 %s", way, what, Pos(v[0], v[1]).s);
        return;
    }
    case Act::RUN: snprintf(out, n, "모터 %s 중: 2초 뒤 전류 %ldmA, 위치 %s", way, (long)v[0], Pos(v[1], v[2]).s); return;
    case Act::CUT:
        if (e.b) snprintf(out, n, "모터 %s 취소: %s (MC를 기다리던 중)", way, cutText(e.a, e.c));
        else snprintf(out, n, "모터 %s 끊음: %s, %s초 돌림, 계산 위치 %s, 전류 최대 %ldmA 평균 %ldmA", way, cutText(e.a, e.c),
                      Num(v[0], 100).s, Pos(v[1], v[2]).s, (long)v[3], (long)v[4]);
        return;
    case Act::END:
        snprintf(out, n, "끝: %s, 위치 %s, %s초 걸림, 마지막 %s", stateText(e.a), Pos(v[0], v[1]).s, Num(v[2], 100).s,
                 (Cut)e.b == Cut::END_STOP ? "리밋에 닿음" : cutText(e.b, false));
        return;
    case Act::JUDGE:
        if ((Cause)e.a == Cause::OVERLOAD || (Cause)e.a == Cause::NO_CURRENT)
            snprintf(out, n, "판정 %s: %s 중 전류 %ldmA (경계 %ldmA), 출발 뒤 %s초, 위치 %s", cause((Cause)e.a), way, (long)v[0], (long)v[1],
                     Num(v[2] / 10, 100).s, Pos(v[3], v[4]).s);
        else
            snprintf(out, n, "판정 %s: %s 중 전류 %ldmA, 출발 뒤 %s초, 위치 %s", cause((Cause)e.a), way, (long)v[0],
                     Num(v[2] / 10, 100).s, Pos(v[3], v[4]).s);
        return;
    case Act::RESYNC:
        snprintf(out, n, "예상보다 일찍 상한에 닿음: 계산 %s초, top %s초. %s", Num(v[0], 100).s, Num(v[1], 100).s,
                 e.a ? "top으로 고치고 이어감" : "원점부터 다시");
        return;
    case Act::PASS: snprintf(out, n, "원점 센서 지점 통과: 위치를 %s초로 맞춤", Num(v[0], 100).s); return;
    case Act::FIND:
        if (e.a == 2) snprintf(out, n, "시도: 위치 찾기 이어서, 찾은 자리로 되돌아감");
        else if (e.a == 1) snprintf(out, n, "시도: 위치 찾기 이어서 내려감 (앞서 %s초 내려옴)", Num(v[0], 100).s);
        else snprintf(out, n, "시도: 위치를 몰라 내려가며 찾기");
        return;
    case Act::FIND_AT:
        snprintf(out, n, "위치 찾음: %s초 내려왔으니 %s초에 있었음 -> %s로 감", Num(v[0], 100).s, Num(v[1], 100).s, Pos(v[2], v[3]).s);
        return;
    case Act::FIND_WAIT: snprintf(out, n, "위치를 찾지 못함: %lu초 뒤 다시", (unsigned long)(FIND_RETRY_MS / 1000)); return;
    case Act::FIND_HOLD: snprintf(out, n, "사용자가 세움: 다음 이동까지 스스로 위치를 찾지 않음"); return;
    case Act::SENSOR:
        snprintf(out, n, "원점 센서 입력 %s", (SensorState)e.a == SensorState::PRESENT ? "ON" : ((SensorState)e.a == SensorState::ABSENT ? "OFF" : "모름"));
        return;
    case Act::SENSOR_KNOWN: snprintf(out, n, "원점 센서 %s으로 정함", e.a ? "있음" : "없음"); return;
    case Act::FAULT_CLEAR: snprintf(out, n, "고장 해제: %s", cause((Cause)e.a)); return;
    case Act::FAULT_RESTORE: snprintf(out, n, "확인하지 않은 고장이 있어 고장으로 시작: %s", cause((Cause)e.a)); return;
    case Act::CAL1:
        snprintf(out, n, "측정 %s%s%s%s: 상승 %s초, 하강 %s초, I MAX 상승 %ld 하강 %ldmA, 평균 상승 %ld 하강 %ldmA",
                 (CalPhase)e.a == CalPhase::DONE ? "완료" : "실패", (Cause)e.b != Cause::NONE ? " " : "",
                 (Cause)e.b != Cause::NONE ? cause((Cause)e.b) : "", e.c ? " (값이 범위 밖)" : "", Num(v[0], 100).s, Num(v[1], 100).s,
                 (long)v[2], (long)v[3], (long)v[4], (long)v[5]);
        return;
    case Act::CAL2:
        snprintf(out, n, "측정 흘러내림: 다시 상승 %s초, %u번 끊은 하강 %s초, 한 번에 %s초", Num(v[0], 100).s, (unsigned)e.b,
                 Num(v[1], 100).s, Num(v[2], 100).s);
        return;
    case Act::BOOT:
        snprintf(out, n, "켤 때 점검 끝: 온도 센서 %s(%ldµA), 비상 버튼 뒤 %ldmV, MC 뒤 %ldmV", e.a ? "있음" : "없음", (long)v[0],
                 (long)v[1], (long)v[2]);
        return;
    case Act::ESTOP: snprintf(out, n, "비상정지 %s (%ldmV)", e.a ? "눌림: 모두 멈춤" : "풀림: 바로 동작", (long)v[0]); return;
    case Act::MC: snprintf(out, n, "MC %s (%ldmV)", e.a == 2 ? "붙음 확인" : (e.a ? "붙임" : "뗌"), (long)v[0]); return;
    case Act::TEMP_SENS:
        if (e.a == 2) snprintf(out, n, "온도 센서 돌아옴: %ldµA, %s", (long)v[0], Temp(v[1]).s);
        else snprintf(out, n, "온도 센서 %s: %ldµA, 마지막 온도 %s. 온도제어가 움직이던 창을 세움", e.a ? "범위 밖" : "끊김", (long)v[0],
                      Temp(v[1]).s);
        return;
    case Act::DECIDE:
        // 2026-12-20 "반응 보고 다시": 이유, 지금 온도, 목표, 속도, 3분 뒤 예측, 지금 개도, 여닫은 초
        snprintf(out, n, "판단 %s:%s%s%s%s %s도 목표 %s도, 속도 %s도/분, 예측 %s도, 개도 %s%%%s%s%s", trWhyName(e.a),
                 e.b ? " " : "", e.b ? both(e.b) : "", e.b ? " 이동," : "",
                 e.c ? (e.c == 3 ? " W1,W2 닫기," : (e.c == 1 ? " W1 닫기," : " W2 닫기,")) : "", Num(v[0], 100).s, Num(v[1], 10).s,
                 Num(v[2], 1000).s, Num(v[3], 100).s, Num(v[4], 10).s, v[5] ? ", " : "", v[5] ? Num(v[5], 10).s : "", v[5] ? "초" : "");
        return;
    case Act::TFLAGS: {
        char a[64], b[64];
        flagText(a, sizeof(a), e.b);
        flagText(b, sizeof(b), e.a);
        snprintf(out, n, "온도제어 상태:%s ->%s", a[0] ? a : " 보통", b[0] ? b : " 보통");
        return;
    }
    case Act::TARGET: snprintf(out, n, "목표 온도 %s -> %s", Temp(v[0]).s, Temp(v[1]).s); return;
    case Act::STAGE:
        snprintf(out, n, "변온관리 단계 %s -> %s, 온도 %s, 목표 %s", VarTempRules::stageName((VtStage)e.b),
                 VarTempRules::stageName((VtStage)e.a), Temp(v[0]).s, v[1] == TARGET_NONE ? "없음" : Temp(v[1]).s);
        return;
    case Act::VENT: {
        const char* w = "";
        switch ((VentWhy)e.b) {
        case VentWhy::COLD:         w = ": 온도가 환기 하한 아래이거나 모름"; break;
        case VentWhy::OPEN_ALREADY: w = ": 이미 그만큼 열려 있거나 움직일 창이 없음"; break;
        case VentWhy::PASSED:       w = ": 시각이 지남"; break;
        case VentWhy::DROPPED:      w = ": 온도가 정한 만큼 떨어짐"; break;
        case VentWhy::HELD:         w = ": 정한 시간이 지남"; break;
        default: break;
        }
        snprintf(out, n, "%s %s%s, 온도 %s", vent(e.c), e.a == VENT_RUN ? "시도, 창을 엶" : (e.a == VENT_DONE ? "끝, 창을 닫음" : "건너뜀"), w,
                 Temp(v[0]).s);
        return;
    }
    case Act::VENT_HOLD: snprintf(out, n, "%s 다 열림: 길게는 %ld초 뒤 닫음, 온도 %s", vent(e.c), (long)v[1], Temp(v[0]).s); return;
    case Act::LATE: snprintf(out, n, "제어 주기가 %ldms 밀림", (long)v[0]); return;
    case Act::QUEUE_FULL: snprintf(out, n, "알림 큐가 넘쳐 모두 정지"); return;
    }
    snprintf(out, n, "?");
}

}  // namespace ActText
