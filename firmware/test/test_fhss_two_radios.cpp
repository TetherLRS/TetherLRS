//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the hopping of a link (src/common/fhss.h): the number of a cycle and what a frame tells of it, how the
// receiver follows and waits, and the two radios. On one band with dual redundant and bonded the 2nd sequence trails the
// 1st by half the hops in use, also when ortho or the WiFi except cut it below Num; in dual band each goes through its
// own band's. Run with test/run_tests.sh.
#define DEVICE_HAS_SX128x
#define USE_SX2
#include <cstdio>
#include <set>
#include "common_types.h"
#include "fhss.h"
extern "C" {
#include "thirdparty/monocypher/src/monocypher.c"
}

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-108s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static uint8_t key[32] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };

// both radios over some rounds: never on the same channel in the same cycle
static bool apart(tFhss& f)
{
    for (uint16_t k = 0; k < 7 * f.Cnt(ANTENNA_1); k++) {
        if (f.CurrKHz(ANTENNA_1) == f.CurrKHz(ANTENNA_2)) return false;
        f.HopToNext();
    }
    return true;
}

int main(void)
{
    tFhssGlobalConfig c = {};
    c.Num = 24; c.Seed = 0x12345678; c.FrequencyBand = SETUP_FREQUENCY_BAND_2P4_GHZ; c.BindScan_mask = 0x01;
    c.Ortho = ORTHO_NONE; c.Except = EXCEPT_NONE; c.Plan = FHSS_PLAN_DEFAULT; c.Offset = 0;
    tFhssGlobalConfig c2 = c;
    c2.Offset = 1;
    tFhss f;
    char s[160];

    for (const uint8_t* k : { (const uint8_t*)nullptr, (const uint8_t*)key }) {
        printf("%s\n", (k) ? "with a key" : "without a key");
        c.Ortho = ORTHO_NONE; c.Except = EXCEPT_NONE; c2 = c; c2.Offset = 1;
        f.Init(&c, &c2, k);
        check("dual redundant: the radios are never on one channel", apart(f));
        c.Ortho = ORTHO_1_3; c.Except = EXCEPT_2P4_GHZ_WIFIBAND_1; c2 = c; c2.Offset = 1;
        f.Init(&c, &c2, k);
        check("  nor with ortho and a WiFi channel left out, which cut the sequence below Num", f.Cnt(ANTENNA_1) < c.Num && apart(f));
        c.Ortho = ORTHO_NONE; c.Except = EXCEPT_NONE; c2 = c;
        f.Init(&c, &c2, k);
        bool same = true;
        for (uint8_t n = 0; n < 3 * f.Cnt(ANTENNA_1); n++) { same = same && (f.CurrKHz(ANTENNA_1) == f.CurrKHz(ANTENNA_2)); f.HopToNext(); }
        check("one frame per radio, no offset (diversity): both on the same channel", same);
    }

    //-- what a frame tells of its cycle

    tFhss tx, rx;
    c.Num = 24; c2 = c;
    tx.Init(&c, &c2, key); rx.Init(&c, &c2, key);
    bool found = true;
    for (uint32_t at : { 0u, 1000u, 0xFFFFFFF0u, 0x12345678u }) {
        for (int off = -127; off <= 127; off++) {
            tx.SetCycle(at);
            rx.SetCycle(at + off);
            if (rx.Near(tx.Told()) != tx.Cycle()) found = false;
        }
    }
    check("a key: the low byte tells the cycle to a receiver up to 127 cycles off, over the wrap too", found);
    tx.SetCycle(5000); rx.SetCycle(4990);
    check("  the receiver follows, and knows it was not in step", !rx.Follow(rx.Near(tx.Told())) && rx.Cycle() == 5000 && rx.CurrKHz(ANTENNA_1) == tx.CurrKHz(ANTENNA_1));
    tx.HopToNext(); rx.HopToNext();
    check("  and the next time it was", rx.Follow(rx.Near(tx.Told())));

    tx.Init(&c, &c2); rx.Init(&c, &c2);
    found = true;
    for (int n = 0; n < 100; n++) {
        for (int off = 0; off < 24; off++) {
            rx.SetCycle(500 + off);
            rx.Follow(rx.Near(tx.Told()));
            if (rx.CurrKHz(ANTENNA_1) != tx.CurrKHz(ANTENNA_1)) found = false;
        }
        tx.HopToNext();
    }
    check("no key: the place in the round is enough, wherever the receiver is", found);

    //-- the receiver waits

    rx.Init(&c, &c2, key); tx.Init(&c, &c2, key);
    tx.SetCycle(0x55667788);
    std::set<uint32_t> waited, meeting;
    int most = 0;
    for (int n = 0; n < 2 * rx.Cnt(ANTENNA_1); n++) {
        rx.Wait();
        uint32_t khz = rx.CurrKHz(ANTENNA_1);
        waited.insert(khz);
        if (!(n & 1)) meeting.insert(khz);
        rx.HopToNext();
        if (rx.CurrKHz(ANTENNA_1) != khz) found = false; // the count goes on, the radio stays
        int cycles = 0;
        while (tx.CurrKHz(ANTENNA_1) != khz && cycles < 1000) { tx.HopToNext(); cycles++; }
        if (cycles > most) most = cycles;
        if (!rx.Fits(ANTENNA_1, tx.Cycle()) || rx.Fits(ANTENNA_1, tx.Cycle() + 1)) found = false;
    }
    snprintf(s, sizeof(s), "waiting on one channel the Tx comes by within two rounds (%d cycles at most here), and only its cycle fits", most);
    check(s, found && most < 2 * rx.Cnt(ANTENNA_1));
    check("  the next wait is on another channel, all of them in turn", (int)waited.size() == rx.Cnt(ANTENNA_1));
    int meets = 0;
    for (int n = 0; n < 100 * tx.Cnt(ANTENNA_1); n++) {
        bool m = tx.MeetsNext();
        tx.HopToNext();
        if (m != (meeting.count(tx.CurrKHz(ANTENNA_1)) > 0)) found = false;
        meets += m;
    }
    snprintf(s, sizeof(s), "  every other one on one of two, where the Tx knows it: %d times in 100 rounds", meets);
    check(s, found && meeting.size() == 2 && meets == 200);
    rx.Follow(tx.Cycle());
    check("  and once heard it goes with it", !rx.Waiting() && rx.CurrKHz(ANTENNA_1) == tx.CurrKHz(ANTENNA_1));
    rx.Wait(); rx.HopToNext(); tx.HopToNext(); rx.GoAlong();
    check("  it can go along after a wait: the count went on", rx.CurrKHz(ANTENNA_1) == tx.CurrKHz(ANTENNA_1));

    //-- dual band: 868 MHz and 2.4 GHz

    for (const uint8_t* k : { (const uint8_t*)nullptr, (const uint8_t*)key }) {
        c.FrequencyBand = SETUP_FREQUENCY_BAND_868_MHZ; c.Num = 6;
        c2.FrequencyBand = SETUP_FREQUENCY_BAND_2P4_GHZ; c2.Num = 25; // no multiple of the other
        tx.Init(&c, &c2, k); rx.Init(&c, &c2, k);
        bool own = true, right = true;
        std::set<uint32_t> of1, of2;
        for (int n = 0; n < 300; n++) {
            own = own && tx.CurrKHz(ANTENNA_1) < 1000000 && tx.CurrKHz(ANTENNA_2) > 2400000;
            of1.insert(tx.CurrKHz(ANTENNA_1)); of2.insert(tx.CurrKHz(ANTENNA_2));
            rx.SetCycle((k) ? tx.Cycle() - 77 : 1234);
            rx.Follow(rx.Near(tx.Told()));
            right = right && rx.CurrKHz(ANTENNA_1) == tx.CurrKHz(ANTENNA_1) && rx.CurrKHz(ANTENNA_2) == tx.CurrKHz(ANTENNA_2);
            tx.HopToNext();
        }
        snprintf(s, sizeof(s), "dual band, %s: each radio goes through its own band's, all of it", (k) ? "a key" : "no key");
        check(s, own && of1.size() == tx.Cnt(ANTENNA_1) && of2.size() == tx.Cnt(ANTENNA_2));
        check("  and one number tells the receiver both places", right);
    }

    //-- bind

    c.BindScan_mask = (1 << SETUP_FREQUENCY_BAND_2P4_GHZ) | (1 << SETUP_FREQUENCY_BAND_868_MHZ); c2 = c;
    f.Init(&c, &c2);
    f.SetToBind(50); // 5 s a band are 100 hops
    uint8_t band1 = f.BindBand();
    uint16_t n1 = 1, n2 = 1;
    while (!f.HopToNextBind() && n1 < 1000) n1++;
    uint8_t band2 = f.BindBand();
    uint32_t khz2 = f.CurrKHz(ANTENNA_1);
    while (!f.HopToNextBind() && n2 < 1000) n2++;
    check("bind: 5 s on each of the receiver's bands, in turns", n1 == 100 && n2 == 100 && band1 == SETUP_FREQUENCY_BAND_868_MHZ &&
          band2 == SETUP_FREQUENCY_BAND_2P4_GHZ && khz2 == 2447000 && f.BindBand() == band1);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
