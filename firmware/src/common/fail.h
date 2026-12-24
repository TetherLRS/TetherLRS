//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// FAIL
//*******************************************************
#ifndef FAIL_H
#define FAIL_H
#pragma once


#include <stdint.h>
#include "common_types.h"
#include "hal/hal.h"
#include "safe_start.h"


// a radio does not answer at the start, broken or not there: stays here and blinks fast, red for radio 1, green for
// radio 2 where the board has both LEDs. Nothing that happens later ends here, the link starts again by itself
void fail_radio(uint8_t antenna)
{
    leds_init();
    while (1) {
        watchdog_refresh(); // it stays here on purpose
#ifdef DEVICE_HAS_NO_LED
        delay_ms(50);
#elif defined DEVICE_HAS_SINGLE_LED || defined DEVICE_HAS_SINGLE_LED_RGB
        led_red_on(); delay_ms(25); led_red_off(); delay_ms(25);
#else
        if (antenna == ANTENNA_1) {
            led_green_off();
            led_red_on(); delay_ms(25); led_red_off(); delay_ms(25);
        } else {
            led_red_off();
            led_green_on(); delay_ms(25); led_green_off(); delay_ms(25);
        }
#endif
    }
}


#endif // FAIL_H
