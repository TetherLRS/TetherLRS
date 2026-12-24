//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the frames' time in the air (src/common/airtime.h) against an SX1280 timed from SetTx to TX_DONE, which
// takes about 80 us more for the command and the ramp, and of the cycle: two full frames and the turnarounds fit it in
// every mode. Run with test/run_tests.sh.
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "../src/common/airtime.h"
#include "../src/common/common_conf.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-90s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

int main(void)
{
    char s[120];
    struct { uint8_t mode; uint8_t len; int us; } timed[] = {
        { MODE_FAST, 9, 1831 }, { MODE_FAST, 91, 8291 }, { MODE_FAST, 173, 14750 },
        { MODE_MEDIUM, 9, 3338 }, { MODE_MEDIUM, 91, 14130 }, { MODE_MEDIUM, 127, 18855 }, { MODE_MEDIUM, 173, 24920 },
        { MODE_LONG, 9, 5957 }, { MODE_LONG, 91, 24389 }, { MODE_LONG, 173, 42978 },
        { MODE_TURBO, 9, 508 }, { MODE_TURBO, 91, 2526 }, { MODE_TURBO, 127, 3413 },
    };
    for (auto& t : timed) {
        int us = mode_toa_us(t.mode, true, t.len);
        snprintf(s, sizeof(s), "mode %u, %u bytes: %d us, timed %d", t.mode, t.len, us, t.us - 80);
        check(s, abs(us - (t.us - 80)) <= 60);
    }

    // from the tick: 0.75 ms to the ground's frame, 1 ms to the answer, and what is left for the processing
    struct { const char* name; uint8_t mode; bool is_2p4; int period_ms; } modes[] = {
        { "Turbo+", MODE_TURBO_PLUS, true, 6 }, { "Turbo", MODE_TURBO, true, 9 }, { "Fast+, 2.4 GHz", MODE_FAST_PLUS, true, 11 },
        { "Fast+, sub-GHz", MODE_FAST_PLUS, false, 11 }, { "Fast, 2.4 GHz", MODE_FAST, true, 20 }, { "Fast, sub-GHz", MODE_FAST_FSK, false, 20 },
        { "Medium, 2.4 GHz", MODE_MEDIUM, true, 32 }, { "Medium, sub-GHz", MODE_MEDIUM, false, 32 },
        { "Long, 2.4 GHz", MODE_LONG, true, 53 }, { "Long, sub-GHz", MODE_LONG, false, 53 }, { "Long 7x", MODE_LONG_7X, false, 53 },
        { "Long, EU", MODE_LONG_EU, false, 55 }, { "Long+", MODE_LONG_PLUS, false, 60 }, { "XLong", MODE_XLONG, false, 120 },
        { "XLong, EU", MODE_XLONG_EU, false, 560 },
    };
    for (auto& m : modes) {
        uint8_t half = mode_table[m.mode].half;
        check(m.name, mode_table[m.mode].period_ms == m.period_ms && half <= FRAME_HALF_LEN_MAX && mode_table[m.mode].cap <= FRAME_LEN_MAX);
        int worst = 0; // the two frames can share the bytes in any way
        for (int len = 9; len <= half; len++) {
            if (2 * half - len > mode_table[m.mode].cap) continue;
            int us = mode_toa_us(m.mode, m.is_2p4, len) + mode_toa_us(m.mode, m.is_2p4, 2 * half - len);
            if (us > worst) worst = us;
        }
        int left = m.period_ms * 1000 - 1750 - worst;
        snprintf(s, sizeof(s), "%s: two frames of %u bytes take %d of %d us, %d left", m.name, half, worst, m.period_ms * 1000, left);
        check(s, left >= 1300);
    }

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
