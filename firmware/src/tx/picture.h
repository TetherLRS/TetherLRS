//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// A picture of 128 x 64 dots, as the SSD1306 takes it: 8 rows of 128 bytes, a byte is 8 dots, the top one bit 0
//*******************************************************
#ifndef PICTURE_H
#define PICTURE_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include "../common/thirdparty/font6x8.h"
#include "../common/thirdparty/gfxfont.h"
#include "../common/thirdparty/gfxfontFreeMono12pt7b.h"
#include "../common/thirdparty/gfxfontFreeMono9pt7b.h"


#define PICTURE_WIDTH   128
#define PICTURE_HEIGHT  64
#define PICTURE_ROWS    (PICTURE_HEIGHT / 8)


class tPicture
{
  public:
    void Clear(void) { memset(dots, 0, sizeof(dots)); font = nullptr; inverted = false; At(0, 6); }

    //-- text: y is the line the letters stand on
    void At(int16_t _x, int16_t _y) { x = _x; y = _y; }
    void Font(const GFXfont* _font) { font = _font; } // nullptr: the small one
    void Inverted(bool on) { inverted = on; }

    void Put(char c) { if (font) put_large(c); else put_small(c); }
    void Text(const char* s) { while (*s) Put(*s++); }
    void Text(const char* s, uint8_t len_max) { while (*s && len_max--) Put(*s++); }
    void TextAt(int16_t _x, int16_t _y, const char* s) { At(_x, _y); Text(s); }
    void Centred(int16_t _y, const char* s) { TextAt((PICTURE_WIDTH - Width(s)) / 2, _y, s); }
    void Right(int16_t _x, int16_t _y, const char* s) { TextAt(_x - Width(s), _y, s); } // up to there

    int16_t Width(const char* s) const { return strlen(s) * ((font) ? font->glyph[0].xAdvance : 6); } // all are monospaced

    void Number(int32_t n)
    {
        char s[12];
        uint8_t i = sizeof(s) - 1;
        bool minus = (n < 0);
        uint32_t u = (minus) ? -(uint32_t)n : n;
        s[i] = '\0';
        do { s[--i] = '0' + u % 10; u /= 10; } while (u);
        if (minus) s[--i] = '-';
        Text(s + i);
    }

    //-- lines
    void Dot(int16_t dx, int16_t dy, bool on = true)
    {
        if ((uint16_t)dx >= PICTURE_WIDTH || (uint16_t)dy >= PICTURE_HEIGHT) return;
        uint8_t* b = (uint8_t*)dots + (dy / 8) * PICTURE_WIDTH + dx;
        if (on) *b |= (1 << (dy % 8)); else *b &= ~(1 << (dy % 8));
    }
    void LineH(int16_t x0, int16_t y0, int16_t len, bool on = true) { while (len-- > 0) Dot(x0++, y0, on); }
    void LineV(int16_t x0, int16_t y0, int16_t len, bool on = true) { while (len-- > 0) Dot(x0, y0++, on); }
    void Box(int16_t x0, int16_t y0, int16_t w, int16_t h)
    {
        LineH(x0, y0, w);
        LineH(x0, y0 + h - 1, w);
        LineV(x0, y0, h);
        LineV(x0 + w - 1, y0, h);
    }

    //-- for the display
    const uint8_t* Bytes(void) const { return (const uint8_t*)dots; }

    void Turn(void) // upside down
    {
        uint8_t* a = (uint8_t*)dots;
        uint8_t* b = a + sizeof(dots) - 1;
        while (a < b) {
            uint8_t c = mirror(*a);
            *a++ = mirror(*b);
            *b-- = c;
        }
    }

    // whether a row is another than when it was asked last, by a sum of it
    bool RowChanged(uint8_t row)
    {
        uint32_t h = 0x811C9DC5;
        for (uint8_t i = 0; i < PICTURE_WIDTH / 4; i++) h = (h ^ dots[row * PICTURE_WIDTH / 4 + i]) * 0x01000193;
        if (h == sum[row]) return false;
        sum[row] = h;
        return true;
    }

  private:
    void put_small(char c)
    {
        if (c < ' ') return;
        const uint8_t* f = &font6x8[(c - ' ') * 6];
        for (uint8_t i = 0; i < 6; i++) column(x++, y - 6, (inverted) ? (uint8_t)~f[i] : f[i]);
    }

    void column(int16_t cx, int16_t cy, uint8_t c) // of 8 dots, over what is there
    {
        if ((uint16_t)cx >= PICTURE_WIDTH || cy <= -8 || cy >= PICTURE_HEIGHT) return;
        uint8_t* b = (uint8_t*)dots + cx;
        int8_t row = (cy + 8) / 8 - 1;
        uint16_t two = (uint16_t)c << ((cy + 8) % 8);
        if (row >= 0) b[row * PICTURE_WIDTH] |= two;
        if (row + 1 < PICTURE_ROWS) b[(row + 1) * PICTURE_WIDTH] |= two >> 8;
    }

    void put_large(char c)
    {
        if (c < font->first || c > font->last) return;
        const GFXglyph* g = &font->glyph[c - font->first];
        if (inverted) {
            for (int16_t k = 0; k < font->glyph[0].xAdvance; k++) LineV(x + k, y - 12, 16);
        }
        uint16_t at = g->bitmapOffset;
        uint8_t bits = 0;
        for (uint16_t n = 0; n < (uint16_t)g->width * g->height; n++) {
            if (!(n & 7)) bits = font->bitmap[at++];
            if (bits & 0x80) Dot(x + g->xOffset + n % g->width, y + g->yOffset + n / g->width, !inverted);
            bits <<= 1;
        }
        x += g->xAdvance;
    }

    static uint8_t mirror(uint8_t c)
    {
        c = (c >> 4) | (c << 4);
        c = ((c & 0xCC) >> 2) | ((c & 0x33) << 2);
        return ((c & 0xAA) >> 1) | ((c & 0x55) << 1);
    }

    uint32_t dots[PICTURE_WIDTH * PICTURE_ROWS / 4];
    uint32_t sum[PICTURE_ROWS];
    const GFXfont* font;
    int16_t x, y;
    bool inverted;
};


#endif // PICTURE_H
