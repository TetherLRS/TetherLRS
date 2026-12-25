//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the choice between two antennas (src/common/diversity.h): on a path where each antenna's gain wanders and
// each hop fades, the frames lost are held against one antenna alone and against who knows which one is better just then.
// Run with test/run_tests.sh.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include "../src/common/diversity.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

struct tPath {
    double margin_db; // over the sensitivity, on average
    double wander_db; // of each antenna, as the vehicle turns
    double wander_s;
    double direct; // times the power that comes by other ways: 0 fades most
    double worse_db; // the second antenna
    double hit; // so often somebody else transmits
};

struct tLost { double one, chosen, known; }; // %

static tLost run(const tPath& p, uint16_t cycle_ms, bool one_radio, double seconds = 2000)
{
    std::mt19937 rnd(1);
    std::normal_distribution<double> normal(0, 1);
    std::uniform_real_distribution<double> uniform(0, 1);
    tAntennaChoice choice;
    choice.Init(cycle_ms);
    double gain[2] = { 0, 0 };
    double keep = exp(-cycle_ms / (1000 * p.wander_s));
    uint32_t cycles = seconds * 1000 / cycle_ms;
    uint32_t one = 0, chosen = 0, known = 0;
    for (uint32_t i = 0; i < cycles; i++) {
        bool hit = uniform(rnd) < p.hit;
        bool heard[2];
        int8_t rssi[2];
        double mean[2];
        for (int a = 0; a < 2; a++) {
            gain[a] = keep * gain[a] + sqrt(1 - keep * keep) * normal(rnd) * p.wander_db;
            mean[a] = p.margin_db + gain[a] - a * p.worse_db;
            double x = sqrt(p.direct / (p.direct + 1)) + normal(rnd) * sqrt(0.5 / (p.direct + 1));
            double y = normal(rnd) * sqrt(0.5 / (p.direct + 1));
            double margin = mean[a] + 10 * log10(x * x + y * y + 1e-9);
            heard[a] = !hit && uniform(rnd) < 1 / (1 + exp(-2 * margin));
            rssi[a] = (heard[a]) ? lround(-105 + margin + normal(rnd)) : -128; // of one not heard: nothing to rely on
        }
        uint8_t antenna = choice.Antenna(); // chosen in the cycle before
        one += !heard[0];
        chosen += !heard[antenna];
        known += !heard[(mean[0] > mean[1]) ? 0 : 1];
        if (one_radio) choice.One(heard[antenna], rssi[antenna]); else choice.Both(heard[0], heard[1], rssi[0], rssi[1]);
    }
    return { 100. * one / cycles, 100. * chosen / cycles, 100. * known / cycles };
}

int main()
{
    char s[120];
    for (bool one_radio : { false, true }) {
        const char* what = (one_radio) ? "a switch" : "two radios";
        for (uint16_t ms : { 6, 20, 53, 120 }) {
            for (double margin : { 6., 12. }) {
                tLost l = run({ margin, 6, 1, 2, 0, 0 }, ms, one_radio);
                snprintf(s, sizeof(s), "%s, %u ms, %.0f dB: lost %.1f %%, one antenna %.1f, at best %.1f", what, ms, margin, l.chosen, l.one, l.known);
                // of what the better antenna can save at least three quarters with two radios, a third with a switch
                check(s, l.one - l.chosen > ((one_radio) ? 0.33 : 0.75) * (l.one - l.known));
            }
            tLost l = run({ 25, 2, 1, 2, 60, 0 }, ms, one_radio);
            snprintf(s, sizeof(s), "%s, %u ms, the second antenna is not there: lost %.2f %%", what, ms, l.chosen);
            check(s, l.chosen < l.one + 2);
            l = run({ 25, 2, 1, 2, 60, 0.2 }, ms, one_radio);
            snprintf(s, sizeof(s), "%s, %u ms, the same, and somebody hits one frame in 5: %.1f %%", what, ms, l.chosen);
            check(s, l.chosen < l.one + 4);
            l = run({ -60, 0.1, 1, 9, -120, 0 }, ms, one_radio, 60); // the first one is the one that hears nothing
            snprintf(s, sizeof(s), "%s, %u ms, the first antenna is not there: lost %.1f %%", what, ms, l.chosen);
            check(s, l.chosen < 4);
        }
    }

    // nothing is heard: both antennas get their share of every channel, whatever the number of hops
    for (bool one_radio : { false, true }) {
        bool ok = true;
        for (int hops = 1; hops <= 64; hops++) {
            tAntennaChoice choice;
            choice.Init(20);
            uint32_t second[64] = {};
            for (uint32_t i = 0; i < 400u * hops; i++) {
                second[i % hops] += choice.Antenna();
                if (one_radio) choice.One(false, -128); else choice.Both(false, false, -128, -128);
            }
            for (int h = 0; h < hops; h++) if (second[h] < 100 || second[h] > 300) ok = false;
        }
        check((one_radio) ? "a switch: without a link both antennas on every channel" : "two radios: without a link both antennas on every channel", ok);
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
