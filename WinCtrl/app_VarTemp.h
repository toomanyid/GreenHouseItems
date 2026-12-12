#pragma once
#include <stdint.h>
#include "Types.h"

// ============================================================
//  3층: 변온관리 (2026-12-06 사용자 결정, 딸기 습도). 하드웨어를 부르지 않아 PC에서 시험한다.
//  Dispatcher가 변온관리 모드일 때 매 주기 부른다. 하우스 모형 제어(app_TempRegulator)의 목표를
//  정하고, 환기 두 번은 직접 창을 연다. 경험상 자주 조금 여는 것보다 닫아서 빨리 데운 뒤
//  크게 환기하는 편이 습도에 낫다 (따뜻한 공기가 수분을 더 내보낸다).
//
//  하루 (시각은 일출·일몰 보정을 넣은 이 하우스의 해 기준):
//    밤    (보정 일몰 ~ 보정 일출): 하우스 모형 제어가 닫는다 (해 S = 0)
//    아침  MOR: 제어를 멈추고 닫힌 채 데운다. amEarly에 닿거나 보정 일출 + amMin이 되면 오전 환기
//    환기  AMV/PMV: 두 창을 home에서 openS초만큼 연다. 다 연 뒤 holdMin분이 지나거나
//          열 때 온도에서 drop만큼 떨어지면 닫는다. 시작할 때 minT 아래면 하지 않는다.
//          이미 그만큼 이상 열려 있으면 하지 않는다. 한번 시작하면 minT 아래로 내려가도 끝까지 간다
//    낮    DAY: 목표 dayT (하우스 모형 제어)
//    저녁  EVE (보정 일몰 − pmMin에 오후 환기를 한 뒤): 목표 eveT
//  단계 사이 목표는 바로 바뀐다. 켜거나 변온관리로 바꿨을 때 이미 지난 환기 시각은 건너뛴다.
// ============================================================

// 그날의 시각 (그날 0시부터 초)
struct VtDay {
    uint32_t rise, set;     // 계산한 일출, 일몰
    uint32_t riseC, setC;   // 보정한 일출(+riseMin), 일몰(−setMin)
    uint32_t am, pm;        // 오전 환기(보정 일출 + amMin), 오후 환기(보정 일몰 − pmMin)
};

namespace VarTempRules {
    // 위치는 하우스 모형과 같은 값 (TmParams)
    VtDay dayTimes(uint32_t clockS, const VarTempSettings& v);
    // 보정 일출·일몰만 바꿔 다시 셈 (계산한 일출, 일몰은 그대로)
    void applyShift(VtDay& d, const VarTempSettings& v);
    // 화면의 단계 이름 세 글자 ("---" = 변온관리 아님)
    const char* stageName(VtStage s);
}

class VarTemp {
public:
    struct WinView {
        bool     eligible;      // 온도제어에 참여 (LINK, 설정됨, 고장 아님)
        bool     moving;
        PosState posState;
        cs_t     pos, home, limit;
    };
    struct Out {
        VtStage  stage;
        bool     pauseReg;      // 하우스 모형 제어를 멈춤 (아침, 환기 중)
        int16_t  setT;          // 하우스 모형 제어의 목표 (0.1도)
        int16_t  target;        // 화면의 목표. TARGET_NONE = 없음 (밤)
        uint16_t ventLeftS;     // 열어 둔 동안 남은 초 (VENT_LEFT_NONE = 아님)
        bool     vent;          // 환기 중 (여는 중 포함)
        uint8_t  am, pm;        // VENT_WAIT, VENT_RUN, VENT_DONE, VENT_SKIP
        uint8_t  nJobs;
        Job      jobs[2];
    };

    // 처음부터 (변온관리로 바꿀 때, 켤 때). 이미 지난 환기 시각은 건너뛴다
    void reset() { _day = 0xFFFFFFFF; _phase = IDLE; }
    // clockS != 0. menu: 설정 메뉴 중이면 새 환기를 시작하지 않는다 (하던 환기는 끝까지)
    Out tick(uint32_t now, uint32_t clockS, bool tempValid, int16_t temp, bool menu,
             const VarTempSettings& s, const WinView v[2]);
    bool venting() const { return _phase != IDLE; }
    VentWhy ventWhy(bool pm) const { return pm ? _whyPm : _whyAm; }   // 로그용: 마지막으로 바뀐 이유

private:
    enum Phase : uint8_t { IDLE, OPENING, HOLD };
    void startVent(bool pm, uint32_t now, bool tempValid, int16_t temp, const VarTempSettings& s,
                   const WinView v[2], Out& o);
    void endVent(VentWhy why, const WinView v[2], Out& o);

    uint32_t _day = 0xFFFFFFFF;
    VtDay    _t = {};
    VarTempSettings _shiftFor = {};
    uint8_t  _am = VENT_WAIT, _pm = VENT_WAIT;
    VentWhy  _whyAm = VentWhy::PASSED, _whyPm = VentWhy::PASSED;
    Phase    _phase = IDLE;
    bool     _ventPm = false;
    int16_t  _t0 = 0;              // 열 때 온도
    bool     _t0Valid = false;
    uint32_t _openMs = 0;          // 열기 시작
    uint32_t _holdMs = 0;          // 다 연 때
};
