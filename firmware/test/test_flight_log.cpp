//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the ground radio's flight record (src/tx/flight_log.h), on its ESP8266 part, with the few sectors that
// has and with many. Run with test/run_tests.sh.
// build: -DSECTORS=15
// build: -DSECTORS=63
// build: -DSECTORS=120
#define ESP8266
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define VERSION 20000
#define FLIGHT_FLASH_START  0
#define FLIGHT_FLASH_END    (SECTORS * 4096)

enum { REASON_DEFAULT_RST = 0, REASON_WDT_RST, REASON_EXCEPTION_RST, REASON_SOFT_WDT_RST, REASON_SOFT_RESTART,
       REASON_DEEP_SLEEP_AWAKE, REASON_EXT_SYS_RST };

static uint32_t rtc[128];
static uint32_t now_ms;
static uint8_t flash[SECTORS * 4096];
static int power = -1; // bytes that are still written until the power goes, -1: it stays
static bool linked;
static int bad_writes, bad_erases, erases;
static uint32_t erase_last_ms;

struct tRstInfo { uint32_t reason; } rst_info;
struct tEsp {
    tRstInfo* getResetInfoPtr(void) { return &rst_info; }
    bool rtcUserMemoryRead(uint32_t ofs, uint32_t* d, size_t n) { memcpy(d, &rtc[ofs], n); return true; }
    bool rtcUserMemoryWrite(uint32_t ofs, uint32_t* d, size_t n) { memcpy(&rtc[ofs], d, n); return true; }
    void wdtFeed(void) {}
    bool flashRead(uint32_t a, uint8_t* d, size_t n) { memcpy(d, &flash[a], n); return true; }
    bool flashWrite(uint32_t a, const uint8_t* d, size_t n)
    {
        for (size_t i = 0; i < n; i++) {
            if (!power) return false;
            if (power > 0) power--;
            if (flash[a + i] != 0xFF) bad_writes++;
            flash[a + i] &= d[i];
        }
        return true;
    }
    bool flashEraseSector(uint32_t s)
    {
        if (!power) return false;
        if (linked || (erases && now_ms - erase_last_ms < 250)) bad_erases++;
        erases++;
        erase_last_ms = now_ms;
        memset(&flash[s * 4096], 0xFF, 4096);
        return true;
    }
} ESP;

static void noInterrupts(void) {}
static void interrupts(void) {}
volatile uint32_t millis32(void) { return now_ms; }
static char* utoBCD_s(uint32_t n) { static char s[12]; snprintf(s, sizeof(s), "%u", (unsigned)n); return s; }

#include "setup_types.h"
#include "common_types.h"
void mode_str_to_strbuf(char* const s, uint8_t mode, uint8_t len) { strncpy(s, (mode == MODE_50HZ) ? "Fast" : "Long", len); }
void frequency_band_str_to_strbuf(char* const s, uint8_t band, uint8_t len) { strncpy(s, (band) ? "868M" : "2.4G", len); }
#include "flight_log.h"

static int fails = 0;
static void check(const char* name, bool ok) { printf("%-76s %s\n", name, ok ? "ok" : "FAIL"); if (!ok) fails++; }

static void start(uint32_t reason = REASON_DEFAULT_RST)
{
    if (reason == REASON_DEFAULT_RST) memset(rtc, 0xA5, sizeof(rtc));
    memset(&safe_start, 0, sizeof(safe_start));
    memset((void*)&flight_log, 0x5A, sizeof(flight_log));
    rst_info.reason = reason;
    now_ms = 0;
    erase_last_ms = 0;
    erases = 0;
    linked = false;
    safe_start_init();
    event_log.Start();
    flight_log.Start();
}

static void run(int seconds, uint8_t lq = 0, uint8_t rssi = 70) // LQ 0: without a link
{
    for (int i = 0; i < seconds * 50; i++) {
        now_ms += 20;
        bool up = lq;
        if (up && !linked) event_log.LinkUp(0, 0);
        if (!up && linked) event_log.LinkLost(-rssi);
        linked = up;
        flight_log.Cycle(up, 20);
        if (i % 50 == 49) {
            tFlightSecond s = {};
            s.receivers = up;
            s.lq = lq;
            s.lq_rx = (up) ? 100 : 0;
            s.rssi = s.rssi_rx = rssi;
            s.power_dbm = -3;
            flight_log.Second(&s);
        }
        flight_log.Do(true);
    }
}

// what a flight holds: its seconds, or -1 when something of it is wrong
static tFlightSum sum;
static int read_flight(uint16_t flight, int* const events = nullptr, char* const first_event = nullptr)
{
    int n = 0, ev = 0, last_s = -1;
    uint32_t count = 0;
    sum.Start(flight);
    uint16_t sector = flight_log.SectorOldest();
    for (uint16_t i = 0; i < flight_log.SectorNum(); i++, sector = flight_log.SectorNext(sector)) {
        tFlightHead h;
        if (!flight_log.Head(sector, &h)) continue;
        if (h.count <= count) return -1; // the oldest comes first
        count = h.count;
        if (h.flight != flight) continue;
        for (uint16_t rec = 1; rec < FLIGHT_REC_NUM; rec++) {
            tFlightRec r;
            flight_log.Read(sector, rec, &r, 1);
            if (r.what == FLIGHT_REC_BLANK) break;
            if (!flight_rec_ok(&r)) continue;
            if (r.what == FLIGHT_REC_EVENT) { char s[EVENT_TEXT_LEN]; event_text(s, &r.event); if (!ev++ && first_event) strcpy(first_event, s); }
            if (r.what != FLIGHT_REC_SECOND) continue;
            if (r.second.time_s <= last_s) return -1;
            last_s = r.second.time_s;
            sum.Add(&r.second);
            n++;
        }
    }
    if (events) *events = ev;
    return n;
}

static bool about(int n, int want) { return n >= want - 2 && n <= want + 2; }

int main(void)
{
    const int step = (SECTORS < FLIGHT_SECTORS_FEW) ? 2 : 1; // seconds a record is of
    char s[EVENT_TEXT_LEN + 40];

    memset(flash, 0xA5, sizeof(flash)); // what another firmware left
    start();
    check("no flight yet", !flight_log.Last() && flight_log.SectorNum() == SECTORS);
    run(40);
    check("half of it is erased without a link", erases == SECTORS / 2);
    run(5, 100);
    run(70);
    check("a link of some seconds is no flight", !flight_log.Last());

    run(100, 90, 60);
    check("a flight goes on", flight_log.Now() == 1 && flight_log.Last() == 1);
    run(10, 50, 95);
    run(20);
    run(100, 80, 60);
    run(2, 10, 105);
    run(70);
    int events;
    int n = read_flight(1, &events);
    sum.Text(s);
    puts(s);
    check("its seconds, those without the link too, and what happened", about(n, (232 + 60) / step) && events == 7 && !flight_log.Now());
    check("the bad end does not count", strstr(s, "LQ 50 %, RSSI -95 dBm") && strstr(s, "lost 1 time"));

    // so many that the ring goes round some times
    bool ok = true;
    for (int i = 0; i < 3 * SECTORS && ok; i++) {
        run(60 + 7 * (i % 40), 99);
        run(62);
        ok = about(read_flight(2 + i), (60 + 7 * (i % 40) + 60) / step);
        if (i > 4) ok = ok && read_flight(2 + i - 1) > 0;
        if (SECTORS > 100 && i > 25) ok = ok && about(read_flight(2 + i - 25), (60 + 7 * ((i - 25) % 40) + 60) / step);
    }
    check("many flights: the last ones are always there, whole", ok);
    check("nothing is erased while there is a link, nor more often than 4 times a second", !bad_erases);

    uint16_t last = flight_log.Last();
    start();
    check("after a start without power it knows where it was", flight_log.Last() == last && read_flight(last) > 0);
    run(30);

    // the power goes at any place
    srand(1);
    ok = true;
    for (int i = 0; i < 300 && ok; i++) {
        power = rand() % 3000;
        run(20 + rand() % 200, 100);
        power = -1;
        int whole = 0;
        start();
        last = flight_log.Last();
        ok = read_flight(last) >= 0;
        run(rand() % 4); // not all can be erased until the link comes
        run(30, 100);
        whole = read_flight(last + 1);
        ok = ok && flight_log.Last() == last + 1 && whole >= 0;
        run(70);
    }
    check("the power goes at any moment: what is there can be read, and it goes on", ok && !bad_writes && !bad_erases);

    // one longer than there is room for
    run(30);
    run(SECTORS * 256 * 2, 100);
    last = flight_log.Last();
    n = read_flight(last);
    run(70);
    check("a flight too long for it: its beginning is kept", n >= (SECTORS / 2 - 1) * 250 && n < SECTORS * 256 && read_flight(last) >= 0);
    check("the flight before is still there, when there is so much room", read_flight(last - 1) > 0 || SECTORS < 100);
    run(SECTORS);
    run(100, 100);
    check("and the next one is recorded again", about(read_flight(last + 1), 100 / step) && !bad_writes && !bad_erases);

    // a restart after a hang: the next flight tells of it
    start(REASON_WDT_RST);
    run(2);
    run(20, 100);
    char first[EVENT_TEXT_LEN] = "";
    read_flight(flight_log.Last(), &events, first);
    check("a hang is told in the flight after it", events == 2 && strstr(first, "restart after a hang"));

    tFlightSecond f = {};
    f.time_s = 12; f.rssi = 56; f.rssi_rx = 0; f.lq = 100; f.lq_rx = 98; f.snr = -8; f.power_dbm = -3; f.up = 32; f.down = 95; f.fresh = 97; f.gap = 4; f.receivers = 5;
    flight_second_text(s, &f);
    puts(s);
    check("a line", !strcmp(s, "12,-56,,100,98,-8,-3,Fast,2.4G,1024,3040,97,40,2"));
    f.receivers = 0;
    flight_second_text(s, &f);
    check("without a link", !strcmp(s, "12,,,0,0,,-3,Fast,2.4G,1024,3040,97,40,0"));
    int columns = 1, fields = 1;
    for (const char* c = FLIGHT_COLUMNS; *c; c++) columns += *c == ',';
    for (const char* c = s; *c; c++) fields += *c == ',';
    check("as many fields as columns", columns == fields);

    return fails != 0;
}
