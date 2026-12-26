//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the wait for a busy radio chip (sx-drivers/sx_busy.h): a chip that frees itself is waited for, one that
// hangs makes the radio start again.
// Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#define ESP32

static uint32_t now_us;
static uint32_t busy_until_us;
static void delay_us(uint32_t us) { now_us += us; }
static bool busy_read(void) { return now_us < busy_until_us; }

struct tEsp { int restarts; void restart(void) { restarts++; busy_until_us = 0; } }; // the restart resets the chip
static tEsp ESP;

#include "../mLRS/Common/sx-drivers/sx_busy.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static bool wait(uint32_t busy_us, uint32_t* took_us)
{
    now_us = 0; busy_until_us = busy_us; ESP.restarts = 0;
    sx_wait_on_busy<busy_read>();
    *took_us = now_us;
    return ESP.restarts > 0;
}

int main(void)
{
    uint32_t us;
    check("a chip that is ready is not waited for", !wait(0, &us) && us == 0);
    check("a command's few us are waited for, no longer", !wait(150, &us) && us == 150);
    check("an LR11xx after its reset, 0.3 s: no restart", !wait(300000, &us) && us == 300000);
    check("a chip that hangs: the radio starts again after a second", wait(0xFFFFFFFF, &us) && us == 1000000);
    printf("%d failed\n", fails);
    return fails != 0;
}
