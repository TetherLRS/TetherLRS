//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The way to a display of 128 x 64 dots
//*******************************************************
// The picture is 8 rows of 128 bytes, a byte is 8 dots, the top one bit 0. It goes a row at a time, each with its address
// before it: only those which changed have to go. No one waits for them: with STM32 they go by DMA, from one to the next
// in Do(); with ESP32 by a task on the other core, see esp-display.h.
#ifndef DISPLAY_BUS_H
#define DISPLAY_BUS_H
#pragma once


#include <inttypes.h>


#define DISPLAY_ROW_LEN  128
#define DISPLAY_ROWS     8

#define SSD1306_ADR      0x3C
#define SSD1306_CMD      0x00 // what the bytes of a transfer are
#define SSD1306_DATA     0x40

static const uint8_t ssd1306_init[] = {
    0xD5, 0x80, // clock
    0xA8, 0x3F, // 64 lines
    0xD3, 0x00, // no offset
    0x40,       // the first line is line 0
    0x8D, 0x14, // charge pump on
    0x20, 0x02, // the address goes on within a row. Displays which know no other way take the 0x02 for a column, set below
    0xA1, 0xC8, // the right way up
    0x81, 0xCF, // contrast
    0xD9, 0xF1, // pre-charge
    0xDB, 0x40, // VCOMH
    0xDA, 0x12, // the wiring of the lines
    0x2E,       // no scrolling
    0xA4, 0xA6, // shows its memory, not inverted
    0xAF,       // on
};

// the commands before a row
#define SSD1306_ROW_CMD_LEN  3
static inline void ssd1306_row_cmd(uint8_t* const cmd, uint8_t row)
{
    cmd[0] = 0xB0 + row;
    cmd[1] = 0x00; // from column 0 on
    cmd[2] = 0x10;
}


#ifdef ESP32
  #include "../../modules/esp-lib/esp-display.h"
#else

#ifndef I2C_USE_DMAMODE
  #error A display needs I2C_USE_DMAMODE!
#endif

class tDisplayBus
{
  public:
    bool Init(void) // false: no display there
    {
        rows = 0;
        failed = false;
        i2c_init();
        i2c_setdeviceadr(SSD1306_ADR);
        return (i2c_device_ready() == HAL_OK) && setup();
    }

    // the picture has to stay as it is until all is out
    void Send(const uint8_t* _picture, uint8_t _rows)
    {
        if (failed) { // it did not answer: now it may, and may have lost its settings
            if (HAL_I2C_IsDeviceReady(&hi2c, SSD1306_ADR << 1, 1, 2) != HAL_OK || !setup()) return;
            failed = false;
        }
        picture = _picture;
        rows = _rows;
        row = 0xFF;
    }

    bool Ready(void) { return !rows; }
    bool Failed(void) { return failed; } // the last one did not arrive

    void Do(void)
    {
        if (!rows || HAL_I2C_GetState(&hi2c) != HAL_I2C_STATE_READY) return;

        HAL_StatusTypeDef res = HAL_OK;
        if (row == 0xFF) { // the address of the next row
            uint8_t next = 0;
            while (!(rows & (1 << next))) next++;
            ssd1306_row_cmd(cmd, next);
            res = i2c_put(SSD1306_CMD, cmd, sizeof(cmd));
            row = next;
            sending = false;
        } else
        if (HAL_I2C_GetError(&hi2c) != HAL_I2C_ERROR_NONE) {
            res = HAL_ERROR;
        } else
        if (!sending) {
            res = i2c_put(SSD1306_DATA, (uint8_t*)picture + row * DISPLAY_ROW_LEN, DISPLAY_ROW_LEN);
            sending = true;
        } else { // this one is there
            rows &= ~(1 << row);
            row = 0xFF;
        }

        if (res != HAL_OK) { failed = true; rows = 0; }
    }

  private:
    bool setup(void) { return (i2c_put_blocked(SSD1306_CMD, (uint8_t*)ssd1306_init, sizeof(ssd1306_init)) == HAL_OK); }

    const uint8_t* picture;
    uint8_t rows; // still to go
    uint8_t row; // the one under way, 0xFF: none
    bool sending; // its dots, else its address
    bool failed;
    uint8_t cmd[SSD1306_ROW_CMD_LEN];
};

#endif


#endif // DISPLAY_BUS_H
