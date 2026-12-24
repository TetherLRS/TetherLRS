//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the two-radio FHSS on one band (src/common/fhss.h): with dual redundant and bonded the 2nd sequence
// trails the 1st by half the hops in use, after Start as after Init and when the receiver corrects its place, and also
// when ortho or the WiFi except cut it below Num. In dual band each goes through its own band's. Run with test/run_tests.sh.
#define DEVICE_HAS_SX128x
#define USE_SX2
#include <cstdio>
#include "common_types.h"
#include "fhss.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-88s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

// both radios over two full rounds: never on the same channel in the same slot
static bool apart(tFhss& f)
{
    for (uint16_t k = 0; k < 2 * f.Cnt(ANTENNA_1); k++) {
        if (f.CurrKHz(ANTENNA_1) == f.CurrKHz(ANTENNA_2)) return false;
        f.HopToNext();
    }
    return true;
}

static bool trails_by_half(tFhss& f)
{
    uint8_t cnt = f.Cnt(ANTENNA_1);
    return f.CurrI(ANTENNA_2) == (f.CurrI(ANTENNA_1) + cnt / 2) % cnt;
}

int main(void)
{
    tFhssGlobalConfig c = {};
    c.Num = 24; c.Seed = 0x12345678; c.FrequencyBand = SETUP_FREQUENCY_BAND_2P4_GHZ; c.BindScan_mask = 0x01;
    c.Ortho = ORTHO_NONE; c.Except = EXCEPT_NONE; c.Plan = FHSS_PLAN_DEFAULT; c.Offset = 0;
    tFhssGlobalConfig c2 = c;
    c2.Offset = 1;

    tFhss f;
    f.Init(&c, &c2);
    check("dual redundant: the radios apart right after Init", apart(f));
    f.Init(&c, &c2);
    f.Start();
    check("  and after Start, which puts the 1st back to 0", f.CurrI(ANTENNA_1) == 0 && trails_by_half(f) && apart(f));

    bool right = true;
    for (uint8_t i = 0; i < f.Cnt(ANTENNA_1); i++) {
        f.SetCurrI(ANTENNA_1, i);
        right = right && f.CurrI(ANTENNA_1) == i && trails_by_half(f);
    }
    check("  the receiver corrects its place: the 2nd goes along, half the hops away", right && apart(f));

    c.Ortho = ORTHO_1_3; c.Except = EXCEPT_2P4_GHZ_WIFIBAND_1; c2 = c; c2.Offset = 1;
    f.Init(&c, &c2);
    check("ortho and a WiFi channel left out cut the sequence below Num", f.Cnt(ANTENNA_1) < c.Num);
    check("  and the radios stay apart", trails_by_half(f) && apart(f));

    c.Ortho = ORTHO_NONE; c2 = c; c2.Offset = 1;
    f.Init(&c, &c2);
    check("with a WiFi channel left out alone the radios stay apart", trails_by_half(f) && apart(f));

    c.Except = EXCEPT_NONE; c2 = c;
    f.Init(&c, &c2);
    f.SetCurrI(ANTENNA_1, 7);
    bool same = true;
    for (uint8_t k = 0; k < f.Cnt(ANTENNA_1); k++) { same = same && (f.CurrKHz(ANTENNA_1) == f.CurrKHz(ANTENNA_2)); f.HopToNext(); }
    check("one frame per radio, no offset (diversity): both on the same channel", same);

    c.FrequencyBand = SETUP_FREQUENCY_BAND_868_MHZ; c.Num = 6; // dual band: 868 MHz and 2.4 GHz
    f.Init(&c, &c2);
    f.SetCurrI(ANTENNA_1, 4);
    f.SetCurrI(ANTENNA_2, 17);
    bool own = f.CurrI(ANTENNA_1) == 4 && f.CurrI(ANTENNA_2) == 17 && f.CurrKHz(ANTENNA_1) < 1000000 && f.CurrKHz(ANTENNA_2) > 2400000;
    f.SetCurrI(ANTENNA_1, 2);
    check("dual band: each goes through its own band's, one corrected leaves the other", own && f.CurrI(ANTENNA_2) == 17);
    for (uint8_t k = 0; k < 7; k++) f.HopToNext();
    check("  and each round has its own length", f.CurrI(ANTENNA_1) == 3 && f.CurrI(ANTENNA_2) == 0);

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
