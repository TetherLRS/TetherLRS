//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// ESP32: the way to the display, see common/hal/display_bus.h
//*******************************************************
// DEVICE_HAS_I2C_DISPLAY, .._ROT180: an SSD1306 on I2C
// DEVICE_HAS_SPI_DISPLAY: an SSD1306 on SPI (ExpressLRS' screen_type 2), the D/C pin tells commands from data
// DEVICE_HAS_TFT_DISPLAY: an ST7735 of 160 x 80 (screen_type 4), set up as ExpressLRS does it (IPS, BGR, landscape, 26/1
//   offsets), with the picture in its middle
// A task on core 0 sends, the radio's core does not wait for it. On SPI the display has the HSPI controller, the radio VSPI.
// The hal defines I2C_SDA_IO, I2C_SCL_IO, I2C_CLOCKSPEED; or DISP_SPI_SCK_IO, DISP_SPI_MOSI_IO, DISP_DC_IO, and
// DISP_CS_IO, DISP_RST_IO, DISP_BL_IO if wired.
#ifndef ESPLIB_DISPLAY_H
#define ESPLIB_DISPLAY_H
#pragma once


#include "esp-peripherals.h"

#if defined DEVICE_HAS_SPI_DISPLAY || defined DEVICE_HAS_TFT_DISPLAY
  #define DISPLAY_ON_SPI
  #include <SPI.h>
  #ifdef DEVICE_HAS_TFT_DISPLAY
    #define DISPLAY_SPI_HZ  20000000L // ST7735 up to 27 MHz, HSPI through the GPIO matrix to some 26
  #else
    #define DISPLAY_SPI_HZ  8000000L
  #endif
#else
  #include <Wire.h>
#endif


class tDisplayBus
{
  public:
    bool Init(void) // false: no display there
    {
        if (task_handle) { // the radio starts anew: what is under way goes out first
            for (uint8_t i = 0; i < 100 && !Ready(); i++) delay(1);
            if (!Ready()) return false;
        }

        rows = 0;
        if (!task_handle) port_init();
        failed = !setup(); // it may still come
        if (!task_handle) xTaskCreatePinnedToCore(task, "DISP", 2048, this, 1, &task_handle, 0); // core 0, priority 1
        return (task_handle != nullptr);
    }

    // the picture has to stay as it is until all is out
    void Send(const uint8_t* _picture, uint8_t _rows)
    {
        picture = _picture;
        rows = _rows;
        xTaskNotifyGive(task_handle);
    }

    bool Ready(void) { return !rows; }
    bool Failed(void) { return failed; } // the last one did not arrive
    void Do(void) {}

  private:
    static void task(void* me)
    {
        while (true) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            ((tDisplayBus*)me)->send();
        }
    }

    void send(void)
    {
        bool ok = !failed || setup(); // when it answers again it may have lost its settings
        for (uint8_t row = 0; row < DISPLAY_ROWS && ok; row++) {
            if (rows & (1 << row)) ok = send_row(row, picture + row * DISPLAY_ROW_LEN);
        }
        failed = !ok;
        rows = 0;
    }

#ifndef DISPLAY_ON_SPI

    void port_init(void)
    {
        Wire.begin(I2C_SDA_IO, I2C_SCL_IO, I2C_CLOCKSPEED);
        Wire.setBufferSize(DISPLAY_ROW_LEN + 2);
        Wire.setTimeout(2);
    }

    bool setup(void) { return put(SSD1306_CMD, ssd1306_init, sizeof(ssd1306_init)); }

    bool put(uint8_t what, const uint8_t* buf, uint16_t len)
    {
        Wire.beginTransmission(SSD1306_ADR);
        Wire.write(what);
        Wire.write(buf, len);
        return (Wire.endTransmission(true) == 0);
    }

#else

    SPIClass spi{HSPI};

    bool put(uint8_t what, const uint8_t* buf, uint16_t len)
    {
        spi.beginTransaction(SPISettings(DISPLAY_SPI_HZ, MSBFIRST, SPI_MODE0));
  #ifdef DISP_CS_IO
        gpio_low(DISP_CS_IO);
  #endif
        if (what == SSD1306_CMD) { gpio_low(DISP_DC_IO); } else { gpio_high(DISP_DC_IO); }
        spi.writeBytes(buf, len);
  #ifdef DISP_CS_IO
        gpio_high(DISP_CS_IO);
  #endif
        spi.endTransaction();
        return true;
    }

    void port_init(void)
    {
        gpio_init(DISP_DC_IO, IO_MODE_OUTPUT_PP_HIGH);
  #ifdef DISP_CS_IO
        gpio_init(DISP_CS_IO, IO_MODE_OUTPUT_PP_HIGH);
  #endif
        spi.begin(DISP_SPI_SCK_IO, -1, DISP_SPI_MOSI_IO, -1);

  #ifdef DISP_RST_IO
        gpio_init(DISP_RST_IO, IO_MODE_OUTPUT_PP_HIGH);
        delay(10);
        gpio_low(DISP_RST_IO);
        delay(50);
        gpio_high(DISP_RST_IO);
        delay(50);
  #endif
  #ifdef DISP_BL_IO
        gpio_init(DISP_BL_IO, IO_MODE_OUTPUT_PP_HIGH); // backlight on
  #endif
    }

  #ifndef DEVICE_HAS_TFT_DISPLAY
    bool setup(void) { return put(SSD1306_CMD, ssd1306_init, sizeof(ssd1306_init)); }
  #endif

#endif

#ifndef DEVICE_HAS_TFT_DISPLAY

    bool send_row(uint8_t row, const uint8_t* dots)
    {
        uint8_t cmd[SSD1306_ROW_CMD_LEN];
        ssd1306_row_cmd(cmd, row);
        return put(SSD1306_CMD, cmd, sizeof(cmd)) && put(SSD1306_DATA, dots, DISPLAY_ROW_LEN);
    }

#else

    void tft_cmd(uint8_t cmd, const uint8_t* data = nullptr, uint16_t len = 0)
    {
        put(SSD1306_CMD, &cmd, 1);
        if (len) put(SSD1306_DATA, data, len);
    }

    void tft_window(uint8_t x0, uint8_t y0, uint8_t w, uint8_t h) // what comes next goes there
    {
        x0 += 1; // where the panel begins in the controller's memory
        y0 += 26;
        uint8_t win[4] = { 0, x0, 0, (uint8_t)(x0 + w - 1) };
        tft_cmd(0x2A, win, 4); // CASET
        win[1] = y0;
        win[3] = y0 + h - 1;
        tft_cmd(0x2B, win, 4); // RASET
        tft_cmd(0x2C); // RAMWR
    }

    bool setup(void)
    {
  #ifndef DISP_RST_IO
        tft_cmd(0x01); // SWRESET
        delay(50);
  #endif
        tft_cmd(0x11); // SLPOUT
        delay(120);
        static const uint8_t colmod = 0x05; // 16 bit colour
        tft_cmd(0x3A, &colmod, 1);
        static const uint8_t gamma_p[16] = { 0x09, 0x16, 0x09, 0x20, 0x21, 0x1B, 0x13, 0x19, 0x17, 0x15, 0x1E, 0x2B, 0x04, 0x05, 0x02, 0x0E };
        static const uint8_t gamma_n[16] = { 0x0B, 0x14, 0x08, 0x1E, 0x22, 0x1D, 0x18, 0x1E, 0x1B, 0x1A, 0x24, 0x2B, 0x06, 0x06, 0x02, 0x0F };
        tft_cmd(0xE0, gamma_p, 16);
        tft_cmd(0xE1, gamma_n, 16);
        delay(10);
        tft_cmd(0x13); // NORON
        delay(10);
        tft_cmd(0x29); // DISPON
        static const uint8_t madctl = 0x80 | 0x20 | 0x08; // MY, MV, BGR: landscape
        tft_cmd(0x36, &madctl, 1);
        tft_cmd(0x21); // INVON, it is an IPS panel

        tft_window(0, 0, 160, 80); // all black, the picture covers only the middle
        memset(line, 0, sizeof(line));
        for (uint8_t i = 0; i < 100; i++) put(SSD1306_DATA, line, sizeof(line));
        return true;
    }

    bool send_row(uint8_t row, const uint8_t* dots)
    {
        tft_window((160 - DISPLAY_ROW_LEN) / 2, (80 - 8 * DISPLAY_ROWS) / 2 + 8 * row, DISPLAY_ROW_LEN, 8);
        for (uint8_t bit = 0x01; bit; bit <<= 1) {
            for (uint8_t x = 0; x < DISPLAY_ROW_LEN; x++) line[2 * x] = line[2 * x + 1] = (dots[x] & bit) ? 0xFF : 0x00;
            put(SSD1306_DATA, line, sizeof(line));
        }
        return true;
    }

    uint8_t line[2 * DISPLAY_ROW_LEN]; // in RGB565, white on black

#endif

    TaskHandle_t task_handle = nullptr;
    const uint8_t* picture;
    volatile uint8_t rows; // still to go
    volatile bool failed;
};


#endif // ESPLIB_DISPLAY_H
