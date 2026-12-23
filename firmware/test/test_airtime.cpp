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
        { MODE_50HZ, 9, 1831 }, { MODE_50HZ, 91, 8291 }, { MODE_50HZ, 173, 14750 },
        { MODE_31HZ, 9, 3338 }, { MODE_31HZ, 91, 14130 }, { MODE_31HZ, 127, 18855 }, { MODE_31HZ, 173, 24920 },
        { MODE_19HZ, 9, 5957 }, { MODE_19HZ, 91, 24389 }, { MODE_19HZ, 173, 42978 },
        { MODE_FLRC_111HZ, 9, 508 }, { MODE_FLRC_111HZ, 91, 2526 }, { MODE_FLRC_111HZ, 127, 3413 },
    };
    for (auto& t : timed) {
        int us = mode_toa_us(t.mode, true, t.len);
        snprintf(s, sizeof(s), "mode %u, %u bytes: %d us, timed %d", t.mode, t.len, us, t.us - 80);
        check(s, abs(us - (t.us - 80)) <= 60);
    }

    // from the tick: 0.75 ms to the ground's frame, 1 ms to the answer, and what is left for the processing
    struct { const char* name; uint8_t mode; bool is_2p4; int period_ms; } modes[] = {
        { "50 Hz", MODE_50HZ, true, 20 }, { "31 Hz, 2.4 GHz", MODE_31HZ, true, 32 }, { "31 Hz, sub-GHz", MODE_31HZ, false, 32 },
        { "19 Hz, 2.4 GHz", MODE_19HZ, true, 53 }, { "19 Hz, sub-GHz", MODE_19HZ, false, 53 }, { "19 Hz 7x", MODE_19HZ_7X, false, 53 },
        { "FLRC", MODE_FLRC_111HZ, true, 9 }, { "FSK", MODE_FSK_50HZ, false, 20 }, { "18 Hz", MODE_18HZ, false, 55 },
        { "17 Hz", MODE_17HZ, false, 60 }, { "8 Hz", MODE_8HZ, false, 120 }, { "LR", MODE_LR, false, 560 },
    };
    for (auto& m : modes) {
        uint8_t half = (m.mode == MODE_FLRC_111HZ) ? FRAME_TX_RX_LEN_FLRC : FRAME_TX_RX_LEN;
        int worst = 0; // the two frames can share the bytes in any way
        for (int len = 9; len <= half; len++) {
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
