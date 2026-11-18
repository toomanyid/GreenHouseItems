#pragma once

// ============================================================
//  상수와 실물로 맞춰야 하는 값
//  "실물 확인" 표시가 있는 값은 부품 시험으로 구해서 고친다 (README 참고).
// ============================================================

#define DRAINMETER_VERSION "0.9-dev"

// ---- 로드셀 ----
// 저울 값 1g당 HX711 읽음값. 보정 명령(c1, c2)으로 구한 값은 보드에 저장되고(io_Calib),
// 이 값은 저장값이 없을 때만 쓴다.
const float SCALE1_COUNTS_PER_G = 1.0f;
const float SCALE2_COUNTS_PER_G = 1.0f;
// HX711이 깨어난 뒤 값이 안정될 때까지 버리는 시간 (10회/초 설정 기준 약 400ms)
const uint32_t HX_SETTLE_MS = 450;
// 두 HX711이 준비되기를 기다리는 최대 시간
const uint32_t HX_READY_TIMEOUT_MS = 500;
// 온도 보상 시험값: 영점 잡을 때보다 1°C 올라가면 영점이 이만큼(g) 올라간다고 보고 뺀다.
// 50kg × 4 세트, 1라인에서 잰 값 (2026-11-18, 1°C에 30g대). test_live에서만 쓴다. [실물 확인]
const float TEMP_COMP_G_PER_C = 35.0f;

// ---- RTC ----
const uint8_t I2C_ADDR_DS3231  = 0x68;
const uint8_t I2C_ADDR_PCF8574 = 0x20;   // 1.0에서 추가 예정

// ---- 전자잉크 ----
// 패널 종류. 화면이 깨지거나 아무것도 안 나오면 README "전자잉크 패널 종류" 표를 보고 바꾼다. [실물 확인]
#define EPD_DRIVER GxEPD2_290_T94_V2
// 0°C 아래에서는 갱신하지 않는다 (패널 사용 온도 밖)
const int EPD_MIN_TEMP_C = 0;
