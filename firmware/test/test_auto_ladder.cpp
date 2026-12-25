//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the Mode = auto ladder (src/common/auto_ladder.h): the dB arithmetic, the bands' path loss, which
// (band, mode) steps the ladder keeps, the base mode; and when it changes the step. Run with test/run_tests.sh.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <cstdint>
#include "setup_types.h"
#include "auto_ladder.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-76s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

// a ladder from one or two bands' modes, each mode at its power, as mode_auto_ladder() in tx_mode_auto.h builds it
struct tBand { uint8_t band; uint16_t modes; int8_t power_dbm; int8_t lr_power_dbm; };

static uint8_t build(const tBand* bands, uint8_t nb, uint8_t band_low, tAutoStep* steps)
{
    tAutoStep all[2 * MODE_AUTO];
    uint8_t n = 0;
    for (uint8_t k = 0; k < nb; k++) {
        for (uint8_t m = 0; m < MODE_AUTO; m++) {
            if (!(bands[k].modes & (1 << m))) continue;
            int8_t p = (m == MODE_XLONG_EU) ? bands[k].lr_power_dbm : bands[k].power_dbm;
            tAutoStep st = { bands[k].band, m, mode_rate_hz(m), (int16_t)(p - mode_sensitivity_dbm(m, bands[k].band) - band_offset_db(bands[k].band, band_low)) };
            auto_ladder_add(all, &n, st);
        }
    }
    return auto_ladder_front(all, n, steps);
}

static bool is(const tAutoStep& s, uint8_t band, uint8_t mode) { return s.band == band && s.mode == mode; }

#define B(m) (1 << (m))
#define B2P4 SETUP_FREQUENCY_BAND_2P4_GHZ
#define B868 SETUP_FREQUENCY_BAND_868_MHZ

// A link along the ladder, for so long: signal tells the margin of the first step at a time, clean how many of 100 frames
// others let through in a step
struct tRun
{
    tAutoStep st[2 * MODE_AUTO];
    uint8_t num;
    tAutoMode mode;
    int at; // the step in use
    double t; // s
    int ups, downs;
    int bad; // cycles in a row without margin, the most
    int lowest, highest; // steps on the way
    double at_s[2 * MODE_AUTO]; // in each

    void Init(const tAutoStep* steps, uint8_t n, int from)
    {
        num = n;
        for (uint8_t i = 0; i < n; i++) st[i] = steps[i];
        at = from;
        t = 0;
        mode.Init();
        Clear();
    }

    void Clear(void) { ups = downs = bad = 0; lowest = highest = at; for (auto& s : at_s) s = 0; }

    void Go(double seconds, std::function<double(double)> signal, std::function<int(int)> clean = nullptr, double noise = 1)
    {
        double from = t;
        int run = 0;
        while (t < from + seconds) {
            uint16_t period_ms = mode_table[st[at].mode].period_ms;
            double margin = signal(t - from) + st[at].budget - st[0].budget + noise * (rand() % 201 - 100) / 100.0;
            bool ok = (margin > 0 && (!clean || rand() % 100 < clean(at)));
            run = (margin > 0) ? 0 : run + 1;
            if (run > bad) bad = run;
            t += period_ms / 1000.0;
            at_s[at] += period_ms / 1000.0;
            if (!mode.Cycle(period_ms, ok, floor(margin))) continue;
            tAutoStep there;
            if (!mode.Decide(st, num, nullptr, 0, st[at], &there)) continue;
            int to = 0;
            while (st[to].mode != there.mode || st[to].band != there.band) to++;
            if (to < at) ups++; else downs++;
            at = to;
            if (at > lowest) lowest = at;
            if (at < highest) highest = at;
            t += 0.05; // the change
        }
    }
};


int main(void)
{
    check("10 log10 to the nearest dB: 1 mW is 0 dBm", db_from_x100(100) == 0);
    check("  10 mW 10 dBm, 25 mW 14 dBm, 100 mW 20 dBm", db_from_x100(1000) == 10 && db_from_x100(2500) == 14 && db_from_x100(10000) == 20);
    check("  500 mW 27 dBm, 1 W 30 dBm, 2 W 33 dBm", db_from_x100(50000) == 27 && db_from_x100(100000) == 30 && db_from_x100(200000) == 33);
    check("2.4 GHz loses 9 dB over 868 MHz, 9 over 915", band_offset_db(B2P4, B868) == 9 && band_offset_db(B2P4, SETUP_FREQUENCY_BAND_915_MHZ_FCC) == 9);
    check("  868 MHz 6 over 433 MHz; the lower band loses nothing", band_offset_db(B868, SETUP_FREQUENCY_BAND_433_MHZ) == 6 && band_offset_db(B868, B2P4) == 0 && band_offset_db(B868, B868) == 0);

    tAutoStep st[2 * MODE_AUTO];

    // an SX1262 or an LR1121 on 868 MHz, free region, all at 20 dBm
    const uint16_t lr11_868 = B(MODE_MEDIUM) | B(MODE_LONG) | B(MODE_FAST_FSK) | B(MODE_LONG_7X) | B(MODE_LONG_PLUS) | B(MODE_XLONG);
    tBand one[1] = { { B868, lr11_868, 20, 20 } };
    uint8_t n = build(one, 1, B868, st);
    check("one band: Fast, Medium, Long, Long+, XLong", n == 5 && is(st[0], B868, MODE_FAST_FSK) && is(st[1], B868, MODE_MEDIUM) &&
          is(st[2], B868, MODE_LONG) && is(st[3], B868, MODE_LONG_PLUS) && is(st[4], B868, MODE_XLONG));
    check("  Long 7x gives nothing for its rate", n == 5);

    // the same LR1121 with RF Band 2 = 2.4 GHz: Fast at 868 beats 2.4 GHz at every rate
    tBand two[2] = { { B868, lr11_868, 20, 20 }, { B2P4, B(MODE_FAST) | B(MODE_MEDIUM) | B(MODE_LONG), 20, 20 } };
    n = build(two, 2, B868, st);
    bool any_2p4 = false;
    for (uint8_t i = 0; i < n; i++) if (st[i].band == B2P4) any_2p4 = true;
    check("LR1121, 868 MHz and 2.4 GHz, free region: 2.4 GHz never pays", n == 5 && !any_2p4);

    // an LR2021 with Turbo on 2.4 GHz: the fastest step is there
    tBand lr20[2] = { { B868, lr11_868, 20, 20 }, { B2P4, B(MODE_FAST) | B(MODE_MEDIUM) | B(MODE_LONG) | B(MODE_TURBO), 20, 20 } };
    n = build(lr20, 2, B868, st);
    check("LR2021: Turbo on 2.4 GHz on top, then the 868 MHz steps", n == 6 && is(st[0], B2P4, MODE_TURBO) && is(st[1], B868, MODE_FAST_FSK));

    // the fast modes: what is slower and reaches no further than the one before it is left out
    const uint16_t all_2p4 = B(MODE_TURBO_PLUS) | B(MODE_TURBO) | B(MODE_FAST_PLUS) | B(MODE_FAST) | B(MODE_MEDIUM) | B(MODE_LONG);
    tBand plus[2] = { { B2P4, all_2p4, 20, 20 }, { B868, (uint16_t)(lr11_868 | B(MODE_FAST_PLUS)), 20, 20 } };
    n = build(plus, 1, B2P4, st);
    check("2.4 GHz with all of them: Turbo+, Turbo, Fast, Medium, Long", n == 5 && is(st[0], B2P4, MODE_TURBO_PLUS) && is(st[1], B2P4, MODE_TURBO) &&
          is(st[2], B2P4, MODE_FAST) && is(st[4], B2P4, MODE_LONG));
    n = build(&plus[1], 1, B868, st);
    check("868 MHz: Fast+ and Fast first", n == 6 && is(st[0], B868, MODE_FAST_PLUS) && is(st[1], B868, MODE_FAST_FSK) && is(st[2], B868, MODE_MEDIUM));

    // the EU region: 868 MHz only Fast, Long and XLong at 14 dBm (XLong 27 dBm), 2.4 GHz at 18 dBm
    tBand eu[2] = { { B868, B(MODE_FAST_FSK) | B(MODE_LONG_EU) | B(MODE_XLONG_EU), 14, 27 }, { B2P4, B(MODE_FAST) | B(MODE_MEDIUM) | B(MODE_LONG), 18, 18 } };
    n = build(eu, 2, B868, st);
    check("EU: Fast, then Long on 2.4 GHz, Long, XLong", n == 4 && is(st[0], B868, MODE_FAST_FSK) && is(st[1], B2P4, MODE_LONG) &&
          is(st[2], B868, MODE_LONG_EU) && is(st[3], B868, MODE_XLONG_EU));

    // equal rate and budget on both bands: RF Band, added first, stays first
    tBand same[2] = { { B868, B(MODE_LONG), 20, 20 }, { SETUP_FREQUENCY_BAND_866_MHZ_IN, B(MODE_LONG), 20, 20 } };
    n = build(same, 2, SETUP_FREQUENCY_BAND_866_MHZ_IN, st);
    check("a tie keeps the band added first", n == 1 && st[0].band == B868);

    check("base mode: Long where there is one", mode_auto_base(lr11_868) == MODE_LONG);
    check("  the EU's on 868 MHz, not Fast", mode_auto_base(B(MODE_FAST_FSK) | B(MODE_LONG_EU) | B(MODE_XLONG_EU)) == MODE_LONG_EU);
    check("  an SX127x has Long 7x", mode_auto_base(B(MODE_LONG_7X)) == MODE_LONG_7X);

    //-- a bind with a receiver of another chip
    const uint16_t sx128 = B(MODE_TURBO_PLUS) | B(MODE_TURBO) | B(MODE_FAST) | B(MODE_MEDIUM) | B(MODE_LONG) | B(MODE_AUTO);
    const uint16_t lr11 = B(MODE_FAST_PLUS) | B(MODE_FAST) | B(MODE_MEDIUM) | B(MODE_LONG) | B(MODE_AUTO);
    check("a mode both have stays", mode_nearest(MODE_MEDIUM, sx128 & lr11) == MODE_MEDIUM && mode_nearest(MODE_AUTO, sx128 & lr11) == MODE_AUTO);
    check("  else the next slower one", mode_nearest(MODE_FAST_PLUS, sx128 & lr11) == MODE_FAST && mode_nearest(MODE_TURBO_PLUS, lr11) == MODE_FAST_PLUS);
    check("  or the base, a fixed one never gets auto", mode_nearest(MODE_XLONG, lr11) == MODE_LONG && mode_nearest(MODE_AUTO, B(MODE_LONG_7X)) == MODE_LONG_7X);

    //-- the changes: Turbo+, Turbo, Fast, Medium and Long on 2.4 GHz

    char text[120];
    n = build(plus, 1, B2P4, st);
    tRun r;
    r.Init(st, n, 4);
    r.Go(1.4, [](double) { return 30.0; });
    check("a strong signal: straight to the fastest step, in little more than a second", r.at == 0 && r.ups == 1);

    r.Init(st, n, 4);
    r.Go(10, [](double) { return 7.0; });
    check("7 dB in the fastest one are not enough: it stays one below", r.at == 1 && r.ups == 1 && !r.downs);

    bool held = true;
    int most = 0;
    for (int slope : { 1, 2, 5, 10, 20, 40 }) {
        for (int rep = 0; rep < 50; rep++) {
            r.Init(st, n, 0);
            r.Go(3, [](double) { return 30.0; });
            r.Go(28.0 / slope, [&](double t) { return 30 - slope * t; }); // to 10 dB over what Long needs
            r.Go(3, [](double) { return 2.0; });
            if (r.bad > 1 || r.at == 0) held = false;
            if (r.bad > most) most = r.bad;
        }
    }
    snprintf(text, sizeof(text), "a signal that falls by 1 to 40 dB a second: the step down is in time (%d)", most);
    check(text, held);

    r.Init(st, n, 0);
    r.Go(3, [](double) { return 30.0; });
    r.Clear();
    r.Go(0.35, [](double) { return 1.0; });
    check("a signal that is suddenly weak: down at once, to a step with margin", r.at > 0 && r.downs == 1);

    r.Init(st, n, 0);
    r.Go(120, [](double t) { return 9 + 4 * sin(t); }, nullptr, 3);
    snprintf(text, sizeof(text), "a signal that wavers about the limit: %d changes in two minutes", r.ups + r.downs);
    check(text, r.ups + r.downs <= 12);

    r.Init(st, n, 0);
    r.Go(30, [](double) { return 30.0; }, [](int) { return 60; });
    check("strong, 40 of 100 frames lost to others: it stays fast", r.at == 0 && !r.downs);

    r.Init(st, n, 4);
    r.Go(3, [](double) { return 30.0; }, [](int) { return 80; });
    check("  and goes up all the same with 20 of 100 lost", r.at == 0);

    r.Init(st, n, 0);
    r.Go(6, [](double) { return 9.0; }, [](int i) { return (i < 2) ? 60 : 97; });
    r.Clear();
    r.Go(120, [](double) { return 9.0; }, [](int i) { return (i < 2) ? 60 : 97; });
    snprintf(text, sizeof(text), "the same losses with little margin: down to where they end, %.0f %% of the time", 100 * r.at_s[2] / 120);
    check(text, r.at_s[2] > 110);

    // what sends in pulses: a short frame fits in between, a long one does not
    r.Init(st, n, 4);
    r.Go(3, [](double) { return 25.0; }, [](int i) { return 80 - 15 * i; });
    check("the longer the frame the more are lost: to the fastest in 3 s", r.at == 0);
    r.Clear();
    r.Go(120, [](double) { return 12.0; }, [](int i) { return 70 - 15 * i; });
    snprintf(text, sizeof(text), "  and poor there too: it stays, %.0f %% of the time", 100 * r.at_s[0] / 120);
    check(text, r.at_s[0] > 110);

    // one that is as loud as the noise: only slower modes hear through it
    r.Init(st, n, 0);
    r.Go(6, [](double) { return 40.0; }, [](int i) { return (i < 3) ? 3 : 90; });
    r.Clear();
    r.Go(120, [](double) { return 40.0; }, [](int i) { return (i < 3) ? 3 : 90; });
    snprintf(text, sizeof(text), "strong, and nothing gets through but in slow modes: there %.0f %% of the time", 100 * (r.at_s[3] + r.at_s[4]) / 120);
    check(text, r.at_s[3] + r.at_s[4] > 105);

    // the hold ends when the signal is another one
    r.Init(st, n, 4);
    r.Go(100, [](double) { return 11.0; }, [](int i) { return (i < 4) ? 5 : 90; });
    r.Go(4, [](double) { return 30.0; });
    check("a try for nothing with a poor signal does not hold up one with a good one", r.at == 0);

    r.Init(st, n, 4);
    r.Go(100, [](double) { return 11.0; }, [](int i) { return (i < 4) ? 5 : 80; });
    r.Go(4, [](double) { return 11.0; });
    check("  nor when others disturbed and stopped", r.at == 0);

    r.Init(st, n, 4);
    r.Go(120, [](double) { return 40.0; }, [](int i) { return (i < 2) ? 20 : 97; });
    snprintf(text, sizeof(text), "steps where most is lost: tried %d times in two minutes, ever more rarely", r.ups);
    check(text, r.ups >= 2 && r.ups <= 12);

    // two bands, 2.4 GHz never pays by the signal. Now somebody sends on 868 MHz all the time
    {
        tBand both[2] = { { B868, lr11_868, 20, 20 }, { B2P4, all_2p4 & ~B(MODE_TURBO) & ~B(MODE_TURBO_PLUS), 20, 20 } };
        tAutoStep all[2 * MODE_AUTO], low[2 * MODE_AUTO], high[2 * MODE_AUTO];
        uint8_t all_n = build(both, 2, B868, all), low_n = build(both, 1, B868, low), high_n = build(&both[1], 1, B868, high);
        tAutoMode mode;
        mode.Init();
        tAutoStep here = low[2];
        double t = 0, on_high = 0;
        while (t < 120) {
            uint16_t ms = mode_table[here.mode].period_ms;
            bool ok = (rand() % 100 < ((here.band == B868) ? 25 : 98));
            t += ms / 1000.0;
            if (t > 20 && here.band == B2P4) on_high += ms / 1000.0;
            if (!mode.Cycle(ms, ok, 30 + here.budget - low[0].budget)) continue;
            tAutoStep to;
            bool on_low = (here.band == B868);
            if (mode.Decide(all, all_n, (on_low) ? high : low, (on_low) ? high_n : low_n, here, &to)) here = to;
        }
        snprintf(text, sizeof(text), "868 MHz is full: over to 2.4 GHz, %.0f %% of the time", on_high);
        check(text, on_high > 85);
    }

    r.Init(st, n, 4);
    r.Go(20, [](double) { return -10.0; }, nullptr);
    check("the slowest step stays where it is", r.at == 4 && !r.ups && !r.downs);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
