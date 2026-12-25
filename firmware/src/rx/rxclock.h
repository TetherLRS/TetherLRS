//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Rx Clock
//********************************************************
#ifndef RXCLOCK_H
#define RXCLOCK_H
#pragma once

// we use a 10us time base, so that overrun is 655 ms
// 65 ms would only be 3 packets
// I have tested it with 1us time base, and it also works fine, but hey
// Note that TIM2 may be 16 bit or 32 bit depending on which STM32 controller is used


#ifndef CLOCK_TIMx
#error CLOCK_TIMx not defined !
#endif

volatile bool doPostReceive;
volatile uint16_t cycles_missed; // before the one doPostReceive tells: the loop stood still

uint16_t CLOCK_PERIOD_10US; // does not change while isr is enabled, so no need for volatile
uint16_t CLOCK_SHIFT_10US; // from the frame's end to doPostReceive and the reply: RX_ANSWER_US, plus this receiver's slot
volatile uint16_t clock_mark_10us[2]; // when each radio's interrupt came last
volatile uint16_t clock_wait_10us; // the next doPostReceive alone comes so much later
volatile uint16_t clock_later_10us; // the next tick is not one yet but on the way to it: too far away for 16 bit at once


//-------------------------------------------------------
// Rx Clock ISR
//-------------------------------------------------------

// from the radios' interrupts: the frame ended now, however long the main loop takes to read it
static inline void rxclock_mark(uint8_t antenna) { clock_mark_10us[antenna] = CLOCK_TIMx->CNT; }


IRQHANDLER(
void CLOCK_IRQHandler(void)
{
    if (LL_TIM_IsActiveFlag_CC1(CLOCK_TIMx)) { // this is at about when RX was or was supposed to be received
        LL_TIM_ClearFlag_CC1(CLOCK_TIMx);
        if (clock_later_10us) {
            CLOCK_TIMx->CCR3 = CLOCK_TIMx->CCR1 - 1; // none until then
            CLOCK_TIMx->CCR1 = CLOCK_TIMx->CCR1 + clock_later_10us;
            clock_later_10us = 0;
        } else {
            CLOCK_TIMx->CCR3 = CLOCK_TIMx->CCR1 + CLOCK_SHIFT_10US + clock_wait_10us; // next doPostReceive
            clock_wait_10us = 0;
            CLOCK_TIMx->CCR1 = CLOCK_TIMx->CCR1 + CLOCK_PERIOD_10US; // next tick
        }
        //LED_GREEN_ON;
    }
    if (LL_TIM_IsActiveFlag_CC3(CLOCK_TIMx)) { // this is so much after RX was or was supposed to be received
        LL_TIM_ClearFlag_CC3(CLOCK_TIMx);
        if (doPostReceive) cycles_missed++;
        doPostReceive = true;
    }
})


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
    void Wait(int32_t us) { clock_wait_10us = us / 10; } // the next frame may end so much later than the nominal one
    int32_t Off(uint8_t antenna, int32_t late_us);
    void Turn(uint32_t shift_us) { SetShift(shift_us); } // the ISR takes it with the next tick
    int32_t Since(void);
    uint16_t TakeMissed(void);

    void init_isr_off(void);
    void enable_isr(void);

    uint16_t tick_10us;
};


void tRxClock::Init(uint16_t period_ms, uint32_t shift_us)
{
    CLOCK_PERIOD_10US = period_ms * 100; // frame rate in units of 10us
    CLOCK_SHIFT_10US = shift_us / 10;
    doPostReceive = false;
    cycles_missed = 0;
    clock_wait_10us = 0;
    clock_later_10us = 0;

    init_isr_off();
    enable_isr();
}


void tRxClock::SetPeriod(uint16_t period_ms)
{
    CLOCK_PERIOD_10US = period_ms * 100;
}


void tRxClock::SetShift(uint32_t shift_us)
{
    CLOCK_SHIFT_10US = shift_us / 10;
}


void tRxClock::Reset(void)
{
    clock_mark_10us[0] = CLOCK_TIMx->CNT;
    cycles_missed = 0;
    Heard(0, 0);
}


// another mode, once this cycle's doPostReceive came: the next frame's nominal end is that much later than it was due
void tRxClock::Change(uint16_t period_ms, uint32_t shift_us, int32_t later_us)
{
    __disable_irq();
    CLOCK_PERIOD_10US = period_ms * 100;
    CLOCK_SHIFT_10US = shift_us / 10;
    uint32_t CNT = CLOCK_TIMx->CNT;
    int32_t next_10us = (uint16_t)(CLOCK_TIMx->CCR1 - CNT) + later_us / 10;
    if (next_10us < 2) next_10us = 2;
    clock_later_10us = (next_10us > 40000) ? next_10us / 2 : 0;
    CLOCK_TIMx->CCR1 = CNT + next_10us - clock_later_10us;
    CLOCK_TIMx->CCR3 = CNT - 1;
    clock_wait_10us = 0;
    __enable_irq();
}


// a frame ended at that radio's mark, late_us before one of half a cycle would have: the clock counts from that nominal end,
// where the next frame is due a period later. The answer goes at once, or with nominal it waits for that end too
void tRxClock::Heard(uint8_t antenna, int32_t late_us, bool nominal)
{
    if (!CLOCK_PERIOD_10US) while(1){}
    tick_10us = clock_mark_10us[antenna] + late_us / 10;
    if (cycles_missed) return; // it came before all of them

    int32_t late_10us = late_us / 10;

    __disable_irq();
    uint32_t CNT = CLOCK_TIMx->CNT; // works for both 16 and 32 bit timer
    uint16_t since_10us = (uint16_t)CNT - clock_mark_10us[antenna];
    int32_t answer_10us = (int32_t)CLOCK_SHIFT_10US + ((nominal) ? late_10us : 0) - since_10us;
    if (answer_10us < 2) answer_10us = 2; // it is due already: a compare in the past would not come
    int32_t next_10us = (int32_t)CLOCK_PERIOD_10US + late_10us - since_10us;
    CLOCK_TIMx->CCR1 = CNT + ((next_10us < 2) ? 2 : next_10us);
    CLOCK_TIMx->CCR3 = CNT + answer_10us;
    LL_TIM_ClearFlag_CC1(CLOCK_TIMx); // important to do
    LL_TIM_ClearFlag_CC3(CLOCK_TIMx);
    clock_wait_10us = 0;
    clock_later_10us = 0;
    doPostReceive = false; // a frame that came at the last moment: its own is still to come
    __enable_irq();
}


// the cycles_missed, once: the interrupt may add one at any moment
uint16_t tRxClock::TakeMissed(void)
{
    __disable_irq();
    uint16_t missed = cycles_missed;
    cycles_missed = 0;
    __enable_irq();
    return missed;
}


// how far from the time it was due a frame ended, late_us as for Heard()
int32_t tRxClock::Off(uint8_t antenna, int32_t late_us)
{
    int32_t off_10us = (int16_t)(clock_mark_10us[antenna] - (uint16_t)CLOCK_TIMx->CCR1) + late_us / 10;

    int32_t period = CLOCK_PERIOD_10US;
    while (off_10us > period / 2) off_10us -= period; // CCR1 is the end of this cycle's frame, or of the next one's
    while (off_10us < -period / 2) off_10us += period;
    return off_10us * 10;
}


// since the last frame's nominal end, which is a little ahead of a short one's
int32_t tRxClock::Since(void)
{
    uint16_t since_10us = (uint16_t)CLOCK_TIMx->CNT - tick_10us;
    return 10 * ((since_10us > 60000) ? (int32_t)since_10us - 65536 : (int32_t)since_10us);
}


void tRxClock::init_isr_off(void)
{
    tim_init_up(CLOCK_TIMx, 0xFFFFFFFF, TIMER_BASE_10US); // works for both 16 and 32 bit timer

    LL_TIM_OC_InitTypeDef TIM_OC_InitStruct = {};
    TIM_OC_InitStruct.CompareValue = 100; // start in 1 ms;
    LL_TIM_OC_Init(CLOCK_TIMx, LL_TIM_CHANNEL_CH1, &TIM_OC_InitStruct); // pll.tick()

    TIM_OC_InitStruct.CompareValue = 200; // only needs to be later than OC1
    LL_TIM_OC_Init(CLOCK_TIMx, LL_TIM_CHANNEL_CH3, &TIM_OC_InitStruct); // doPostReceive

    nvic_irq_enable_w_priority(CLOCK_IRQn, CLOCK_IRQ_PRIORITY);
}


void tRxClock::enable_isr(void)
{
    LL_TIM_EnableIT_CC1(CLOCK_TIMx);
    LL_TIM_EnableIT_CC3(CLOCK_TIMx);
}


#endif // RXCLOCK_H
