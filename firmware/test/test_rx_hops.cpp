//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the receiver's hop count when its loop stands still: the real clock (hal/esp-rxclock.h) and the real
// count (CommonRx/rx_hops.h), with a Tx that never stops hopping and the cycle of mlrs-rx.cpp around them.
// Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#define ESP8266
#define IRAM_ATTR
#define TIM_DIV16  0
#define TIM_EDGE   0
#define TIM_SINGLE 0
static uint32_t now_us;
static uint32_t timer_us; // when the clock's interrupt is due
static void (*timer_isr)(void);
static uint32_t micros(void) { return now_us; }
static void noInterrupts(void) {}
static void interrupts(void) {}
static void HAL_IncTick(void) {}
static void timer1_attachInterrupt(void (*isr)(void)) { timer_isr = isr; }
static void timer1_enable(int, int, int) {}
static void timer1_write(uint32_t ticks) { timer_us = now_us + ticks / 5; }

#include "../mLRS/Common/hal/esp-rxclock.h"

#define HOPS 43
struct tFhss { uint32_t i; void HopToNext(void) { i = (i + 1) % HOPS; } } fhss;

#include "../mLRS/CommonRx/rx_hops.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

// time goes on; with isr the clock's interrupt comes meanwhile, without it only afterwards, as in a flash write
static void pass(uint32_t us, bool isr = true)
{
    uint32_t end = now_us + us;
    while (isr && (int32_t)(end - timer_us) >= 0) { now_us = timer_us; timer_isr(); }
    now_us = end;
    if ((int32_t)(now_us - timer_us) >= 0) timer_isr();
}

typedef enum { RECEIVE, RECEIVE_WAIT, TRANSMIT, TRANSMIT_WAIT } STATE;

struct tRun { uint32_t heard; uint32_t wrong; uint32_t answers_wrong; };

// the Tx's frame n ends at n * period, on channel n
static tRun run(uint32_t period_us, uint32_t stall_max_us, bool isr, uint32_t stuck_1_in, uint32_t cycles)
{
    const uint32_t toa_us = period_us / 3;
    tRun r = {};
    tRxClock rxclock;
    now_us = period_us; // frame 1 just came, on its channel
    fhss.i = 1;
    hopped = true;
    rxclock.Init(period_us / 1000);
    rxclock.Reset();
    STATE state = RECEIVE_WAIT;
    bool frame = true;
    uint32_t tuned = 1, listen_us = 0, answer_done_us = 0, seen = 1;
    bool stuck = false;
    uint32_t cycle = 1; // of the Tx, at the clock's last tell

    for (uint32_t end = now_us + cycles * period_us; now_us < end; pass(50)) {
        if (stall_max_us && !(rand() % 4000)) pass(rand() % stall_max_us, isr);

        if (state == RECEIVE) {
            fhss.HopToNext();
            hopped = true;
            tuned = fhss.i;
            listen_us = now_us;
            frame = false;
            state = RECEIVE_WAIT;
        } else if (state == TRANSMIT) {
            if (tuned != cycle % HOPS) r.answers_wrong++; // it goes on the channel of the frame it answers
            answer_done_us = now_us + toa_us;
            stuck = stuck_1_in && !(rand() % stuck_1_in);
            state = TRANSMIT_WAIT;
        }

        if (state == TRANSMIT_WAIT && !stuck && now_us >= answer_done_us) state = RECEIVE;
        if (state == RECEIVE_WAIT && !frame) {
            uint32_t n = now_us / period_us; // the last frame that ended
            if (n > seen && n * period_us >= listen_us + toa_us && n % HOPS == tuned) {
                seen = n;
                frame = true;
                r.heard++;
                if (!doPostReceive) rxclock.Reset();
            }
        }

        if (doPostReceive) {
            doPostReceive = false;
            cycle = (next_rx_us - period_us - CLOCK_SHIFT_US) / period_us;
            frame = false;
            bool late = hops_catch_up(false);
            state = (late) ? RECEIVE : TRANSMIT;
            if (fhss.i != cycle % HOPS) r.wrong++;
        }
    }
    return r;
}

int main(void)
{
    const uint32_t N = 40000; // the us count of the slowest mode still fits 32 bits
    const struct { const char* name; uint32_t period_us; } modes[] = {
        { "111 Hz", 9000 }, { "50 Hz", 20000 }, { "31 Hz", 32000 }, { "19 Hz", 53000 } };
    char s[128];
    srand(1);
    for (auto& m : modes) {
        tRun r = run(m.period_us, 0, true, 0, N);
        snprintf(s, sizeof(s), "%s, the loop goes on: every frame heard, no wrong hop", m.name);
        check(s, r.heard >= N - 1 && !r.wrong && !r.answers_wrong);

        r = run(m.period_us, 5 * m.period_us, true, 0, N);
        snprintf(s, sizeof(s), "%s, it stands still up to 5 cycles: the hop is right after each", m.name);
        check(s, !r.wrong && !r.answers_wrong && r.heard > N / 4);

        r = run(m.period_us, 5 * m.period_us, false, 0, N);
        snprintf(s, sizeof(s), "%s, the interrupts with it: the hop is right after each", m.name);
        check(s, !r.wrong && !r.answers_wrong && r.heard > N / 4);

        r = run(m.period_us, 0, true, 50, N);
        snprintf(s, sizeof(s), "%s, answers that do not get out: the hop is right after each", m.name);
        check(s, !r.wrong && !r.answers_wrong && r.heard > N / 2);
    }
    printf("%d failed\n", fails);
    return fails != 0;
}
