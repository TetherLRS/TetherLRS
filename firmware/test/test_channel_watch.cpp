//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the watch over disturbed channels (src/tx/channel_watch.h): what is given up for what, in every band that
// has spare channels and in those that have none, and what both ends make of the command. Run with test/run_tests.sh.
// build:
// build: -DUSE_SX2
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#define DEVICE_HAS_SX126x
#include "common_types.h"
#include "modes.h"
#include "fhss.h"
#include "channel_watch.h"
extern "C" {
#include "thirdparty/monocypher/src/monocypher.c"
}

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-116s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static tFhss tx, rx;
static tChannelWatch watch;


static tFhssGlobalConfig config(uint8_t band, uint8_t plan, uint8_t mode, uint8_t ortho = ORTHO_NONE)
{
    tFhssGlobalConfig c = {};
    c.FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)band;
    c.Plan = plan;
    c.Num = fhss_num(band, plan, mode);
    c.Seed = 12345;
    c.Ortho = ortho;
    c.Except = EXCEPT_NONE;
    c.BindScan_mask = 0x3F;
    return c;
}


// so many rounds, where the channels from .. to lose every frame and all others some of them; how many swaps there were
static int rounds(int num, int from, int to, int loss, uint8_t list = 0)
{
    int swaps = 0;
    for (int r = 0; r < num; r++) {
        for (uint8_t i = 0; i < tx.Cnt(list); i++) {
            uint8_t ch = tx.Channel(list, i);
            watch.Cycle(list, ch, (ch < from || ch > to) && rand() % 100 >= loss);
        }
        if (r % 2) watch.Update1Hz(rand()); // two rounds a second
        while (watch.Due()) {
            uint8_t data[FHSS_SWAPS_MAX * sizeof(tFhssSwap)];
            uint8_t len = watch.Pack(data);
            rx.Swap((tFhssSwap*)data, len / sizeof(tFhssSwap));
            swaps += watch.Taken();
        }
    }
    return swaps;
}


static int in_use(tFhss* f, int from, int to, uint8_t list = 0)
{
    int n = 0;
    for (uint8_t i = 0; i < f->Cnt(list); i++) if (f->Channel(list, i) >= from && f->Channel(list, i) <= to) n++;
    return n;
}


static bool alike_and_right(uint8_t list = 0)
{
    std::set<int> used;
    for (uint8_t i = 0; i < tx.Cnt(list); i++) {
        if (tx.Channel(list, i) != rx.Channel(list, i) || !tx.MayUse(list, tx.Channel(list, i))) return false;
        used.insert(tx.Channel(list, i));
    }
    return used.size() == tx.Cnt(list); // none twice
}


static void start(const tFhssGlobalConfig* c, const tFhssGlobalConfig* c2, const uint8_t* key = nullptr)
{
    static uint8_t band_id = 0;
    tx.Init(c, c2, key);
    rx.Init(c, c2, key);
    watch.Init(&tx, ++band_id); // another one each time, so nothing is known of it
}


int main(void)
{
    char s[160];
    uint8_t key[32];
    for (int i = 0; i < 32; i++) key[i] = 7 * i;

    static const struct { const char* name; uint8_t band, plan, mode, ortho; int from, to; } cases[] = {
        { "2.4 GHz, a WiFi channel", SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_FAST, ORTHO_NONE, 0, 21 },
        { "2.4 GHz, Long, a WiFi channel", SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_LONG, ORTHO_NONE, 25, 46 },
        { "915 MHz, 6 MHz of it", SETUP_FREQUENCY_BAND_915_MHZ_FCC, FHSS_PLAN_DEFAULT, MODE_LONG, ORTHO_NONE, 10, 19 },
        { "430 MHz, 5 MHz of it", SETUP_FREQUENCY_BAND_70_CM_HAM, FHSS_PLAN_DEFAULT, MODE_MEDIUM, ORTHO_NONE, 0, 8 },
    };
    for (auto& t : cases) {
        for (int keyed = 0; keyed < 2; keyed++) {
            tFhssGlobalConfig c = config(t.band, t.plan, t.mode, t.ortho);
            start(&c, &c, (keyed) ? key : nullptr);
            int before = in_use(&tx, t.from, t.to);
            int swaps = rounds(40, t.from, t.to, 5);
            int after = in_use(&tx, t.from, t.to);
            snprintf(s, sizeof(s), "%s%s: %d of %d disturbed, %d after 20 s, with %d swaps; both ends alike", t.name, (keyed) ? ", with a key" : "", before, tx.Cnt(0), after, swaps);
            check(s, before > 0 && !after && swaps < 3 * before && alike_and_right());
            check("  and nothing more is changed", rounds(100, t.from, t.to, 5) <= 1);
        }
    }

    tFhssGlobalConfig c = config(SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_FAST);
    for (int loss : { 0, 20, 40, 60, 80, 100 }) {
        start(&c, &c);
        int swaps = rounds(400, 0, -1, loss);
        snprintf(s, sizeof(s), "%d %% lost on all channels: %d swaps in 200 s", loss, swaps);
        check(s, swaps <= 4);
    }

    start(&c, &c);
    rounds(200, 0, 45, 0);
    int changed = 0;
    for (uint8_t i = 0; i < tx.Cnt(0); i++) if (watch.Swapped(0, i)) changed++;
    snprintf(s, sizeof(s), "more than half of the band disturbed: %d of 24 changed, at most half", changed);
    check(s, changed <= 12 && changed >= 6 && alike_and_right());

    start(&c, &c);
    rounds(60, 0, 21, 0);
    rounds(40, 50, 79, 0);
    snprintf(s, sizeof(s), "then others are, the first ones are good again: %d are left in it", in_use(&tx, 50, 79));
    check(s, in_use(&tx, 50, 79) <= 4 && alike_and_right());
    rx.Init(&c, &c);
    watch.Tell();
    rounds(1, 50, 79, 0);
    check("a receiver that starts anew is told all of it", alike_and_right());

    c = config(SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_LONG, ORTHO_2_3);
    start(&c, &c);
    rounds(60, 0, 30, 0);
    check("Ortho: the spare ones are of its own third", alike_and_right());

    static const struct { const char* name; uint8_t band, plan, mode; } none[] = {
        { "868 MHz EU LoRa", SETUP_FREQUENCY_BAND_868_MHZ, FHSS_PLAN_868_EU_LORA, MODE_LONG },
        { "868 MHz EU FSK", SETUP_FREQUENCY_BAND_868_MHZ, FHSS_PLAN_868_EU_FSK, MODE_FAST_FSK },
        { "868 MHz EU, one channel", SETUP_FREQUENCY_BAND_868_MHZ, FHSS_PLAN_868_EU_LORA + 2, MODE_LONG },
        { "433 MHz", SETUP_FREQUENCY_BAND_433_MHZ, FHSS_PLAN_DEFAULT, MODE_LONG },
        { "866 MHz India", SETUP_FREQUENCY_BAND_866_MHZ_IN, FHSS_PLAN_DEFAULT, MODE_LONG },
    };
    for (auto& t : none) {
        c = config(t.band, t.plan, t.mode);
        start(&c, &c);
        snprintf(s, sizeof(s), "%s: no spare channel, nothing is changed", t.name);
        check(s, !rounds(100, 0, tx.Channel(0, 0), 0));
    }

#ifdef USE_SX2
    c = config(SETUP_FREQUENCY_BAND_915_MHZ_FCC, FHSS_PLAN_DEFAULT, MODE_LONG);
    tFhssGlobalConfig c2 = config(SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_LONG);
    start(&c, &c2, key);
    for (int r = 0; r < 20; r++) { rounds(2, 0, 9, 0, 0); rounds(2, 30, 51, 0, 1); }
    check("a band each: each has its own", !in_use(&tx, 0, 9, 0) && !in_use(&tx, 30, 51, 1) && alike_and_right(0) && alike_and_right(1));

    c = config(SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_FAST);
    c2 = c;
    c2.Offset = 1;
    start(&c, &c2, key);
    rounds(40, 0, 21, 0);
    bool same = true;
    for (uint8_t i = 0; i < tx.Cnt(0); i++) if (tx.Channel(ANTENNA_1, i) != tx.Channel(ANTENNA_2, i)) same = false;
    check("two radios on one band: both change", same && !in_use(&tx, 0, 21) && alike_and_right(0) && alike_and_right(1));
#endif

    printf("%s\n", (fails) ? "FAILED" : "all ok");
    return fails != 0;
}
