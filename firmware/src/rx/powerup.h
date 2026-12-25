//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
// The idea, short power-ups that start a bind: Copyright (c) OlliW, MLRS project
//*******************************************************
// A bind without a button: three power-ups shorter than two seconds, and the fourth starts it
//*******************************************************
#ifndef POWERUP_H
#define POWERUP_H
#pragma once


#include <stdint.h>


#if defined ESP8266 || defined ESP32

class tPowerup // not there yet
{
  public:
    void Init(bool power_on) {}
    void Do(void) {}
    bool StartsBind(void) { return false; }
};

#else

extern volatile uint32_t millis32(void);


#define POWERUP_SHORT_MS    2000
#define POWERUP_BIND_NUM    4

#ifndef POWERUP_PAGE_ADR
#define POWERUP_PAGE        (EE_START_PAGE + 2) // the setup has two
#define POWERUP_PAGE_ADR    (0x08000000 + POWERUP_PAGE * EE_PAGE_SIZE)
#endif

#ifdef EE_USE_DOUBLEWORD
typedef uint64_t powerup_mark_t;
#else
typedef uint32_t powerup_mark_t;
#endif

#define POWERUP_MARK_NUM    (EE_PAGE_SIZE / sizeof(powerup_mark_t))
#define POWERUP_FREE        ((powerup_mark_t)0xFFFFFFFFFFFFFFFF)
#define POWERUP_SHORT       ((powerup_mark_t)0xAAAAAAAAAAAAAAAA)
#define POWERUP_LASTED      ((powerup_mark_t)0)


// A page of the flash has a mark for each power-up, SHORT at the start and LASTED two seconds later. The flash takes no
// more than that between two erases: any value once, and then zero
class tPowerup
{
  public:
    // once, at the start. power_on: not a restart after a crash, which would end in a bind
    void Init(bool power_on)
    {
        counting = starts_bind = false;
        if (!power_on) return;

        uint16_t in_a_row = 1; // with this one
        at = 0; // after the last one: an erase cut short leaves free places in between
        for (uint16_t n = 0; n < POWERUP_MARK_NUM; n++) {
            powerup_mark_t m = ((volatile powerup_mark_t*)POWERUP_PAGE_ADR)[n];
            if (m == POWERUP_FREE) continue;
            in_a_row = (m == POWERUP_SHORT) ? in_a_row + 1 : 1;
            at = n + 1;
        }

        starts_bind = (in_a_row >= POWERUP_BIND_NUM);

        if (at >= POWERUP_MARK_NUM) {
            erase();
            at = 0;
            for (uint16_t n = 1; n < in_a_row && !starts_bind; n++, at++) write(POWERUP_SHORT); // the row goes on in the new page
        }

        counting = !starts_bind && write(POWERUP_SHORT);
        if (!counting) write(POWERUP_LASTED); // the row ends here; or the power had left this place half written
    }

    void Do(void)
    {
        if (!counting || millis32() < POWERUP_SHORT_MS) return;
        counting = false;
        write(POWERUP_LASTED);
    }

    bool StartsBind(void) // once
    {
        bool starts = starts_bind;
        starts_bind = false;
        return starts;
    }

  private:
    static void erase(void)
    {
        __disable_irq();
        ee_hal_unlock();
        ee_hal_erasepage(POWERUP_PAGE_ADR, POWERUP_PAGE);
        ee_hal_lock();
        __enable_irq();
    }

    bool write(powerup_mark_t value)
    {
        uintptr_t adr = POWERUP_PAGE_ADR + at * sizeof(powerup_mark_t);
        ee_hal_unlock();
#ifdef EE_USE_DOUBLEWORD
        bool ok = ee_hal_programdoubleword(adr, value);
#else
        bool ok = ee_hal_programword(adr, value);
#endif
        ee_hal_lock();
        return ok;
    }

    uint16_t at; // this power-up's mark
    bool counting;
    bool starts_bind;
};

#endif


#endif // POWERUP_H
