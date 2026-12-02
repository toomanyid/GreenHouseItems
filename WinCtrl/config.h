#pragma once
#include <stdint.h>

// ============================================================
//  버전과 제품명
// ============================================================
const uint8_t  FW_VERSION_MAJOR = 0;
const uint8_t  FW_VERSION_MINOR = 90;     // 00.90으로 표시 (2026-11-28, 전에는 00.09)
#define PRODUCT_NAME "WIN CTRL"            // 10글자까지 (임시)

// ============================================================
//  단위
//    시간과 위치: cs (0.01초 = 1), 타이머: ms, 전류: mA,
//    출력 비율: 천분율 (1000 = 100%), 온도: 0.1도 = 1
// ============================================================
typedef int32_t cs_t;
const cs_t     CS_EMPTY = -1;               // 설정값이 비어 있음
const cs_t     CS_STEP  = 50;               // 직접 입력하는 시간 설정값의 단위 (0.5초)

// 화면 표시와 위치 입력은 위치 백분율, 0.1 = 1 (스펙 3절).
//   0.0 = CLOSE(bottom), 1.0 = home, 99.9 = top. 100은 쓰지 않는다. 위치(cs)는 bottom = 0.
typedef int16_t pct_t;
const pct_t    PCT_CLOSE = 0;
const pct_t    PCT_MIN   = 10;               // 1.0
const pct_t    PCT_MAX   = 999;              // 99.9. 상한 리밋 설정에서는 "리밋 없음"
const pct_t    PCT_STEP  = 5;                // 엔코더 한 칸 0.5
const pct_t    PCT_UNKNOWN = -1;             // 위치 모름

// ============================================================
//  제어 주기와 구동
// ============================================================
const uint32_t CONTROL_PERIOD_MS     = 10;
const uint32_t UI_PERIOD_MS          = 20;
const uint32_t SOFT_START_MS         = 600;
const uint32_t REVERSE_WAIT_MS       = 1000;  // 방향 전환 정지 시간 (전원 켠 뒤 첫 구동 전에도)
const uint32_t RELAY_SETTLE_MS       = 100;   // 주 차단 MC를 붙인 뒤 구동까지
const uint32_t RELAY_RELEASE_DELAY_MS = 100;  // 끊은 뒤 MC를 떼기까지 (임시)
const uint32_t RELAY_HOLD_MS         = 10000; // 두 창이 모두 멈춘 뒤 MC를 더 붙여 두는 시간 (스펙 6절)
const uint32_t PWM_FREQ_HZ           = 20000;
const uint16_t DUTY_FULL             = 1000;

// ============================================================
//  전류 판정
// ============================================================
const uint32_t OVERLOAD_WINDOW_MS    = 300;   // 과부하 판정 평균 시간
const uint32_t START_IGNORE_MS       = 1000;  // 기동 후 판정 제외 시간
// 내장 리밋에 닿아 선 뒤 반대로 출발하면, 리밋 스위치가 다시 붙을 때까지(실물 약 5초)
// 전류가 다이오드를 거쳐 낮게 흐른다. 이 동안은 리밋 도달(전류 끊김)과 무전류 판정을 하지 않는다.
// 과부하와 드라이버 고장 판정은 그대로 한다. (2026-11-25 사용자 결정, 실물로 맞춘 값)
const uint32_t LIMIT_RELEASE_MS      = 5000;
// 올라가다 상한 내장 리밋에 닿은 위치가 top에서 상승 시간의 이 비율(%) 안이면 고장이 아니라 도착으로 본다.
// 위치를 시간으로 세므로 속도가 조금만 달라도 top(99.9%) 전에 리밋에 닿는다. 위치는 top으로 고쳐 쓴다.
// (2026-11-25 사용자 결정, 2%는 임시 값)
const int32_t  LIMIT_NEAR_TOP_PCT    = 2;
const uint32_t OVERLOAD_BACKOFF_MS   = 1500;  // 과부하 후 되돌림 시간
const int32_t  NO_CURRENT_MA         = 100;   // 전류 없음으로 보는 경계 (무전류, 리밋 도달 판정).
                                               // 2026-11-25 300→100: 부하 없는 책상 모터 상승이 160~300mA, 리밋에 닿은 순간 0~81mA
const int32_t  FIXED_LIMIT_MA_50W    = 5000;  // 모델별 고정 상한
const int32_t  FIXED_LIMIT_MA_300W   = 20000;
const uint32_t REFAULT_WINDOW_MS     = 60000; // 해제 후 이 시간 안에 다시 고장 나면 위치를 "모름"으로 (임시)

// 전류 환산: BTS7960 IS 전류 = 부하 전류 / KILIS. 실물로 확인 후 조정 (임시)
const int32_t  BTS_KILIS             = 8500;
const int32_t  SENSE_OHM_50W         = 2200;
const int32_t  SENSE_OHM_300W        = 817;   // 2.2kΩ ∥ 1.3kΩ (모델 점퍼)
const int32_t  DRIVER_FAULT_MV       = 3000;  // 감지 전압이 이 이상이면 드라이버 고장 신호 (임시)

// ============================================================
//  원점 센서와 위치
// ============================================================
const uint32_t SENSOR_DEBOUNCE_MS    = 100;   // 같은 값이 이어져야 상태를 바꿈 (임시)
const uint32_t HOME_EXTRA_DOWN_MS    = 1000;  // 원점 잡기에서 더 내리는 시간
const cs_t     POS_CHECK_MARGIN      = 500;   // 센서 지점보다 5초 넘게 위인데 "있음"이면 이상 (임시)
const cs_t     LIMIT_BACKUP_MARGIN   = 50;    // 상한 리밋 세 번째 겹의 여유 (임시)
const uint32_t MAX_RUN_FALLBACK_MS   = 1200000; // 최대 구동 시간을 알 수 없을 때 (20분)

// 모터 정보(창 설정)가 비어 있을 때 쓰는 모델별 기본값 (스펙 8절, 2026-11-22)
// 비어 있는 항목만 채운다. 켤 때 "모터 정보 없음" 경고를 띄우고 누를 때까지 기다린다.
const cs_t     DEFAULT_TRAVEL_CS_50W  = 15000;  // 상승/하강 시간 150초
const cs_t     DEFAULT_TRAVEL_CS_300W = 30000;  // 300초
const cs_t     DEFAULT_HOME_CS_50W    = 2000;   // 원점 시간 20초
const cs_t     DEFAULT_HOME_CS_300W   = 0;      // 0초 (home = bottom)
const int32_t  DEFAULT_IMAX_MA_50W    = 3000;   // 최대 운전 전류 (넘으면 과부하)
const int32_t  DEFAULT_IMAX_MA_300W   = 10000;
const uint8_t  CAL_IMAX_RATE_X10      = 13;     // 측정한 최대 전류 × 1.3을 최대 운전 전류로 저장

// ============================================================
//  이동 시간 측정
// ============================================================
const uint32_t CAL_TIMEOUT_MS        = 600000; // 10분

// ============================================================
//  MC와 비상정지 (분압 100k/10k: 24V → 약 2.18V)
// ============================================================
const int32_t  RELAY_ON_MV           = 12000; // MC 뒤 24V 쪽 전압이 이 이상이면 "있음" (임시)
const int32_t  RELAY_OFF_MV          = 5000;  // 이 미만이면 "없음" (임시)
const uint32_t RELAY_DECAY_MS        = 3000;  // 뗀 뒤 전압이 빠지기를 기다리는 시간 (임시)
const uint32_t RELAY_SELFTEST_STEP_MS = 200;
const int32_t  ESTOP_OK_MV           = 12000; // 비상 버튼 뒤 전압이 이 미만이면 비상정지 (임시)
const uint32_t ESTOP_DEBOUNCE_MS     = 30;

// ============================================================
//  조작과 화면
// ============================================================
const uint32_t INPUT_COMMIT_MS       = 2000;  // 입력 확정 시간
// 지그재그 취소: 같은 방향 ZIGZAG_RUN칸 이상을 방향을 바꿔 ZIGZAG_RUNS번(+3 -3 +3), ZIGZAG_MS 안에 (2026-11-25, 11-26에 4번→3번)
const uint8_t  ZIGZAG_RUN            = 3;
const uint8_t  ZIGZAG_RUNS           = 3;
const uint32_t ZIGZAG_MS             = 1000;
const uint32_t ZIGZAG_QUIET_MS       = 500;   // 판정 뒤 이어 비트는 칸은 이만큼 멈출 때까지 버린다
// 위치 입력이 1.0(home)에 닿으면 이 시간 동안 돌려도 더 가지 않는다 (2026-11-25)
const uint32_t SNAP_HOME_MS          = 400;
// 위치 입력 가속: 같은 방향으로 이어 돌린 칸 수로 한 칸의 크기를 키운다 (2026-11-25)
// 1~4번째 ×1, 5~7번째 ×2, 8번째부터 ×5. 칸 사이가 POS_ACCEL_GAP_MS를 넘거나 방향이 바뀌면 처음부터
const uint32_t POS_ACCEL_GAP_MS      = 300;
const uint8_t  POS_ACCEL_X2_FROM     = 5;
const uint8_t  POS_ACCEL_X5_FROM     = 8;
const uint32_t LONG_PRESS_MS         = 3000;
const uint8_t  PRESS_TURN_STEPS      = 2;     // 누른 채 같은 방향 이만큼 돌리면 자동/수동 선택 (시험, 2026-11-26)
const uint32_t PRESS_TURN_QUIET_MS   = 1000;  // 그렇게 모드를 바꾼 뒤 뗀 때부터 입력 무시
const uint32_t SPLASH_MS             = 3000;
const uint32_t BACKLIGHT_OFF_MS      = 300000; // 조작 없이 5분
const uint32_t BACKLIGHT_ALARM_MS    = 1000;  // 고장, 에러, 비상정지: 1초 켜짐, 1초 꺼짐
// 상태 LED (스펙 7절, 2026-11-26): 부팅 중 계속 켜짐, 정상은 1초마다 0.1초, 에러는 0.2초 켜짐/0.2초 꺼짐
const uint32_t STATUS_LED_PERIOD_MS  = 1000;
const uint32_t STATUS_LED_ON_MS      = 100;
const uint32_t STATUS_LED_FAST_MS    = 200;
const uint32_t MENU_TIMEOUT_MS       = 120000; // 설정 메뉴 자동 나가기
const uint32_t ENC_VALID_WINDOW_MS   = 500;   // 같은 방향 칸 사이가 이보다 길면 빨리 돌리기로 보지 않음
const uint32_t ENC_FAST_MS           = 80;    // 칸 사이가 이보다 짧으면 위치 5씩 (임시)
const uint32_t ENC_FASTER_MS         = 40;    // 이보다 짧으면 10씩 (임시)
const uint8_t  ENC_EDGES_PER_DETENT  = 4;     // PEC16-4220F-S0024: 한 칸에 4번 바뀜
const int8_t   ENC_DIRECTION         = -1;    // 시계 방향이 +가 되게. 반대로 돌면 1로 바꾼다 (S1/S2 모듈로 맞춤, PEC16 오면 다시 확인)
const uint32_t LCD_REINIT_MS         = 60000; // 화면을 주기적으로 다시 초기화

// ============================================================
//  온도 센서
// ============================================================
const uint32_t TEMP_DETECT_MS        = 2000;
const int32_t  TEMP_SENSE_OHM        = 120;   // 4mA 0.48V, 20mA 2.4V
const int32_t  TEMP_PRESENT_UA       = 2000;  // 2mA 이상이면 "있음" (임시)
const int32_t  TEMP_OVER_UA          = 21000; // 21mA를 넘으면 이상 (임시)
const uint32_t TEMP_LOSS_MS          = 1000;  // 끊김이 이 시간 이어지면 끊김으로 봄
const uint32_t TEMP_LOG_MS           = 10000; // 온도 기록 간격
const uint16_t TEMP_LOG_SIZE         = 180;   // 기울기 구간 최대 30분 / 10초
// 온도 흐름과 반응 시간 (스펙 9절, 2026-11-28, 모두 임시)
const int16_t  TEMP_TREND_SLOPE      = 5;     // 기울기가 분당 0.05도 이상이면 오름/내림으로 본다
const uint32_t TEMP_TREND_HOLD_MS    = 60000; // 그 방향이 1분 이어져야 흐름이 바뀐 것으로 본다
const uint32_t TEMP_RESP_MAX_MS      = 900000;   // 창을 움직이고 15분 안에 반응이 없으면 그 측정은 버림
const uint8_t  TEMP_RESP_KEEP        = 3;        // 최근 측정 몇 개로 반응 시간을 정하나
const uint32_t TEMP_RESP_EXPIRE_MS   = 7200000;  // 2시간 지난 측정은 버림 (그날 그때의 바람을 따라가게)
const uint8_t  TEMP_PERIOD_RATE_X10  = 12;       // (꺼 둠) 판단 주기 = 반응 시간 × 1.2
const uint16_t TEMP_PERIOD_MIN_S     = 30;       // (꺼 둠) 판단 주기를 이보다 짧게 줄이지 않음
const bool     TEMP_PERIOD_ADAPT     = false;    // 반응 시간으로 주기 줄이기: 모형에서 나빠서 끔 (2026-11-28)
// 효과의 세기로 한 단계 크기 정하기 (2026-11-28, 시험)
const int16_t  TEMP_EFFECT_SLOPE     = 5;        // 움직인 뒤 기울기가 노린 쪽으로 분당 0.05도 이상 바뀌면 효과가 난 것
const int16_t  TEMP_EFFECT_STABLE    = 2;        // 한 주기 동안 기울기가 이보다 덜 바뀌면 효과가 다 나타난 것
const uint32_t TEMP_EFFECT_MIN_MS    = 60000;    // 움직이고 적어도 1분은 지나야 효과를 잰다
const uint32_t TEMP_EFFECT_WAIT_MS   = 300000;   // 5분 안에 효과가 다 나오지 않으면 더 기다리지 않는다 (2026-12-02, 10분에서)
// 효과가 오는 방향 보기 (2026-12-02, 시험): 한 번 움직인 효과는 3분이면 끝난다(사용자 관찰).
// 3분 뒤에도 기울기가 노린 쪽으로 꺾이고 있지 않으면 5분을 다 기다리지 않고 다시 판단한다
const uint32_t TEMP_EFFECT_CHECK_MS  = 180000;   // 움직이고 이만큼 지나면 꺾이는 방향을 본다
const uint32_t TEMP_EFFECT_CMP_MS    = 120000;   // 지금 기울기를 이만큼 전 기울기와 비교
const int16_t  TEMP_EFFECT_TURN      = 2;        // 비교 동안 노린 쪽으로 분당 0.02도 이상 꺾였으면 효과가 오는 중
// 기울기가 급하면 빨리 판단한다 (2026-12-02, 시험): 기울기 크기가 LO에서 HI로 갈수록
// 판단 주기는 설정값에서 FAST_PERIOD로, 방향 보기 시작은 CHECK에서 FAST_CHECK로 직선으로 줄인다
const int16_t  TEMP_FAST_SLOPE_LO    = 10;       // 분당 0.1도까지는 그대로
const int16_t  TEMP_FAST_SLOPE_HI    = 30;       // 분당 0.3도부터 가장 빠르게
const uint32_t TEMP_FAST_PERIOD_MS   = 30000;    // 가장 짧은 판단 주기 (설정값이 더 짧으면 설정값)
const uint32_t TEMP_FAST_CHECK_MS    = 120000;   // 가장 이른 방향 보기 시작
const uint16_t TEMP_HORIZON_MIN      = 10;       // 이 시간 안에 설정 온도로 돌아오는 흐름을 목표로 한다
const uint8_t  TEMP_GAIN_KEEP        = 3;        // 최근 측정 몇 개로 효과의 세기를 정하나 (가운데값)

// ============================================================
//  워치독, 에러 저장
// ============================================================
const uint32_t WATCHDOG_TIMEOUT_S    = 2;     // (임시)
const uint8_t  ERROR_LOG_SIZE        = 16;
