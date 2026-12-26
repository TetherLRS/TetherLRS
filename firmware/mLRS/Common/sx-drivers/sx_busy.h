//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Wait for a radio chip that is busy
//*******************************************************
#ifndef SX_BUSY_H
#define SX_BUSY_H
#pragma once


#define SX_BUSY_TMO_US  1000000 // an LR11xx is busy for 0.3 s after its reset, nothing takes longer


#if defined ESP8266 || defined ESP32
  #define SX_BUSY_RESTART  ESP.restart()
#else
  #define SX_BUSY_RESTART  NVIC_SystemReset()
#endif


// a chip that hangs stays busy, and only its reset frees it: starting again does that, waiting on would need a power cycle
template <bool (*busy)(void)>
void sx_wait_on_busy(void)
{
    uint32_t us = 0;
    while (busy()) {
        delay_us(1);
        if (++us >= SX_BUSY_TMO_US) SX_BUSY_RESTART;
    }
}


#endif // SX_BUSY_H
