#pragma once
#include <stdint.h>

// ============================================================
//  1층: 1602 LCD (HD44780 + PCF8574 I2C 백팩, 주소 0x27 또는 0x3F).
//  2004 LCD는 백팩의 A0 패드를 이어 주소를 0x26으로 바꿔 구분한다.
//  2004에는 1602와 같은 16x2 글자를 20x4 가운데(2~3번째 줄, 2~17칸)에 그대로 놓는다.
//  나머지 칸은 비운다 (2026-12-06 사용자 결정. 그 전의 넓혀 그리기는 취소).
//  화면 태스크는 setLine()으로 그림자 버퍼에 쓰고, flush()가 바뀐 글자만 보낸다.
//  통신이 실패해도 제어에는 영향이 없다. 주기적으로 다시 초기화한다.
//  사용자 글자 8개(CGRAM)는 setGlyph()로 넣고, 글자 코드 8~15로 쓴다(0은 줄 끝이라 피함).
//  0xFF는 꽉 찬 글자다.
//  임시: LCD가 없고 I2C OLED(SSD1306/SH1106 128x64, 0x3C/0x3D)가 있으면
//  같은 16x2 글자를 OLED에 8x16 글꼴로 그린다. 사용자 글자도 키워서 그린다. 시험용 대체 화면이다.
// ============================================================
class Lcd {
public:
    static const uint8_t COLS = 16;
    static const uint8_t ROWS = 2;
    static const uint8_t GLYPHS = 8;
    static const uint8_t GLYPH_CODE = 8;           // 사용자 글자 0번의 글자 코드

    bool begin(uint8_t sda, uint8_t scl);
    static const uint8_t COLS_2004 = 20;
    static const uint8_t ROWS_2004 = 4;
    static const uint8_t ROW_2004 = 1;             // 2004에서 16x2를 놓는 첫 줄과 첫 칸
    static const uint8_t COL_2004 = 2;
    // 16글자보다 짧으면 빈칸으로 채움
    void setLine(uint8_t row, const char* text);
    void setGlyph(uint8_t slot, const uint8_t rows[8]);   // 사용자 글자 (5x8, 줄마다 아래 5비트). 바뀐 것만 보냄
    void flush();                                   // 바뀐 글자만 보냄
    void setBacklight(bool on);
    // 다시 초기화하고 전부 다시 씀. clear가 거짓이면 화면을 지우지 않고 덮어쓴다
    // (주기 초기화: 잡음으로 4비트 모드가 어긋났을 때를 되살리되 화면이 비지 않게, 2026-11-28)
    void reinit(bool clear = true);
    uint32_t fails() const { return _fails; }        // 켠 뒤 통신 실패 횟수
    bool ok() const { return _ok; }
    bool isOled() const { return _oled; }
    const char* kind() const;                       // "LCD1602", "LCD2004", "OLED"
    uint8_t addr() const { return _addr; }

private:
    void write4(uint8_t nibble, bool rs);
    void send(uint8_t value, bool rs);
    void command(uint8_t c) { send(c, false); }
    bool expander(uint8_t v);
    bool probe(uint8_t addr);
    bool oledCmd(uint8_t c);
    void oledInit();
    void oledRow(uint8_t row);
    void oledGlyph(uint8_t ch, uint8_t half, uint8_t col[8]) const;
    void writeGlyphs();
    bool is2004() const { return !_oled && _addr == 0x26; }
    char cell(uint8_t row, uint8_t col) const;      // 2004 화면의 한 칸 (20x4)

    bool    _oled = false;

    uint8_t _addr = 0;
    bool    _ok = false;
    bool    _bl = true;
    char    _want[ROWS][COLS];
    char    _shown[ROWS_2004][COLS_2004];   // LCD에 보낸 글자 (1602는 16x2만 씀, OLED도 16x2)
    uint8_t _glyph[GLYPHS][8] = {};
    uint8_t _glyphDirty = 0;        // 비트마다 보낼 사용자 글자
    bool    _txErr = false;
    uint32_t _fails = 0;
};
