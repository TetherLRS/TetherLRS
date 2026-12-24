//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the count of bad starts (src/common/safe_start.h), on its ESP8266 part. Run with test/run_tests.sh.
#define ESP8266
#include <cstdint>
#include <cstdio>
#include <cstring>

enum { REASON_DEFAULT_RST = 0, REASON_WDT_RST, REASON_EXCEPTION_RST, REASON_SOFT_WDT_RST, REASON_SOFT_RESTART,
       REASON_DEEP_SLEEP_AWAKE, REASON_EXT_SYS_RST };

static uint32_t rtc[128];
static uint32_t now_ms;
struct tRstInfo { uint32_t reason; } rst_info;
struct tEsp {
    tRstInfo* getResetInfoPtr(void) { return &rst_info; }
    bool rtcUserMemoryRead(uint32_t ofs, uint32_t* d, size_t n) { memcpy(d, &rtc[ofs], n); return true; }
    bool rtcUserMemoryWrite(uint32_t ofs, uint32_t* d, size_t n) { memcpy(&rtc[ofs], d, n); return true; }
    void wdtFeed(void) {}
} ESP;

volatile uint32_t millis32(void) { return now_ms; }

#include "safe_start.h"

static int fails = 0;
static void check(const char* name, bool ok) { printf("%-66s %s\n", name, ok ? "ok" : "FAIL"); if (!ok) fails++; }

// a start: what is in RAM is gone, only the RTC memory stays
static bool start(uint32_t reason)
{
    memset(&safe_start, 0, sizeof(safe_start));
    rst_info.reason = reason;
    now_ms = 0;
    safe_start_init();
    return safe_start_active();
}

int main(void)
{
    memset(rtc, 0xA5, sizeof(rtc));
    check("power up with noise in the RTC memory: as stored", !start(REASON_DEFAULT_RST));

    memset(rtc, 0xA5, sizeof(rtc));
    check("a crash first of all, with noise: as stored", !start(REASON_EXCEPTION_RST));

    start(REASON_DEFAULT_RST);
    bool first = start(REASON_SOFT_WDT_RST), second = start(REASON_EXCEPTION_RST), third = start(REASON_WDT_RST);
    check("two bad starts in a row: as stored", !first && !second);
    check("the third: the defaults", third);
    check("a fourth: still the defaults", start(REASON_WDT_RST));

    now_ms = SAFE_START_OK_MS + 1;
    safe_start_do(); // the only one here that gets this far: its flag lives until the end of the program
    check("they run well: still the defaults if it crashes again", start(REASON_WDT_RST));
    check("the power went: as stored", !start(REASON_DEFAULT_RST));

    start(REASON_WDT_RST); start(REASON_WDT_RST);
    check("a restart on purpose in between starts the count again", !start(REASON_SOFT_RESTART) && !start(REASON_WDT_RST));

    start(REASON_WDT_RST); start(REASON_WDT_RST);
    safe_start_leave();
    check("the boot loader's watchdog is no crash", !start(REASON_WDT_RST) && !safe_start_bad);
    check("the next one is", !start(REASON_WDT_RST) && safe_start_bad);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
