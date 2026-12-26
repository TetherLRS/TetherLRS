//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Mode = auto: the ladder of (band, mode) steps the Tx moves the link along
//*******************************************************
// A step is a mode on a band, with its frame rate and its link budget: the power the region allows there, less the
// mode's sensitivity and the band's extra path loss over the lower band. The ladder keeps, from the fastest down,
// only the steps that buy robustness for the rate they give up: each next one is slower and has a better budget.
#ifndef AUTO_LADDER_H
#define AUTO_LADDER_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include "modes.h"


typedef struct {
    uint8_t band; // SETUP_FREQUENCY_BAND_ENUM
    uint8_t mode; // MODE_ENUM
    uint8_t rate; // frames a second
    int16_t budget; // dB
} tAutoStep;


// 10 log10(x / 100) to the nearest dB, for x >= 100, without floats
int8_t db_from_x100(uint32_t x100)
{
    static const uint32_t half_db_up[40] = { // 100 * 10^((d + 0.5) / 10)
        112, 141, 178, 224, 282, 355, 447, 562, 708, 891, 1122, 1413, 1778, 2239, 2818, 3548, 4467, 5623, 7079, 8913,
        11220, 14125, 17783, 22387, 28184, 35481, 44668, 56234, 70795, 89125, 112202, 141254, 177828, 223872, 281838,
        354813, 446684, 562341, 707946, 891251 };
    int8_t db = 0;
    while (db < 40 && x100 >= half_db_up[db]) db++;
    return db;
}


uint16_t band_mhz(uint8_t band)
{
    switch (band) {
    case SETUP_FREQUENCY_BAND_915_MHZ_FCC: return 915;
    case SETUP_FREQUENCY_BAND_868_MHZ: return 868;
    case SETUP_FREQUENCY_BAND_433_MHZ: return 433;
    case SETUP_FREQUENCY_BAND_70_CM_HAM: return 435;
    case SETUP_FREQUENCY_BAND_866_MHZ_IN: return 866;
    }
    return 2440;
}


// false: two radios' bands have no edges of their own
bool band_edges(uint8_t band, uint32_t* const min_khz, uint32_t* const max_khz)
{
    switch (band) {
    case SETUP_FREQUENCY_BAND_2P4_GHZ: *min_khz = 2400000; *max_khz = 2483500; return true;
    case SETUP_FREQUENCY_BAND_915_MHZ_FCC: *min_khz = 902000; *max_khz = 928000; return true;
    case SETUP_FREQUENCY_BAND_868_MHZ: *min_khz = 863000; *max_khz = 870000; return true;
    case SETUP_FREQUENCY_BAND_866_MHZ_IN: *min_khz = 865000; *max_khz = 867000; return true;
    case SETUP_FREQUENCY_BAND_433_MHZ: *min_khz = 433050; *max_khz = 434790; return true;
    case SETUP_FREQUENCY_BAND_70_CM_HAM: *min_khz = 430000; *max_khz = 440000; return true;
    }
    return false;
}


// how far a plan can go from its centre to both sides
uint32_t plan_room(uint32_t centre_khz, uint32_t min_khz, uint32_t max_khz)
{
    if (centre_khz < min_khz || centre_khz > max_khz) return 0;
    return (centre_khz - min_khz < max_khz - centre_khz) ? centre_khz - min_khz : max_khz - centre_khz;
}


// what a band loses over a lower one on the same path, free space: 20 log10(f / f_low)
int8_t band_offset_db(uint8_t band, uint8_t band_low)
{
    uint32_t f = band_mhz(band);
    uint32_t f_low = band_mhz(band_low);
    if (f <= f_low) return 0;
    return db_from_x100((f * f * 100) / (f_low * f_low));
}


// a band's base mode, where Mode = auto starts and meets again: Long, or the one the band has closest to it
uint8_t mode_auto_base(uint16_t modes)
{
    const uint8_t order[] = { MODE_LONG, MODE_LONG_7X, MODE_LONG_EU, MODE_LONG_PLUS, MODE_MEDIUM, MODE_XLONG, MODE_FAST_FSK };
    for (uint8_t i = 0; i < sizeof(order); i++) {
        if (modes & (1 << order[i])) return order[i];
    }
    return MODE_LONG;
}


// the mode, or where it is not among these the next slower one, else the base
uint8_t mode_nearest(uint8_t mode, uint16_t modes)
{
    for (uint8_t m = mode; m < MODE_NUM; m++) {
        if (m == MODE_AUTO && mode != MODE_AUTO) break; // it was fixed, and stays so
        if (modes & (1 << m)) return m;
    }
    return mode_auto_base(modes);
}


// adds a candidate step, keeping them in order: rate down, then budget down; among equals the first added stays first
void auto_ladder_add(tAutoStep* const all, uint8_t* const n, tAutoStep st)
{
    uint8_t i = *n;
    while (i > 0 && (all[i-1].rate < st.rate || (all[i-1].rate == st.rate && all[i-1].budget < st.budget))) {
        all[i] = all[i-1];
        i--;
    }
    all[i] = st;
    (*n)++;
}


// the ladder from the ordered candidates: each step kept has a better budget than the faster one before it
uint8_t auto_ladder_front(const tAutoStep* const all, uint8_t n, tAutoStep* const steps)
{
    uint8_t num = 0;
    for (uint8_t i = 0; i < n; i++) {
        if (num == 0 || all[i].budget > steps[num - 1].budget) steps[num++] = all[i];
    }
    return num;
}


// The changes. A block of some cycles is judged at a time. A change costs no more than a few cycles (link_move.h), so it
// takes little to try one:
//   - the signal gets weak: down at once, to a mode that holds also when it goes on falling as it does
//   - a faster mode has had margin enough for a second: up. Frames may be lost here all the same, then it is the doing of
//     others, and what they send hits a shorter frame less
//   - many frames are lost, and it is not clear why: a slower mode is tried, or the other band, first where the signal is
//     strong
// The last two are tries: a moment later what the mode brings is held against what the one before did. If that was more
// it goes back, and the next try takes another mode. Each next one waits twice as long, down once all were tried.

#define AUTO_BLOCK_MS          100
#define AUTO_BLOCK_CYCLES      4
#define AUTO_BLOCKS            10
#define AUTO_FALL_DB           4 // less in two blocks is no fall, it wavers

#define AUTO_DOWN_MARGIN_DB    5 // less than this over the mode's sensitivity, now or soon: down,
#define AUTO_DOWN_TO_DB        8 // to the fastest mode that would still have so much then
#define AUTO_UP_MARGIN_DB      10 // so much in a faster mode,
#define AUTO_UP_POOR_DB        6 // or so much while many are lost here,
#define AUTO_UP_MS             1000 // so long
#define AUTO_UP_CYCLES         12

#define AUTO_POOR_OK           75 // fewer than so many of 100 cycles good is poor, over at least
#define AUTO_POOR_MS           300
#define AUTO_POOR_CYCLES       16
#define AUTO_STRONG_DB         15 // with this margin a slower mode hardly helps: it has to be worse, for longer
#define AUTO_STRONG_OK         35
#define AUTO_STRONG_MS         1000
#define AUTO_STRONG_CYCLES     32

#define AUTO_TRY_MS            500 // shows what a mode brings
#define AUTO_TRY_CYCLES        12
#define AUTO_TRY_HOPELESS      8 // so many times less: it is not worth the wait
#define AUTO_TRY_WORTH         700000UL // of a frame, see worth(): with 11 % lost
#define AUTO_HOLD_MS           2000 // after a change before the next one up, or after tries for nothing
#define AUTO_HOLD_DOUBLED      5 // to 64 s
#define AUTO_FAILED_MAX        200
#define AUTO_HOLD_DB           8 // or until the signal changed that much, or others stopped to disturb:
#define AUTO_CLEAN_OK          97 // at least so many good, twice as long as before the last try
#define AUTO_LOSSY_OK          85 // below this a try costs little:
#define AUTO_HOLD_LOSSY        2 // doubled so often at most
#define AUTO_PROVEN_MS         10000 // a change that lasts so long was right


class tAutoMode
{
  public:
    void Init(void)
    {
        since_ms = AUTO_HOLD_MS;
        last = NONE;
        trying = false;
        tried_clean_ms = AUTO_UP_MS;
        failed[UP] = failed[DOWN] = 0;
        Forget();
    }

    // the other end was not heard, here or in the mode the link went to
    void Failed(void)
    {
        for_nothing();
        since_ms = 0;
        Forget();
    }

    // the other end did not get the command, or may not have: that says nothing of the mode it was for
    void NotTaken(void)
    {
        last = NONE;
        trying = false;
        since_ms = AUTO_HOLD_MS;
        Forget();
    }

    bool Trying(void) const { return trying && last != NONE; } // the last change was one, not for the signal
    uint8_t LeftOk(void) const { return left_percent; } // how many of 100 cycles were good before the last change

    // A cycle is over: whether both ends heard each other, and with what margin: dB over what the mode in use needs, at
    // the weaker end, with all the power there is. True: a block is complete, Decide()
    bool Cycle(uint16_t period_ms, bool ok, int16_t margin)
    {
        if (since_ms < UINT32_MAX / 2) since_ms += period_ms;
        if (last != NONE && since_ms >= AUTO_PROVEN_MS) { failed[last] = 0; last = NONE; }

        now.cycles++;
        now.ms += period_ms;
        if (ok) { now.good++; margin_sum += margin; }
        if (now.cycles < AUTO_BLOCK_CYCLES || now.ms < AUTO_BLOCK_MS) return false;

        now.margin = (now.good) ? margin_sum / now.good : (blocks) ? block[0].margin : MARGIN_NONE;
        for (uint8_t i = AUTO_BLOCKS - 1; i > 0; i--) block[i] = block[i - 1];
        block[0] = now;
        if (blocks < AUTO_BLOCKS) blocks++;
        now = {};
        margin_sum = 0;
        return true;
    }

    // here: the step in use; other: the ladder of the band not in use, if there is one. True: change to that one
    bool Decide(const tAutoStep* const steps, uint8_t num, const tAutoStep* const other, uint8_t other_num, const tAutoStep& here, tAutoStep* const to)
    {
        if (block[0].margin == MARGIN_NONE) return false; // nothing was heard yet, link_move.h sees to that

        // what the signal lost in two blocks, and where that takes it in four more
        int16_t fall = (blocks < 4 || block[3].margin == MARGIN_NONE || block[2].margin == MARGIN_NONE || block[1].margin == MARGIN_NONE) ? 0 : (block[3].margin + block[2].margin - block[1].margin - block[0].margin) / 2;
        if (fall < AUTO_FALL_DB) fall = 0;
        int16_t soon = block[0].margin - 2 * fall;
        level = soon - here.budget; // plus a step's budget: the margin there

        if (soon < AUTO_DOWN_MARGIN_DB) {
            up_ms = 0;
            const tAutoStep* step = nullptr;
            for (uint8_t i = 0; i < num && !(step && margin(*step) >= AUTO_DOWN_TO_DB); i++) {
                if (is_slower(steps[i], here)) step = &steps[i];
            }
            if (!step) return false; // the slowest already
            if (last == UP) for_nothing();
            last = NONE;
            return change(*step, to);
        }

        if (trying && (enough(AUTO_TRY_CYCLES, AUTO_TRY_MS) || worth(here) < from_worth / AUTO_TRY_HOPELESS)) {
            trying = false;
            if (worth(here) < from_worth && margin(from) >= AUTO_DOWN_MARGIN_DB) {
                for_nothing();
                return change(from, to);
            }
        }

        bool poor = (soon >= AUTO_STRONG_DB) ? enough(AUTO_STRONG_CYCLES, AUTO_STRONG_MS) && percent(AUTO_STRONG_CYCLES, AUTO_STRONG_MS) < AUTO_STRONG_OK :
                                               enough(AUTO_POOR_CYCLES, AUTO_POOR_MS) && percent(AUTO_POOR_CYCLES, AUTO_POOR_MS) < AUTO_POOR_OK;
        if (poor && !trying) {
            uint32_t least = worth(here);
            uint8_t n = 0;
            for (uint8_t i = 0; i < num; i++) if (is_slower(steps[i], here) && may_help(steps[i], least)) n++;
            const tAutoStep* there = nullptr; // on the other band the fastest that holds
            for (uint8_t i = 0; i < other_num && !there; i++) if (may_help(other[i], least)) there = &other[i];
            uint8_t all = n + ((there) ? 1 : 0);
            if (all && (failed[DOWN] < all || held(DOWN, failed[DOWN] - all + 1))) {
                uint8_t k = failed[DOWN] % all;
                if (there && soon >= AUTO_STRONG_DB) k = (k) ? k - 1 : n; // others disturb this band: the other one first
                if (k == n) return try_it(DOWN, *there, here, to);
                for (uint8_t i = 0; ; i++) {
                    if (is_slower(steps[i], here) && may_help(steps[i], least) && !k--) return try_it(DOWN, steps[i], here, to);
                }
            }
        }

        uint8_t ok = percent(AUTO_STRONG_CYCLES, AUTO_STRONG_MS);
        clean_ms = (ok >= AUTO_CLEAN_OK) ? clean_ms + block[0].ms : 0;

        if (!up_ms || level < up_level) up_level = level; // the least of that time
        uint8_t n = 0;
        while (n < num && steps[n].rate > here.rate) n++;
        uint8_t first = 0;
        while (first < n && up_level + steps[first].budget < ((poor) ? AUTO_UP_POOR_DB : AUTO_UP_MARGIN_DB)) first++;
        if (first == n) { up_ms = 0; return false; }
        up_ms += block[0].ms;
        up_cycles = (up_ms > block[0].ms) ? up_cycles + block[0].cycles : block[0].cycles;
        if (trying || up_ms < AUTO_UP_MS || up_cycles < AUTO_UP_CYCLES) return false;
        uint8_t doubled = (ok >= AUTO_LOSSY_OK || failed[UP] < AUTO_HOLD_LOSSY) ? failed[UP] : AUTO_HOLD_LOSSY;
        if (last != UP && !held(UP, doubled) && clean_ms < 2 * tried_clean_ms) return false;
        tried_clean_ms = (clean_ms > AUTO_UP_MS / 2) ? clean_ms : AUTO_UP_MS / 2;
        return try_it(UP, steps[first + failed[UP] % (n - first)], here, to);
    }

  private:
    enum { UP = 0, DOWN, NONE };
    enum { MARGIN_NONE = INT16_MIN };

    struct tBlock { uint8_t cycles, good; uint16_t ms; int16_t margin; };

    static bool is_slower(const tAutoStep& a, const tAutoStep& b) { return a.rate <= b.rate && a.budget > b.budget; }
    int16_t margin(const tAutoStep& step) const { return level + step.budget; }

    // of the last cycles, that many and that long
    bool enough(uint8_t cycles_min, uint16_t ms_min) const { uint8_t p; return last_cycles(cycles_min, ms_min, &p); }
    uint8_t percent(uint8_t cycles_min, uint16_t ms_min) const { uint8_t p; last_cycles(cycles_min, ms_min, &p); return p; }

    bool last_cycles(uint8_t cycles_min, uint16_t ms_min, uint8_t* const good_percent) const
    {
        uint32_t cycles = 0, good = 0, ms = 0;
        for (uint8_t i = 0; i < blocks && (cycles < cycles_min || ms < ms_min); i++) {
            cycles += block[i].cycles;
            good += block[i].good;
            ms += block[i].ms;
        }
        *good_percent = (cycles) ? good * 100 / cycles : 0;
        return cycles >= cycles_min && ms >= ms_min;
    }

    // what a step brings: its frames, and the more of them are lost the less the others count
    uint32_t worth(const tAutoStep& step) const
    {
        uint32_t p = percent(AUTO_TRY_CYCLES, AUTO_TRY_MS);
        return step.rate * p * p * p;
    }

    // it has the margin, and brings more if it loses hardly anything
    bool may_help(const tAutoStep& step, uint32_t least) const { return margin(step) >= AUTO_DOWN_TO_DB && step.rate * AUTO_TRY_WORTH > least; }

    // the last tries were for nothing: whether it is time for another one
    bool held(uint8_t dir, uint8_t doubled) const
    {
        if (since_ms < AUTO_HOLD_MS) return false;
        if (since_ms >= ((uint32_t)AUTO_HOLD_MS << ((doubled < AUTO_HOLD_DOUBLED) ? doubled : AUTO_HOLD_DOUBLED))) return true;
        return (dir == UP) ? level >= tried_level[UP] + AUTO_HOLD_DB : level <= tried_level[DOWN] - AUTO_HOLD_DB;
    }

    void for_nothing(void)
    {
        if (last != NONE && failed[last] < AUTO_FAILED_MAX) failed[last]++;
        last = NONE;
        trying = false;
    }

    bool try_it(uint8_t dir, const tAutoStep& step, const tAutoStep& here, tAutoStep* const to)
    {
        from = here;
        from_worth = worth(here);
        trying = true;
        last = dir;
        tried_level[dir] = level;
        return change(step, to);
    }

    bool change(const tAutoStep& step, tAutoStep* const to)
    {
        *to = step;
        left_percent = percent(AUTO_TRY_CYCLES, AUTO_TRY_MS);
        since_ms = 0;
        Forget();
        return true;
    }

    // what was counted and heard was in another mode
    void Forget(void)
    {
        now = {};
        margin_sum = 0;
        memset(block, 0, sizeof(block));
        blocks = 0;
        up_ms = 0;
        clean_ms = 0;
    }

    tBlock now, block[AUTO_BLOCKS]; // the one that fills, and the last ones, the newest first
    int32_t margin_sum;
    uint8_t blocks;
    int16_t level;
    uint32_t since_ms; // the last change
    uint8_t last; // which way it was, as long as it may prove wrong
    bool trying;
    tAutoStep from; // back there if it brought more
    uint32_t from_worth;
    uint8_t left_percent;
    uint8_t failed[2]; // tries that way for nothing, in a row
    int16_t tried_level[2]; // the signal at the last one
    uint32_t clean_ms; // hardly a frame was lost since
    uint32_t tried_clean_ms; // so long before the last try up
    int16_t up_level;
    uint32_t up_ms, up_cycles; // since there is margin for it
};


#endif // AUTO_LADDER_H
