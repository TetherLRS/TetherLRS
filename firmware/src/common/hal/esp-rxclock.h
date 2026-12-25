//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// ESP RxClock
//********************************************************
// architecture difference vs STM32 (rxclock.h):
// - STM32 uses two compare channels: CCR1 fires at frame period boundaries,
//   CCR3 fires CLOCK_SHIFT later to trigger doPostReceive
// - ESP simplifies this to a single event timer that multiplexes the 1ms HAL
//   tick and rx event, scheduling whichever is next
//
// benefits of on-demand scheduling vs fixed-interval polling:
// - old 10µs ISR fired 100k times/sec 
// - new approach fires no more than 1111 times/sec (1ms tick + rx events).
// - timer resources: uses 1 timer for both ESP32 and ESP8266
//
// underlying timer hardware:
// - ESP32: esp_timer uses a 64-bit µs counter
// - ESP8266: timer1 is a 23-bit countdown timer at 5MHz, 0.2µs resolution
//********************************************************
#ifndef ESP_RXCLOCK_H
#define ESP_RXCLOCK_H
#pragma once


#ifdef ESP32
#include <esp_timer.h>
#endif

//-------------------------------------------------------
// Platform abstractions
//-------------------------------------------------------

#ifdef ESP32
  typedef int64_t tick_t;
  #define GET_MICROS()            esp_timer_get_time()
  #define ENTER_CRITICAL_ISR()    taskENTER_CRITICAL_ISR(&rx_spinlock)
  #define EXIT_CRITICAL_ISR()     taskEXIT_CRITICAL_ISR(&rx_spinlock)
  #define ENTER_CRITICAL_API()    taskENTER_CRITICAL(&rx_spinlock)
  #define EXIT_CRITICAL_API()     taskEXIT_CRITICAL(&rx_spinlock)
#elif defined ESP8266
  typedef uint32_t tick_t;        // wraps at ~71 minutes
  #define GET_MICROS()            micros()
  #define ENTER_CRITICAL_ISR()    // not needed in ISR on ESP8266
  #define EXIT_CRITICAL_ISR()
  #define ENTER_CRITICAL_API()    noInterrupts()
  #define EXIT_CRITICAL_API()     interrupts()
#endif

// time comparison: ESP32 uses simple >= (64-bit), ESP8266 needs signed diff for wraparound
#ifdef ESP32
  #define TIME_GE(now, target)  ((now) >= (target))
#elif defined ESP8266
  #define TIME_GE(now, target)  ((int32_t)((now) - (target)) >= 0)
#endif

//-------------------------------------------------------
// Constants and variables
//-------------------------------------------------------

volatile bool doPostReceive;
volatile uint16_t cycles_missed; // before the one doPostReceive tells: the loop, or all of the processor, stood still

static uint32_t CLOCK_PERIOD_US;
static uint32_t CLOCK_SHIFT_US = 1000; // from the frame's end to doPostReceive and the reply: RX_ANSWER_US, plus this receiver's slot
static volatile tick_t next_tick_us;
static volatile tick_t next_rx_us;
static volatile tick_t mark_us[2]; // when each radio's interrupt came last
static volatile int32_t rx_late_us; // what the next event after this one is off the period

#ifdef ESP32
static esp_timer_handle_t event_timer;
static portMUX_TYPE rx_spinlock = portMUX_INITIALIZER_UNLOCKED;
#endif

// from the radios' interrupts: the frame ended now, however long the main loop takes to read it
static inline __attribute__((always_inline)) void rxclock_mark(uint8_t antenna) { mark_us[antenna] = GET_MICROS(); }

//-------------------------------------------------------
// Timer scheduling
//-------------------------------------------------------

static void IRAM_ATTR schedule_next(tick_t now)
{
#ifdef ESP32
    tick_t diff_tick = next_tick_us - now;
    tick_t diff_rx = next_rx_us - now;
#elif defined ESP8266
    // cast to signed: uint32_t subtraction can underflow near timer wrap
    int32_t diff_tick = (int32_t)(next_tick_us - now);
    int32_t diff_rx = (int32_t)(next_rx_us - now);
#endif

    if (diff_tick < 10) diff_tick = 10;
    if (diff_rx < 10) diff_rx = 10;

    tick_t delay_us = (diff_tick < diff_rx) ? diff_tick : diff_rx;

#ifdef ESP32
    esp_timer_start_once(event_timer, delay_us);
#elif defined ESP8266
    timer1_write(delay_us * 5);
#endif
}

//-------------------------------------------------------
// Timer callback (shared logic)
//-------------------------------------------------------

static void IRAM_ATTR event_callback(void)
{
    ENTER_CRITICAL_ISR();

    tick_t now = GET_MICROS();

    // fire tick if due
    if (TIME_GE(now, next_tick_us)) {
        HAL_IncTick();
        next_tick_us += 1000;
        while (TIME_GE(GET_MICROS(), next_tick_us)) {
            next_tick_us += 1000;
            HAL_IncTick();
        }
    }

    // fire rx event if due
    if (TIME_GE(now, next_rx_us)) {
        if (doPostReceive) cycles_missed++;
        doPostReceive = true;
        next_rx_us += CLOCK_PERIOD_US + rx_late_us;
        rx_late_us = 0;
        while (TIME_GE(GET_MICROS(), next_rx_us)) {
            next_rx_us += CLOCK_PERIOD_US;
            cycles_missed++;
        }
    }

    schedule_next(GET_MICROS());

    EXIT_CRITICAL_ISR();
}

// wrappers: esp_timer requires void(*)(void*), timer1 requires void(*)(void)
#ifdef ESP32
static void IRAM_ATTR esp32_timer_callback(void* arg) { event_callback(); }
#elif defined ESP8266
void IRAM_ATTR timer1_isr() { event_callback(); }
#endif

//-------------------------------------------------------
// Rx Clock Class
//-------------------------------------------------------

class tRxClock
{
  public:
    void Init(uint16_t period_ms, uint32_t shift_us = 1000);
    void SetPeriod(uint16_t period_ms);
    void SetShift(uint32_t shift_us);
    void Reset(void);
    void Change(uint16_t period_ms, uint32_t shift_us, int32_t later_us);
    void Heard(uint8_t antenna, int32_t late_us, bool nominal = false);
    void Wait(int32_t us);
    int32_t Off(uint8_t antenna, int32_t late_us);
    uint16_t TakeMissed(void);
    void Turn(uint32_t shift_us);
    int32_t Since(void) const { return (int32_t)(GET_MICROS() - tick_us); } // the last frame's nominal end

  private:
    bool initialized = false;
    tick_t tick_us;
};


void tRxClock::Init(uint16_t period_ms, uint32_t shift_us)
{
    CLOCK_PERIOD_US = period_ms * 1000;
    CLOCK_SHIFT_US = shift_us;
    doPostReceive = false;
    cycles_missed = 0;

    if (initialized) return;
    initialized = true;

    tick_t now = GET_MICROS();
    next_tick_us = now + 1000;
    next_rx_us = now + CLOCK_PERIOD_US;

#ifdef ESP32
    const esp_timer_create_args_t args = {
            .callback = &esp32_timer_callback,
            .name = "rxclock"
    };
    if (esp_timer_create(&args, &event_timer) != ESP_OK) {
        while (1) {} // fatal: timer creation failed, halt
    }
#elif defined ESP8266
    timer1_attachInterrupt(timer1_isr);
    timer1_enable(TIM_DIV16, TIM_EDGE, TIM_SINGLE);
#endif

    schedule_next(now);
}


IRAM_ATTR void tRxClock::SetPeriod(uint16_t period_ms)
{
    ENTER_CRITICAL_API();
    CLOCK_PERIOD_US = period_ms * 1000;
    EXIT_CRITICAL_API();
}


IRAM_ATTR void tRxClock::SetShift(uint32_t shift_us)
{
    ENTER_CRITICAL_API();
    CLOCK_SHIFT_US = shift_us;
    EXIT_CRITICAL_API();
}


void tRxClock::Reset(void)
{
    ENTER_CRITICAL_API();
    mark_us[0] = GET_MICROS();
    cycles_missed = 0;
    EXIT_CRITICAL_API();
    Heard(0, 0);
}


// this end's turn is another one: the event that is due next moves along
IRAM_ATTR void tRxClock::Turn(uint32_t shift_us)
{
    if (shift_us == CLOCK_SHIFT_US) return;
    ENTER_CRITICAL_API();
#ifdef ESP32
    esp_timer_stop(event_timer);
#endif
    next_rx_us += (int32_t)shift_us - (int32_t)CLOCK_SHIFT_US;
    CLOCK_SHIFT_US = shift_us;
    schedule_next(GET_MICROS());
    EXIT_CRITICAL_API();
}


// another mode, once this cycle's doPostReceive came: the next frame's nominal end is that much later than it was due
IRAM_ATTR void tRxClock::Change(uint16_t period_ms, uint32_t shift_us, int32_t later_us)
{
    ENTER_CRITICAL_API();
#ifdef ESP32
    esp_timer_stop(event_timer);
#endif
    next_rx_us += later_us + rx_late_us + (int32_t)shift_us - (int32_t)CLOCK_SHIFT_US;
    rx_late_us = 0;
    CLOCK_PERIOD_US = period_ms * 1000;
    CLOCK_SHIFT_US = shift_us;
    schedule_next(GET_MICROS());
    EXIT_CRITICAL_API();
}


// a frame ended at that radio's mark, late_us before one of half a cycle would have: the clock counts from that nominal end,
// where the next frame is due a period later. The answer goes at once, or with nominal it waits for that end too
IRAM_ATTR void tRxClock::Heard(uint8_t antenna, int32_t late_us, bool nominal)
{
    tick_us = mark_us[antenna] + late_us;
    if (cycles_missed) return; // it came before all of them, and its mark may have waited as long as the loop

    ENTER_CRITICAL_API();

#ifdef ESP32
    // esp_timer_start_once fails if already running; timer1_write just overwrites
    esp_timer_stop(event_timer);
#endif

    tick_t now = GET_MICROS();
    next_rx_us = mark_us[antenna] + CLOCK_SHIFT_US;
    if (nominal) {
        next_rx_us += late_us;
        rx_late_us = 0;
    } else {
        rx_late_us = late_us;
    }
    doPostReceive = false; // a frame that came at the last moment: its own is still to come
    schedule_next(now);

    EXIT_CRITICAL_API();
}


// the next frame may end so much later than the nominal one: that event alone waits for it
IRAM_ATTR void tRxClock::Wait(int32_t us)
{
    ENTER_CRITICAL_API();
    next_rx_us += us;
    rx_late_us -= us;
    EXIT_CRITICAL_API();
}


// the cycles_missed, once: the interrupt may add one at any moment
IRAM_ATTR uint16_t tRxClock::TakeMissed(void)
{
    ENTER_CRITICAL_API();
    uint16_t missed = cycles_missed;
    cycles_missed = 0;
    EXIT_CRITICAL_API();
    return missed;
}


// how far from the time it was due a frame ended, late_us as for Heard()
IRAM_ATTR int32_t tRxClock::Off(uint8_t antenna, int32_t late_us)
{
    ENTER_CRITICAL_API();
    int32_t off = (int32_t)(mark_us[antenna] + CLOCK_SHIFT_US - next_rx_us) + late_us - rx_late_us;
    EXIT_CRITICAL_API();

    int32_t period = CLOCK_PERIOD_US;
    while (off > period / 2) off -= period; // the event of the frame's own cycle may have come
    while (off < -period / 2) off += period;
    return off;
}


#endif // ESP_RXCLOCK_H
