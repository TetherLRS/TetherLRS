//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Time: the tick of a millisecond the main loop works by, and microseconds
//*******************************************************
#ifndef TIMER_H
#define TIMER_H
#pragma once


//-------------------------------------------------------
// Milliseconds
//-------------------------------------------------------

#if defined ESP8266 || defined ESP32
volatile uint32_t uwTick = 0; // only the interrupt changes it, on STM32 the HAL has it

IRAM_ATTR void HAL_IncTick(void) { uwTick++; }

#else
void watchdog_tick_ms(void); // safe_start.h

void HAL_IncTick(void) // in place of the HAL's own
{
    uwTick += uwTickFreq;
    watchdog_tick_ms();
}

extern "C" void SysTick_Handler(void) { HAL_IncTick(); }
#endif


volatile uint32_t millis32(void) { return uwTick; }


uint32_t ticks_done = 0; // the main loop's: a tick that comes while it is busy is not lost

void resetSysTask(void) { ticks_done = uwTick; }

uint32_t sysTasksWaiting(void) { return uwTick - ticks_done; } // more than 0: the loop is behind

bool doSysTask(void)
{
    if (uwTick == ticks_done) return false;
    ticks_done++;
    return true;
}


//-------------------------------------------------------
// Microseconds, and what makes the ticks
//-------------------------------------------------------

#if defined ESP8266 || defined ESP32

uint16_t micros16(void) { return (uint16_t)micros(); }

#define MICROS16_ISR()  ((uint16_t)micros()) // in an interrupt: micros() is in the RAM, micros16() not


void timer_init(void)
{
#ifdef DEVICE_IS_TRANSMITTER // the receiver's ticks come with its clock, esp-rxclock.h
#ifdef ESP32
    static hw_timer_t* timer = nullptr;
    if (!timer) {
        timer = timerBegin(0, 80, true); // 80 MHz / 80
        timerAttachInterrupt(timer, &HAL_IncTick, true);
        timerAlarmWrite(timer, 1000, true);
        timerAlarmEnable(timer);
    }
#else
    timer1_attachInterrupt(HAL_IncTick);
    timer1_enable(TIM_DIV16, TIM_EDGE, TIM_LOOP); // 80 MHz / 16
    timer1_write(5000);
#endif
#endif
    resetSysTask();
}

#else

#ifndef MICROS_TIMx
  #error MICROS_TIMx not defined !
#endif

uint16_t micros16(void) { return MICROS_TIMx->CNT; }

#define MICROS16_ISR()  ((uint16_t)MICROS_TIMx->CNT) // in an interrupt


uint64_t micros64(void) // from the main loop, at least every 65 ms: the timer has 16 bits
{
    static uint64_t now = 0;
    now += (uint16_t)(micros16() - (uint16_t)now);
    return now;
}


void timer_init(void)
{
    tim_init_1us_freerunning(MICROS_TIMx);
    resetSysTask();
}

#endif


#endif // TIMER_H
