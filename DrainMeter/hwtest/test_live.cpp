// ============================================================
//  부품 시험: 저울 + 전자잉크 (지금 무게를 화면에 보이기)
//  pio run -e test_live -t upload, 그다음 pio device monitor
//
//  1초마다 두 저울의 무게(kg)와 RTC 시각, 칩 온도를 화면에 부분 갱신으로 그린다.
//  시각은 test_rtc의 set 명령으로 맞춘다.
//  부분 갱신을 거듭하면 그대로 있는 글자가 조금씩 옅어진다 (이 패널의 부분 갱신 방식).
//  그래서 60번(1분)마다 한 번은 전체 갱신해 진하게 되돌린다.
//  시리얼 명령 (끝에 엔터):
//    t          두 저울 영점 맞추기 (아무것도 안 올린 상태에서)
//    c1 1000    1라인 저울에 1000g을 올려 놓고 보정
//    c2 1000    2라인 저울 보정
//    f 60       부분 갱신 몇 번마다 전체 갱신할지 (1이면 늘 전체 갱신)
//    i 5000     갱신 간격 (ms)
//    p          갱신 뒤 패널 전원 끄기 / 켜 두기 바꾸기 (처음은 켜 두기)
//    x          저장된 영점과 보정값 지우기
//    k 35       온도 보상 기울기 (1°C에 몇 g). k 0이면 보상하지 않는다
//  영점과 보정값은 보드에 저장돼 전원을 꺼도 남는다 (io_Calib).
//  저장된 영점이 있으면 켤 때 영점을 다시 잡지 않는다. 없으면 켤 때 잡아서 저장한다.
//
//  온도 보상 (시험, 1라인만):
//  영점을 잡을 때 RTC 칩 온도도 같이 저장한다. 읽을 때마다
//  (지금 온도 - 영점 때 온도) × 기울기 만큼 빼서 보인다. 보상 안 한 값도 그 아래 작게 보인다.
//  RTC 칩 온도는 64초마다 새로 재고 0.25°C 단위다. 보드 온도라 로드셀 온도와 다를 수 있다.
//
//  하루 기록 (2라인 칸, 2라인 저울이 없을 때 쓰는 시험 화면):
//  10분마다 1라인의 보상 전·후 무게(g)와 칩 온도 평균을 한 칸씩 쌓아 최근 24시간을 그린다.
//  실선은 보상 후, 점은 보상 전. 위에 가장 작은 값~가장 큰 값과 그래프 위아래 끝(+-g)을 적는다.
//  기록은 10분마다 보드에 저장해서, 다시 켜져도 이어서 쌓는다 (빈 동안은 건너뛴다).
//    d          기록을 시리얼로 찍기 (시각, 온도, 보상 전, 보상 후)
//    r          기록 지우기
//  영점(t)을 다시 잡으면 기준이 바뀌므로 기록도 지운다.
// ============================================================
#include <Arduino.h>
#include <Preferences.h>
#include <SPI.h>
#include <Wire.h>
#include <RTClib.h>
#include <GxEPD2_BW.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "pins.h"
#include "config.h"
#include "dev_Scale.h"
#include "io_Calib.h"

static uint32_t updateMs = 1000;            // 화면 갱신 간격 (i 명령으로 바꾼다)
static bool powerOffAfter = false;          // 갱신 뒤 패널 전원을 끌지 (p 명령으로 바꾼다)
static uint16_t fullEvery = 60;             // 이만큼 갱신하면 한 번은 전체 갱신 (f 명령으로 바꾼다)

static GxEPD2_BW<EPD_DRIVER, EPD_DRIVER::HEIGHT> display(
    EPD_DRIVER(PIN_EPD_CS, PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY));
static U8G2_FOR_ADAFRUIT_GFX u8g2Fonts;

static RTC_DS3231 rtc;
static bool rtcOk = false;

static ScaleCalib cal;
static uint32_t updates = 0;

// ---- 온도 보상 (시험) ----
static const char* TC_NS = "tcomp";        // NVS 이름 공간 (보정값과 따로 둔다)
static float tcSlope = TEMP_COMP_G_PER_C;  // 1°C에 몇 g (k 명령으로 바꾼다)
static float tcBaseC = NAN;                // 영점 잡을 때 칩 온도. 모르면 NAN

static float chipTempC() {
    return rtcOk ? rtc.getTemperature() : NAN;
}

static void tcLoad() {
    Preferences p;
    p.begin(TC_NS, false);
    if (p.isKey("base")) tcBaseC = p.getFloat("base", NAN);
    if (p.isKey("slope")) tcSlope = p.getFloat("slope", TEMP_COMP_G_PER_C);
    p.end();
}

static void tcSave() {
    Preferences p;
    p.begin(TC_NS, false);
    if (!isnan(tcBaseC)) p.putFloat("base", tcBaseC);
    p.putFloat("slope", tcSlope);
    p.end();
}

// 지금 온도에서 뺄 무게(g). 온도를 모르면 0
static float tcOffsetG(float nowC) {
    if (isnan(nowC) || isnan(tcBaseC)) return 0;
    return (nowC - tcBaseC) * tcSlope;
}

// ---- 하루 기록 (시험) ----
static const uint32_t REC_SLOT_MS = 10UL * 60 * 1000;   // 한 칸 10분
static const uint16_t REC_N = 144;                       // 144칸 = 24시간, 화면 너비 144점
struct RecSlot {
    uint32_t time;     // 칸이 끝난 RTC 시각 (모르면 0)
    int16_t tempC100;  // 칩 온도 × 100
    int16_t rawG;      // 보상 전 g
    int16_t compG;     // 보상 후 g
};
static RecSlot rec[REC_N];
static uint16_t recCount = 0;
// 지금 쌓는 칸의 합
static double accRaw = 0, accComp = 0, accTemp = 0;
static uint32_t accN = 0;
static uint32_t slotStartMs = 0;

static void recSave() {
    Preferences p;
    p.begin(TC_NS, false);
    p.putBytes("rec", rec, sizeof(RecSlot) * recCount);
    p.putUShort("recn", recCount);
    p.end();
}

static void recLoad() {
    Preferences p;
    p.begin(TC_NS, false);
    if (p.isKey("recn")) {
        uint16_t n = p.getUShort("recn", 0);
        if (n > REC_N) n = REC_N;
        if (n > 0 && p.getBytes("rec", rec, sizeof(RecSlot) * n) == sizeof(RecSlot) * n) recCount = n;
    }
    p.end();
}

static void recClear() {
    recCount = 0;
    accRaw = accComp = accTemp = 0;
    accN = 0;
    slotStartMs = millis();
    recSave();
}

// 한 번 읽을 때마다 부른다. 10분이 차면 평균을 한 칸으로 쌓는다.
static void recAdd(float rawG, float compG, float nowC) {
    if (!isnan(nowC)) {
        accRaw += rawG;
        accComp += compG;
        accTemp += nowC;
        accN++;
    }
    if (millis() - slotStartMs < REC_SLOT_MS) return;
    slotStartMs = millis();
    if (accN == 0) return;
    if (recCount == REC_N) {
        memmove(rec, rec + 1, sizeof(RecSlot) * (REC_N - 1));
        recCount--;
    }
    RecSlot& r = rec[recCount++];
    r.time = (rtcOk && !rtc.lostPower()) ? rtc.now().unixtime() : 0;
    r.tempC100 = (int16_t)lroundf(accTemp / accN * 100);
    r.rawG = (int16_t)constrain(lround(accRaw / accN), -32000L, 32000L);
    r.compG = (int16_t)constrain(lround(accComp / accN), -32000L, 32000L);
    accRaw = accComp = accTemp = 0;
    accN = 0;
    recSave();
    Serial.printf("[rec] %u칸째: %.2f°C 보상 전 %dg 보상 후 %dg (저장함)\n", recCount,
                  r.tempC100 / 100.0f, r.rawG, r.compG);
}

static void recDump() {
    Serial.printf("[rec] %u칸, 10분마다. 기울기 1°C에 %.1fg, 영점 온도 %.2f°C\n", recCount, tcSlope, tcBaseC);
    Serial.println("시각,온도,보상전g,보상후g");
    for (uint16_t i = 0; i < recCount; i++) {
        const RecSlot& r = rec[i];
        char t[24] = "?";
        if (r.time) {
            DateTime d(r.time);
            snprintf(t, sizeof(t), "%04d-%02d-%02d %02d:%02d", d.year(), d.month(), d.day(), d.hour(), d.minute());
        }
        Serial.printf("%s,%.2f,%d,%d\n", t, r.tempC100 / 100.0f, r.rawG, r.compG);
    }
}

// ---- 저울 ----

static void tare() {
    ScaleRaw r;
    if (!scaleReadAvg(r, 20)) {
        Serial.println("[tare] 실패: HX711이 응답하지 않음");
        return;
    }
    cal.offset[0] = r.a;
    cal.offset[1] = r.b;
    cal.hasOffset = true;
    calibSaveOffset(cal);
    Serial.printf("[tare] 영점 A=%ld B=%ld (저장함)\n", (long)r.a, (long)r.b);
    tcBaseC = chipTempC();
    tcSave();
    recClear();
    Serial.println("[rec] 영점이 바뀌어 기록을 지웠습니다.");
    if (isnan(tcBaseC)) Serial.println("[tc] RTC가 없어 영점 온도를 모릅니다. 온도 보상을 하지 않습니다.");
    else Serial.printf("[tc] 영점 온도 %.2f°C (저장함)\n", tcBaseC);
}

static void calibrate(uint8_t which, float grams) {
    if (grams <= 0) {
        Serial.println("[cal] 무게를 g으로 적어 주세요. 예: c1 1000");
        return;
    }
    ScaleRaw r;
    if (!scaleReadAvg(r, 20)) {
        Serial.println("[cal] 실패: HX711이 응답하지 않음");
        return;
    }
    uint8_t i = which - 1;
    int32_t net = ((which == 1) ? r.a : r.b) - cal.offset[i];
    float perG = net / grams;
    if (perG > -0.001f && perG < 0.001f) {
        Serial.println("[cal] 실패: 무게를 올렸는데 읽음값이 거의 그대로입니다. 저장하지 않았습니다.");
        return;
    }
    cal.perG[i] = perG;
    cal.hasPerG[i] = true;
    calibSavePerG(cal, i);
    Serial.printf("[cal] %d라인: %.0fg에 %ld → 1g당 %.3f (저장함)\n", which, grams, (long)net, perG);
    if (perG < 0) Serial.println("      값이 음수입니다. 무게는 맞게 나오지만, A+와 A-를 바꿔 연결하면 양수가 됩니다.");
}

static void handleCommand(String line) {
    line.trim();
    if (line.length() == 0) return;
    char c = line.charAt(0);
    if (c == 't') {
        tare();
    } else if (c == 'c' && line.length() >= 2) {
        uint8_t which = line.charAt(1) - '0';
        float grams = line.substring(2).toFloat();
        if (which == 1 || which == 2) calibrate(which, grams);
        else Serial.println("[cal] c1 또는 c2로 적어 주세요");
    } else if (c == 'f') {
        int n = line.substring(1).toInt();
        if (n >= 1) {
            fullEvery = n;
            Serial.printf("[epd] %d번마다 전체 갱신\n", n);
        } else {
            Serial.println("[epd] 1 이상으로 적어 주세요. 예: f 12");
        }
    } else if (c == 'i') {
        int ms = line.substring(1).toInt();
        if (ms >= 500) {
            updateMs = ms;
            Serial.printf("[epd] %dms마다 갱신\n", ms);
        } else {
            Serial.println("[epd] 500 이상으로 적어 주세요. 예: i 5000");
        }
    } else if (c == 'p') {
        powerOffAfter = !powerOffAfter;
        Serial.printf("[epd] 갱신 뒤 패널 전원: %s\n", powerOffAfter ? "끄기" : "켜 두기");
    } else if (c == 'k') {
        String v = line.substring(1);
        v.trim();
        if (v.length() > 0) {
            tcSlope = v.toFloat();
            tcSave();
        }
        Serial.printf("[tc] 기울기 1°C에 %.1fg%s, 영점 온도 %.2f°C\n", tcSlope,
                      tcSlope == 0 ? " (보상 안 함)" : "", tcBaseC);
    } else if (c == 'd') {
        recDump();
    } else if (c == 'r') {
        recClear();
        Serial.println("[rec] 기록을 지웠습니다.");
    } else if (c == 'x') {
        calibClear();
        calibLoad(cal);
        Serial.println("[cal] 저장값을 지웠습니다. 영점은 t, 보정은 c1/c2로 다시 하세요.");
    } else {
        Serial.println("명령: t(영점), c1 <g>, c2 <g>(보정), x(저장값 지우기), k <g>(1°C당 온도 보상), d(기록 찍기), r(기록 지우기), f <n>(전체 갱신 간격), i <ms>(갱신 간격), p(패널 전원)");
    }
}

// ---- 화면 ----

static void setText(const uint8_t* font) {
    u8g2Fonts.setFont(font);
    u8g2Fonts.setFontMode(1);
    u8g2Fonts.setForegroundColor(GxEPD_BLACK);
    u8g2Fonts.setBackgroundColor(GxEPD_WHITE);
}

static void textAt(int16_t x, int16_t y, const char* s) {
    u8g2Fonts.setCursor(x, y);
    u8g2Fonts.print(s);
}

// 한 라인 칸: 이름, 큰 숫자(kg), 아래에 보정 여부 (note가 있으면 그것)
static void drawLine(int16_t x, const char* name, bool ok, float kg, bool calibrated,
                     const char* note = nullptr) {
    setText(u8g2_font_unifont_t_korean2);
    textAt(x, 16, name);

    char buf[16];
    if (!ok) {
        snprintf(buf, sizeof(buf), "--");
    } else if (kg > 999.999f || kg < -99.999f) {
        snprintf(buf, sizeof(buf), "넘침");   // 보정 전이면 숫자가 너무 커서 칸을 넘는다
    } else {
        snprintf(buf, sizeof(buf), "%.3f", kg);
    }
    if (ok && strcmp(buf, "넘침") != 0) {
        // 칸 너비(144) 안에 숫자와 "kg"가 들어가지 않으면 작은 글꼴로 바꾼다
        setText(u8g2_font_logisoso32_tn);
        int16_t w = u8g2Fonts.getUTF8Width(buf);
        if (w + 4 + 16 > 142) {
            setText(u8g2_font_logisoso24_tn);
            w = u8g2Fonts.getUTF8Width(buf);
        }
        textAt(x, 68, buf);
        setText(u8g2_font_unifont_t_korean2);
        textAt(x + w + 4, 68, "kg");
    } else {
        setText(u8g2_font_unifont_t_korean2);
        textAt(x, 60, ok ? buf : "응답 없음");
    }

    setText(u8g2_font_unifont_t_korean2);
    if (!calibrated) textAt(x, 90, "보정 전");
    else if (note) textAt(x, 90, note);
}

// 2라인 칸에 하루 기록: 위 세 줄은 범위, 아래는 그래프 (실선 보상 후, 점 보상 전)
static void drawRecord(int16_t x) {
    setText(u8g2_font_unifont_t_korean2);
    if (recCount == 0) {
        textAt(x, 16, "하루 기록");
        textAt(x, 40, "10분마다 한 칸");
        textAt(x, 60, "아직 없음");
        return;
    }
    int lr = rec[0].rawG, hr = lr, lc = rec[0].compG, hc = lc, lt = rec[0].tempC100, ht = lt;
    for (uint16_t i = 1; i < recCount; i++) {
        lr = min<int>(lr, rec[i].rawG);   hr = max<int>(hr, rec[i].rawG);
        lc = min<int>(lc, rec[i].compG);  hc = max<int>(hc, rec[i].compG);
        lt = min<int>(lt, rec[i].tempC100); ht = max<int>(ht, rec[i].tempC100);
    }
    int span = max(max(abs(lr), abs(hr)), max(abs(lc), abs(hc)));
    span = max(20, (span + 9) / 10 * 10);   // 10g 단위로 올리고, 적어도 ±20g

    char buf[32];
    snprintf(buf, sizeof(buf), "보상 전 %+d~%+d", lr, hr);
    textAt(x, 14, buf);
    snprintf(buf, sizeof(buf), "보상 후 %+d~%+d", lc, hc);
    textAt(x, 30, buf);
    snprintf(buf, sizeof(buf), "%.1f~%.1f도 +-%d", lt / 100.0f, ht / 100.0f, span);
    textAt(x, 46, buf);

    const int16_t top = 50, bottom = 97;
    const int16_t mid = (top + bottom) / 2, half = (bottom - top) / 2;
    for (int16_t px = x; px < x + REC_N; px += 4) display.drawPixel(px, mid, GxEPD_BLACK);   // 0g 점선
    auto yOf = [&](int g) { return (int16_t)(mid - (long)g * half / span); };
    for (uint16_t i = 0; i < recCount; i++) {
        int16_t px = x + (REC_N - recCount) + i;   // 가장 최근이 오른쪽 끝
        display.drawPixel(px, yOf(rec[i].rawG), GxEPD_BLACK);
        if (i > 0) display.drawLine(px - 1, yOf(rec[i - 1].compG), px, yOf(rec[i].compG), GxEPD_BLACK);
        else display.drawPixel(px, yOf(rec[i].compG), GxEPD_BLACK);
    }
}

static void drawScreen(bool ok, float kgA, float kgB, float rawKgA, float nowC, float compG) {
    char note[24];
    snprintf(note, sizeof(note), "보상 전 %.3f", rawKgA);
    display.fillScreen(GxEPD_WHITE);
    drawLine(4, "1라인", ok, kgA, cal.hasPerG[0], ok ? note : nullptr);
    drawRecord(152);   // 2라인 저울이 없어서 그 칸에 하루 기록을 보인다
    display.drawFastVLine(148, 0, 98, GxEPD_BLACK);
    display.drawFastHLine(0, 102, display.width(), GxEPD_BLACK);

    setText(u8g2_font_unifont_t_korean2);
    char buf[40];
    // 아래 줄 왼쪽: 시각
    if (!rtcOk) {
        snprintf(buf, sizeof(buf), "시계 없음");
    } else if (rtc.lostPower()) {
        snprintf(buf, sizeof(buf), "시각 안 맞춤");
    } else {
        DateTime now = rtc.now();
        snprintf(buf, sizeof(buf), "%02d-%02d %02d:%02d:%02d", now.month(), now.day(),
                 now.hour(), now.minute(), now.second());
    }
    textAt(4, 122, buf);

    // 아래 줄 오른쪽: 칩 온도와 뺀 무게 (갱신 횟수는 시리얼에 찍는다)
    if (isnan(nowC)) snprintf(buf, sizeof(buf), "온도 없음");
    else snprintf(buf, sizeof(buf), "%.2f도 보상 %+.0fg", nowC, -compG);
    textAt(display.width() - 4 - u8g2Fonts.getUTF8Width(buf), 122, buf);
}

static void showWeights() {
    ScaleRaw r;
    bool ok = scaleReadAvg(r, 3);   // 10회/초라 3번에 약 0.3초. 1초 안에 화면까지 그리려고 줄였다
    float rawKgA = ok ? (r.a - cal.offset[0]) / cal.perG[0] / 1000.0f : 0;
    float kgB = ok ? (r.b - cal.offset[1]) / cal.perG[1] / 1000.0f : 0;
    float nowC = chipTempC();
    float compG = tcOffsetG(nowC);
    float kgA = rawKgA - compG / 1000.0f;
    updates++;
    if (ok) recAdd(rawKgA * 1000.0f, kgA * 1000.0f, nowC);

    if (ok) {
        Serial.printf("[%lu] 1라인 %.3fkg (보상 전 %.3f, raw %ld) | 2라인 %.3fkg (raw %ld) | %.2f°C 기준 %.2f°C 뺀 값 %.0fg\n",
                      (unsigned long)updates, kgA, rawKgA, (long)r.a, kgB, (long)r.b,
                      nowC, tcBaseC, compG);
    } else {
        Serial.printf("[%lu] 저울 응답 없음  DOUT1=%d DOUT2=%d\n", (unsigned long)updates,
                      digitalRead(PIN_HX1_DOUT), digitalRead(PIN_HX2_DOUT));
    }

    static uint32_t sinceFull = 0;
    bool full = (updates == 1) || (++sinceFull >= fullEvery);   // 처음과 그 뒤 fullEvery번마다
    if (full) sinceFull = 0;
    uint32_t t0 = millis();
    if (full) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    display.firstPage();
    do {
        drawScreen(ok, kgA, kgB, rawKgA, nowC, compG);
    } while (display.nextPage());
    if (powerOffAfter) display.powerOff();   // 끄면 다음 갱신 때 다시 켜느라 0.1초쯤 더 걸린다
    Serial.printf("      %s 갱신 %lums\n", full ? "전체" : "부분", (unsigned long)(millis() - t0));
}

void setup() {
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0);   // 시리얼 모니터를 안 열어도 기다리지 않게 (안 그러면 한 줄에 0.1초씩 멈춘다)
    delay(1500);
    Serial.printf("\n[test_live] %s\n", DRAINMETER_VERSION);
    Serial.println("명령: t(영점), c1 <g>, c2 <g>(보정), x(저장값 지우기), k <g>(1°C당 온도 보상), d(기록 찍기), r(기록 지우기), f <n>(전체 갱신 간격), i <ms>(갱신 간격), p(패널 전원)");

    // 읽기선(MISO)은 쓰지 않는다. D9는 BUSY로 쓴다.
    SPI.begin(PIN_EPD_SCK, -1, PIN_EPD_DIN, -1);
    display.init(115200, true, 2, false);
    display.setRotation(1);   // 가로로 놓고 쓴다 (296x128)
    u8g2Fonts.begin(display);

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    rtcOk = rtc.begin(&Wire);
    if (rtcOk) {
        rtc.disable32K();
        rtc.writeSqwPinMode(DS3231_OFF);
        if (rtc.lostPower()) Serial.println("[rtc] 시각이 지워져 있습니다. test_rtc의 set 명령으로 맞춰 주세요.");
    } else {
        Serial.println("[rtc] DS3231을 찾지 못했습니다. 화면에 시각 없이 보입니다.");
    }

    calibLoad(cal);
    Serial.printf("[cal] 저장된 영점: %s  A=%ld B=%ld\n", cal.hasOffset ? "있음" : "없음",
                  (long)cal.offset[0], (long)cal.offset[1]);
    for (uint8_t i = 0; i < 2; i++) {
        Serial.printf("[cal] %d라인 1g당 %.3f (%s)\n", i + 1, cal.perG[i],
                      cal.hasPerG[i] ? "저장값" : "보정 전");
    }

    tcLoad();
    recLoad();
    slotStartMs = millis();
    Serial.printf("[rec] 저장된 기록 %u칸 (d로 찍기)\n", recCount);
    if (isnan(tcBaseC) && cal.hasOffset && rtcOk) {
        // 영점 온도 없이 저장된 영점: 지금 온도를 영점 온도로 삼는다
        tcBaseC = chipTempC();
        tcSave();
        Serial.printf("[tc] 영점 온도가 없어 지금 온도 %.2f°C로 삼습니다. 정확히 하려면 빈 저울에서 t\n", tcBaseC);
    }
    Serial.printf("[tc] 온도 보상: 1°C에 %.1fg, 영점 온도 %.2f°C (1라인만)\n", tcSlope, tcBaseC);

    scaleBegin();
    scaleWake();
    if (!cal.hasOffset) tare();
    showWeights();
}

void loop() {
    if (Serial.available()) {
        handleCommand(Serial.readStringUntil('\n'));
    }
    static uint32_t last = millis();
    if (millis() - last >= updateMs) {
        last = millis();
        showWeights();
    }
    delay(10);
}
