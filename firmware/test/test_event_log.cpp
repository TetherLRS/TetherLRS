//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the event log (src/common/event_log.h), on its ESP8266 part. Run with test/run_tests.sh.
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
    bool rtcUserMemoryRead(uint32_t ofs, uint32_t* d, size_t n) { if (ofs * 4 + n > 512) return false; memcpy(d, &rtc[ofs], n); return true; }
    bool rtcUserMemoryWrite(uint32_t ofs, uint32_t* d, size_t n) { if (ofs * 4 + n > 512) return false; memcpy(&rtc[ofs], d, n); return true; }
    void wdtFeed(void) {}
} ESP;

volatile uint32_t millis32(void) { return now_ms; }
static char* utoBCD_s(uint32_t n) { static char s[12]; snprintf(s, sizeof(s), "%u", (unsigned)n); return s; }

#include "setup_types.h"
#include "common_types.h"
void mode_str_to_strbuf(char* const s, uint8_t mode, uint8_t len) { strncpy(s, (mode == MODE_50HZ) ? "Fast" : "Long", len); }
void frequency_band_str_to_strbuf(char* const s, uint8_t band, uint8_t len) { strncpy(s, (band) ? "868M" : "2.4G", len); }
#include "event_log.h"

static int fails = 0;
static void check(const char* name, bool ok) { printf("%-66s %s\n", name, ok ? "ok" : "FAIL"); if (!ok) fails++; }

static void start(uint32_t reason) // what is in RAM is gone
{
    memset(&event_store, 0x5A, sizeof(event_store));
    memset(&safe_start, 0, sizeof(safe_start));
    rst_info.reason = reason;
    now_ms = 0;
    safe_start_init();
    event_log.Start();
}

static bool text_is(uint8_t i, const char* t)
{
    char s[EVENT_TEXT_LEN];
    event_text(s, event_log.Get(i));
    if (strcmp(s, t)) printf("  it is \"%s\"\n", s);
    return strcmp(s, t) == 0;
}

int main(void)
{
    check("an event is as long on every chip and in the air", sizeof(tEvent) == 6 && sizeof(tEventCounts) == 28 && sizeof(tRxCmdFrameRxLog) == 63);

    memset(rtc, 0xA5, sizeof(rtc));
    start(REASON_DEFAULT_RST);
    check("power on with noise in the memory: one event", event_log.Counts()->num == 1 && text_is(0, "  0.0 s: power on"));

    now_ms = 12345;
    event_log.LinkUp(MODE_50HZ, 0);
    now_ms = 70000;
    event_log.LinkLost(-104);
    event_log.LinkLost(127, 2);
    check("a link that came", text_is(1, "  12.3 s: link up, Fast, 2.4G"));
    check("and went", text_is(2, "  70.0 s: link lost, last heard at -104 dBm"));
    check("another receiver's, never heard", text_is(3, "  70.0 s: link lost, receiver 2"));
    check("the links lost are counted", event_log.Counts()->links_lost == 2);
    event_log.LinkChanged(MODE_19HZ, 0);
    event_log.LinkUp(MODE_19HZ, 0);
    check("a changed speed is told once", event_log.Counts()->num == 5 && text_is(4, "  70.0 s: speed changed to Long, 2.4G"));

    start(REASON_WDT_RST);
    check("after a hang what was before it is there", event_log.Counts()->num == 6 && text_is(2, "  70.0 s: link lost, last heard at -104 dBm"));
    check("and the start tells of it", text_is(5, "  0.0 s: restart after a hang or a crash") && event_log.Counts()->starts == 2);
    check("the counters are of this start", event_log.Counts()->links_lost == 0);

    // the queue of the serial port full for 3 s, then again and again
    for (uint32_t ms = 0; ms < 3000; ms++) { now_ms++; event_log.Tick_ms(true); }
    check("full: told after a second", event_log.Counts()->num == 7 && text_is(6, "  1.0 s: more serial data than the link carries, queue full for 1001 ms"));
    for (uint32_t ms = 0; ms < 200000; ms++) { now_ms++; event_log.Tick_ms(ms % 10 == 0); }
    check("and once a minute while it goes on", event_log.Counts()->num == 10);
    check("all of it is counted", event_log.Counts()->serial_full_ms == 3000 + 20000);
    for (uint32_t ms = 0; ms < 200000; ms++) { now_ms++; event_log.Tick_ms(false); }
    uint8_t num = event_log.Counts()->num;
    for (uint32_t ms = 0; ms < 200000; ms++) { now_ms++; event_log.Tick_ms(false); }
    check("nothing more once it is over", event_log.Counts()->num == num);

    for (uint8_t i = 0; i < 40; i++) event_log.Add(EVENT_RADIO_ERROR, i);
    check("full of events: the newest stay", event_log.Counts()->num == EVENT_LOG_NUM && event_log.Get(0)->value == 10 && event_log.Get(29)->value == 39);

    tRxCmdFrameRxLog f;
    uint8_t len = event_log.Page(&f, 0);
    check("over the air: the counts", len == 31 && f.counts.serial_full_ms == 23000);
    uint8_t seen = 0;
    bool in_order = true;
    for (uint8_t page = 1; ; page++) {
        len = event_log.Page(&f, page);
        for (uint8_t i = 0; i < f.num; i++) if (f.event[i].value != 10 + seen++) in_order = false;
        if (f.num < EVENT_LOG_PAGE_NUM) break;
    }
    check("then every event, in order", seen == EVENT_LOG_NUM && in_order);

    // the longest lines
    char s[EVENT_TEXT_LEN + 40];
    size_t longest = 0;
    now_ms = UINT32_MAX;
    tEventCounts c;
    memset(&c, 0xFF, sizeof(c));
    c.start_reason = EVENT_START_SUPPLY;
    for (uint8_t i = 0; i < EVENT_COUNTS_LINES; i++) { event_counts_text(s, i, &c); if (strlen(s) > longest) longest = strlen(s); }
    for (uint8_t what = 0; what < 12; what++) {
        tEvent e = { 0xFFFF, 0xFF, what, (uint16_t)((what == EVENT_START) ? EVENT_START_SUPPLY : 0xFF80) };
        event_text(s, &e);
        if (strlen(s) > longest) longest = strlen(s);
    }
    printf("  the longest line has %u characters\n", (unsigned)longest);
    check("every line fits its buffer", longest < EVENT_TEXT_LEN);

    safe_start_leave();
    start(REASON_WDT_RST);
    check("back from the boot loader: a restart, no hang", text_is(event_log.Counts()->num - 1, "  0.0 s: restart"));

    memset(rtc, 0xA5, sizeof(rtc));
    start(REASON_WDT_RST);
    check("a watchdog's restart, but nothing was kept: an update's", event_log.Counts()->num == 1 && text_is(0, "  0.0 s: first start, as after an update"));

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
