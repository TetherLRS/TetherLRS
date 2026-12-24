//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the channels and the hop sequences (src/common/fhss.h): the channels inside their bands and further apart
// than the signal is wide, the sequences for every band, plan, ortho and WiFi channel, with a key and without, and the
// register value of each chip. Run with test/run_tests.sh.
#include <cstdio>
#include <cstring>
#include <cmath>
#include <set>
#include <vector>
#define DEVICE_HAS_SX126x
#include "common_types.h"
#include "modes.h"
#include "fhss.h"
extern "C" {
#include "thirdparty/monocypher/src/monocypher.c"
}

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-116s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}


static void channels(const char* name, const tFhssChannels& c, double from_mhz, double to_mhz, int wide_khz)
{
    char s[160];
    int least = 1000000;
    bool inside = true;
    for (int i = 0; i < c.num; i++) {
        if (c.khz(i) - wide_khz / 2.0 < from_mhz * 1000 || c.khz(i) + wide_khz / 2.0 > to_mhz * 1000) inside = false;
        for (int j = i + 1; j < c.num; j++) {
            int khz = abs((int)c.khz(i) - (int)c.khz(j));
            if (khz < least) least = khz;
        }
    }
    snprintf(s, sizeof(s), "%s: %u channels of %d kHz, inside %.2f-%.2f MHz, the closest two %d kHz apart", name, c.num, wide_khz, from_mhz, to_mhz, least);
    check(s, inside && least >= wide_khz);
}


static tFhssGlobalConfig config(uint8_t band, uint8_t plan, uint8_t mode, uint32_t seed)
{
    tFhssGlobalConfig c = {};
    c.FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)band;
    c.Plan = plan;
    c.Num = fhss_num(band, plan, mode);
    c.Seed = seed;
    c.Ortho = ORTHO_NONE;
    c.Except = EXCEPT_NONE;
    c.BindScan_mask = 0x3F;
    return c;
}


// goes through many seeds; the sequence of a configuration must be right in each
struct tSeen { bool repeats = false; bool bind = false; bool wrong_num = false; int beside = 0; std::vector<int> used; };

static tSeen sequences(tFhssGlobalConfig c, int num_expected)
{
    tSeen seen;
    const tFhssChannels& ch = (c.Plan == FHSS_PLAN_DEFAULT) ? fhss_band[c.FrequencyBand].channels : (c.Plan == FHSS_PLAN_CUSTOM) ? fhss_custom : fhss_plan[c.Plan];
    seen.used.assign(ch.num, 0);
    for (uint32_t seed = 0; seed < 5000; seed++) {
        c.Seed = seed * 13;
        tFhssSequence q;
        q.Init(&c);
        if (q.Cnt() != num_expected) seen.wrong_num = true;
        std::set<int> once;
        for (int i = 0; i < q.Cnt(); i++) {
            int k = q.Channel(i);
            if (!once.insert(k).second) seen.repeats = true;
            if (c.Plan == FHSS_PLAN_DEFAULT && k == fhss_band[c.FrequencyBand].bind_channel) seen.bind = true;
            if (i > 0 && abs(k - q.Channel(i - 1)) <= 1) seen.beside++;
            seen.used[k]++;
        }
    }
    return seen;
}


static bool registers(uint32_t (*reg)(uint32_t), double hz_per_step, uint32_t from_khz, uint32_t to_khz)
{
    for (uint32_t khz = from_khz; khz <= to_khz; khz += 5) {
        if (reg(khz) != (uint32_t)(khz * 1000.0 / hz_per_step + 1e-6)) { printf("    %u kHz: %u\n", khz, reg(khz)); return false; }
    }
    return true;
}


int main(void)
{
    char s[160];

    channels("2.4 GHz", fhss_band[SETUP_FREQUENCY_BAND_2P4_GHZ].channels, 2400, 2483.5, 813);
    channels("915 MHz FCC", fhss_band[SETUP_FREQUENCY_BAND_915_MHZ_FCC].channels, 902, 928, 500);
    channels("868 MHz", fhss_band[SETUP_FREQUENCY_BAND_868_MHZ].channels, 863, 868.6, 500);
    channels("433 MHz", fhss_band[SETUP_FREQUENCY_BAND_433_MHZ].channels, 433.05, 434.79, 500);
    channels("70 cm ham", fhss_band[SETUP_FREQUENCY_BAND_70_CM_HAM].channels, 430, 450, 500);
    channels("866 MHz IN", fhss_band[SETUP_FREQUENCY_BAND_866_MHZ_IN].channels, 865, 867.3, 500);
    channels("868 EU LoRa", fhss_plan[FHSS_PLAN_868_EU_LORA], 863, 868.6, 500);
    channels("868 EU FSK", fhss_plan[FHSS_PLAN_868_EU_FSK], 863, 869.2, 250);
    channels("869 LR", fhss_plan[FHSS_PLAN_869_LR], 869.4, 869.65, 125);

    //-- sequences

    struct { const char* name; uint8_t band; } bands[] = {
        { "2.4 GHz", SETUP_FREQUENCY_BAND_2P4_GHZ }, { "915 MHz FCC", SETUP_FREQUENCY_BAND_915_MHZ_FCC }, { "868 MHz", SETUP_FREQUENCY_BAND_868_MHZ },
        { "433 MHz", SETUP_FREQUENCY_BAND_433_MHZ }, { "70 cm ham", SETUP_FREQUENCY_BAND_70_CM_HAM }, { "866 MHz IN", SETUP_FREQUENCY_BAND_866_MHZ_IN },
    };
    for (auto& b : bands) {
        for (uint8_t mode : { MODE_MEDIUM, MODE_LONG }) {
            int num = fhss_num(b.band, FHSS_PLAN_DEFAULT, mode);
            int usable = fhss_band[b.band].channels.num - 1;
            tSeen r = sequences(config(b.band, FHSS_PLAN_DEFAULT, mode, 0), num);
            int least = 1 << 30, most = 0;
            for (int k = 0; k < usable + 1; k++) {
                if (k == fhss_band[b.band].bind_channel) continue;
                if (r.used[k] < least) least = r.used[k];
                if (r.used[k] > most) most = r.used[k];
            }
            snprintf(s, sizeof(s), "%s, mode %u: %d of %d, none twice, not the bind channel, each used within 20 %% of the others' mean (%d-%d)", b.name, mode, num, usable, least, most);
            double mean = 5000.0 * num / usable; // over the seeds; the channels at the ends have one neighbour, and are taken a bit more
            check(s, !r.repeats && !r.bind && !r.wrong_num && num <= usable && most < 1.2 * mean && least > 0.8 * mean);
            if (usable >= 3 * num) check("    never beside the one before", r.beside == 0);
        }
    }
    for (uint8_t plan : { FHSS_PLAN_868_EU_LORA, FHSS_PLAN_868_EU_FSK, FHSS_PLAN_869_LR }) {
        int num = fhss_plan[plan].num;
        tSeen r = sequences(config(SETUP_FREQUENCY_BAND_868_MHZ, plan, MODE_LONG_EU, 0), num);
        snprintf(s, sizeof(s), "EU plan %u: all %d channels in each round, as the 100 s an hour of each need", plan, num);
        check(s, !r.repeats && !r.wrong_num);
    }
    {   // what sorts the two ends of a link: the same seed, the same sequence
        tFhssGlobalConfig c = config(SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_FAST, 0xBEEF);
        tFhssSequence a, b;
        a.Init(&c); b.Init(&c);
        bool same = true;
        for (int i = 0; i < a.Cnt(); i++) same &= (a.KHz(i) == b.KHz(i));
        c.Seed++;
        b.Init(&c);
        int differ = 0;
        for (int i = 0; i < a.Cnt(); i++) differ += (a.KHz(i) != b.KHz(i));
        check("the same seed gives the same sequence, the next seed another", same && differ > a.Cnt() / 2);
    }

    //-- with a key: the channels and their order are its own, and every round has another order

    uint8_t key[32], key2[32];
    for (int i = 0; i < 32; i++) { key[i] = 7 * i + 1; key2[i] = key[i]; }
    key2[31] ^= 1;
    for (auto& b : bands) {
        tFhssGlobalConfig c = config(b.band, FHSS_PLAN_DEFAULT, MODE_FAST, 0xBEEF);
        tFhssSequence q, same, other;
        q.Init(&c, key); same.Init(&c, key); other.Init(&c, key2);
        int n = q.Cnt();
        bool all = true, alike = true, bind = false;
        int moved = 0, differ = 0;
        std::vector<std::vector<int>> at(n, std::vector<int>(n, 0)); // place, channel
        const int ROUNDS = 20000;
        std::vector<int> last(n, -1);
        for (uint32_t r = 0; r < ROUNDS; r++) {
            uint32_t round = r + 0xFFFFFF00u; // through the wrap of the number
            std::set<int> once;
            for (int i = 0; i < n; i++) {
                int k = q.At(round, i);
                once.insert(k);
                at[i][k]++;
                if (same.At(round, i) != k) alike = false;
                if (other.At(round, i) != k) differ++;
                if (last[i] >= 0 && last[i] != k) moved++;
                last[i] = k;
                if (q.Channel(k) == fhss_band[b.band].bind_channel) bind = true;
            }
            if ((int)once.size() != n) all = false;
        }
        int least = ROUNDS, most = 0;
        for (auto& row : at) for (int v : row) { if (v < least) least = v; if (v > most) most = v; }
        double mean = (double)ROUNDS / n;
        snprintf(s, sizeof(s), "%s, a key: all %d channels in every round, at each place as often as any other (%d-%d)", b.name, n, least, most);
        check(s, all && !bind && least > mean - 5 * sqrt(mean) && most < mean + 5 * sqrt(mean));
        check("    another order each round, both ends the same, another key another order", alike && moved > 0.9 * (ROUNDS - 1) * (n - 1) && differ > 0.7 * ROUNDS * (n - 1));
    }
    for (uint8_t plan : { FHSS_PLAN_868_EU_LORA, FHSS_PLAN_868_EU_FSK }) { // 100 ms of pause on a channel, whatever the order
        tFhssGlobalConfig c = config(SETUP_FREQUENCY_BAND_868_MHZ, plan, MODE_LONG_EU, 1);
        tFhssSequence q;
        q.Init(&c, key);
        int n = q.Cnt(), least = 1000;
        std::vector<int> last(n, -1000);
        std::set<std::vector<int>> orders;
        for (int r = 0; r < 5000; r++) {
            std::vector<int> o;
            for (int i = 0; i < n; i++) {
                int k = q.At(r, i);
                o.push_back(k);
                if (r * n + i - last[k] < least) least = r * n + i - last[k];
                last[k] = r * n + i;
            }
            orders.insert(o);
        }
        snprintf(s, sizeof(s), "EU plan %u, a key: %d hops at least before a channel comes again, %d orders in 5000 rounds", plan, least, (int)orders.size());
        check(s, least > n * 2 / 3 - 1 && orders.size() > 30);
    }

    //-- ortho, a WiFi channel left out

    for (auto& b : bands) {
        std::set<int> of[3];
        bool full = true;
        for (int o = 0; o < 3; o++) {
            tFhssGlobalConfig c = config(b.band, FHSS_PLAN_DEFAULT, MODE_FAST, 77);
            c.Ortho = ORTHO_1_3 + o;
            for (uint32_t seed = 0; seed < 50; seed++) {
                c.Seed = seed;
                tFhssSequence q; q.Init(&c);
                if (q.Cnt() < 8) full = false;
                for (int i = 0; i < q.Cnt(); i++) of[o].insert(q.Channel(i));
            }
        }
        bool apart = true;
        for (int k : of[0]) if (of[1].count(k) || of[2].count(k)) apart = false;
        for (int k : of[1]) if (of[2].count(k)) apart = false;
        bool wide = (fhss_band[b.band].channels.num >= 30);
        snprintf(s, sizeof(s), "%s: %s", b.name, (wide) ? "the three orthos share no channel, 8 or more in each" : "too narrow for ortho, it does nothing");
        check(s, (wide) ? (apart && full) : !apart);
    }
    struct { uint8_t except; uint32_t khz; } wifi[] = { { EXCEPT_2P4_GHZ_WIFIBAND_1, 2412000 }, { EXCEPT_2P4_GHZ_WIFIBAND_6, 2437000 }, { EXCEPT_2P4_GHZ_WIFIBAND_11, 2462000 }, { EXCEPT_2P4_GHZ_WIFIBAND_13, 2472000 } };
    for (auto& w : wifi) {
        bool clear = true, full = true;
        for (uint8_t ortho = ORTHO_NONE; ortho <= ORTHO_3_3; ortho++) {
            tFhssGlobalConfig c = config(SETUP_FREQUENCY_BAND_2P4_GHZ, FHSS_PLAN_DEFAULT, MODE_FAST, 5);
            c.Except = w.except; c.Ortho = ortho;
            tFhssSequence q; q.Init(&c);
            if (q.Cnt() < ((ortho) ? 17 : 24)) full = false;
            for (int i = 0; i < q.Cnt(); i++) if (abs((int)q.KHz(i) - (int)w.khz) <= 11000) clear = false;
        }
        snprintf(s, sizeof(s), "2.4 GHz without the WiFi channel at %u MHz: none within 11 MHz, 24 hops left, 17 with ortho", w.khz / 1000);
        check(s, clear && full);
    }
    {   // WiFi is on 2.4 GHz only
        tFhssGlobalConfig c = config(SETUP_FREQUENCY_BAND_915_MHZ_FCC, FHSS_PLAN_DEFAULT, MODE_MEDIUM, 5);
        tFhssSequence a, b;
        a.Init(&c); c.Except = EXCEPT_2P4_GHZ_WIFIBAND_6; b.Init(&c);
        bool same = (a.Cnt() == b.Cnt());
        for (int i = 0; i < a.Cnt(); i++) same &= (a.KHz(i) == b.KHz(i));
        check("915 MHz: a WiFi channel changes nothing", same);
    }

    //-- custom plan

    {
        uint8_t n = fhss_custom_plan_set(869000, 2000, 500);
        check("custom, 2 MHz around 869 MHz, 500 kHz wide: 4 channels, 868.25-869.75", n == 4 && fhss_custom.khz(0) == 868250 && fhss_custom.khz(3) == 869750);
        tSeen r = sequences(config(SETUP_FREQUENCY_BAND_868_MHZ, FHSS_PLAN_CUSTOM, MODE_MEDIUM, 0), 4);
        check("  all in use", !r.repeats && !r.wrong_num);
        check("  a span less than one channel: one, at the centre", fhss_custom_plan_set(869525, 250, 500) == 1 && fhss_custom.khz(0) == 869525);
        check("  a wide one: no more than a sequence holds", fhss_custom_plan_set(2440000, 65000, 800) == FHSS_MAX_NUM);
    }

    //-- registers, as the data sheets give them

    check("SX126x: 32 MHz / 2^25 a step", registers(sx126x_freq_reg, 32e6 / (1 << 25), 430000, 960000));
    check("SX127x: 32 MHz / 2^19", registers(sx127x_freq_reg, 32e6 / (1 << 19), 430000, 960000));
    check("SX128x: 52 MHz / 2^18", registers(sx128x_freq_reg, 52e6 / (1 << 18), 2400000, 2500000));
    check("LR11xx, LR20xx: 1 Hz, both bands", registers(lr_freq_reg, 1.0, 430000, 960000) && registers(lr_freq_reg, 1.0, 2400000, 2500000));

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
