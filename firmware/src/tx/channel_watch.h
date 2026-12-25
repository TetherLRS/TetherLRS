//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Disturbed channels
//*******************************************************
// Every cycle tells of its channel: whether the Tx's frame arrived, which the answer says, and whether the answer did. A
// channel that loses far more than others do is disturbed, and a spare one of the band takes its place. A signal that is
// weak is weak on all of them, and nothing changes.
// What disturbs is mostly wider than one channel, so those close by speak for each other: two rounds are enough then. How
// much a lost frame says depends on how many the others lose meanwhile, watch_weight[].
// The receivers are told all the swaps at once, a command, and the Tx goes by them when each connected one has it. If one
// does not have it, or has an old one, the places that differ are lost: these are then bad too, and it is told again.
#ifndef CHANNEL_WATCH_H
#define CHANNEL_WATCH_H
#pragma once


#include "../common/fhss.h"


#define CHANNEL_UNKNOWN         192 // of 255
#define CHANNEL_BAD             64 // one that is given up
#define CHANNEL_NEAR            4 // channels: what disturbs one of them mostly disturbs the other
#define CHANNEL_FAR             8 // channels away from a bad one is as good as it gets
#define CHANNEL_SURE            104 // 13 bit: a wrong one in some minutes, where 3 % of the frames are lost
#define CHANNEL_TELL_REST       8 // payloads until the receivers are told once more


// What a frame says for a disturbed channel, in 1/8 bit, by how many of 32 the others lose: one that loses 70 % against
// one that loses as they do, log2(0.7 / r) for a lost frame and log2(0.3 / (1 - r)) for one that came
const struct { int8_t lost, came; } watch_weight[] = {
    { 36, -14 }, { 36, -14 }, { 28, -13 }, { 23, -13 }, { 20, -12 }, { 17, -12 }, { 15, -11 }, { 13, -11 },
    { 12, -11 }, { 10, -10 }, { 9, -9 }, { 8, -9 }, { 7, -8 }, { 6, -8 }, { 5, -7 }, { 5, -7 }, { 4, -6 },
};


class tChannelWatch
{
  public:
    // for the link that starts, with its first channels; what is known of the band stays true for it
    void Init(tFhss* const _fhss, uint8_t band_id)
    {
        fhss = _fhss;
        if (band_id != band || !band) {
            memset(quality, CHANNEL_UNKNOWN, sizeof(quality));
            band = band_id;
        }
        memset(lost, 0, sizeof(lost));
        cycles = 0;
        num = 0;
        due = false;
        rest = 0;
        news = 0;
    }

    //-- each cycle

    void Cycle(uint8_t list, uint8_t ch, bool ok)
    {
        uint8_t* q = &quality[list][ch];
        if (ok) *q += (255 - *q) / 8; else *q -= *q / 8;
        lost[list][ch] = (lost[list][ch] << 1) | ((ok) ? 0 : 1);
        if (cycles < UINT8_MAX) cycles++;
    }

    // in a cycle's spare time: there is something to work out four times a round
    void Update(uint32_t random)
    {
        if (due || cycles < fhss->Cnt(0) / 4) return;
        cycles = 0;
        for (uint8_t list = 0; list < fhss->Lists(); list++) {
            // the slow modes do without some channels, whose last rounds are long ago
            for (uint8_t i = fhss->Cnt(list); i < fhss->Listed(list); i++) lost[list][fhss->Channel(list, i)] = 0;
            uint32_t bad_ones = find_bad(list); // all of them first: a spare one is far from each
            if (!bad_ones) continue;
            mark_used(list);
            for (uint8_t i = 0; i < fhss->Cnt(list); i++) {
                if (!(bad_ones & (1UL << i))) continue;
                int16_t ch = spare(list, random + i);
                if (ch < 0) break;
                if (put(list, i, ch, bad_ones)) news++;
            }
        }
        if (news) due = true;
    }

    void Update1Hz(void) // what was bad may be good again after a minute or two
    {
        for (uint8_t list = 0; list < fhss->Lists(); list++) {
            mark_used(list);
            for (uint8_t ch = 0; ch < fhss->BandCnt(list); ch++) {
                if (quality[list][ch] < CHANNEL_UNKNOWN && !is_used(ch)) quality[list][ch]++;
            }
        }
    }

    //-- the command

    void Tell(void) { due = true; } // a receiver is new here

    // a receiver that is hardly heard can leave it without an answer for long: the data goes on in between
    bool Due(void)
    {
        if (rest) rest--;
        return due && !rest;
    }

    uint8_t Pack(uint8_t* const data)
    {
        rest = CHANNEL_TELL_REST;
        memcpy(data, swap, num * sizeof(tFhssSwap));
        return num * sizeof(tFhssSwap);
    }

    // the receivers have it: how many channels are new
    uint8_t Taken(void)
    {
        uint8_t n = news;
        fhss->Swap(swap, num);
        due = false;
        news = 0;
        rest = 0;
        return n;
    }

    //-- for the CLI

    uint8_t Quality(uint8_t list, uint8_t ch) const { return (quality[list][ch] * 100 + 127) / 255; }
    bool Swapped(uint8_t list, uint8_t place) const { return find(list, place) < num; }

  private:
    // the places whose channel is disturbed, a bit each
    uint32_t find_bad(uint8_t list)
    {
        uint8_t cnt = fhss->Cnt(list);
        if (fhss->BandCnt(list) <= cnt) return 0; // there is no other
        uint32_t bad_ones = 0;
        for (uint8_t rounds = 2; rounds <= 8; rounds += (rounds < 4) ? 1 : 2) { // the last ones
            uint32_t more;
            do { more = find_bad_in(list, rounds, bad_ones); bad_ones |= more; } while (more); // the others lose less without them
        }
        for (uint8_t i = 0; i < cnt; i++) {
            if (!(bad_ones & (1UL << i))) continue;
            uint8_t ch = fhss->Channel(list, i);
            if (quality[list][ch] > CHANNEL_BAD) quality[list][ch] = CHANNEL_BAD;
        }
        return bad_ones;
    }

    // more of them, by the last so many rounds
    uint32_t find_bad_in(uint8_t list, uint8_t rounds, uint32_t bad_ones)
    {
        uint8_t cnt = fhss->Cnt(list);
        uint8_t channel[FHSS_MAX_NUM], losses[FHSS_MAX_NUM];
        uint8_t all = 0, all_num = 0; // losses, of the channels not known as bad
        for (uint8_t i = 0; i < cnt; i++) {
            channel[i] = fhss->Channel(list, i);
            losses[i] = 0;
            for (uint8_t bits = lost[list][channel[i]] << (8 - rounds); bits; bits &= bits - 1) losses[i]++;
            if (bad_ones & (1UL << i)) continue;
            all += losses[i];
            all_num++;
        }
        if (all < ((bad_ones) ? 1 : 2)) return 0;

        uint32_t more = 0;
        for (uint8_t i = 0; i < cnt; i++) {
            if ((bad_ones & (1UL << i)) || !losses[i]) continue;
            uint8_t ch = channel[i];
            uint8_t near[2] = {}, near_lost[2] = {}; // those close by, below it and above
            uint8_t others = all_num - 1, others_lost = all - losses[i];
            bool beside_bad = false;
            for (uint8_t k = 0; k < cnt; k++) {
                uint8_t other = channel[k];
                if (k == i || other + CHANNEL_NEAR < ch || other > ch + CHANNEL_NEAR) continue;
                near[other > ch]++;
                near_lost[other > ch] += losses[k];
                if (bad_ones & (1UL << k)) { beside_bad = true; continue; }
                others--;
                others_lost -= losses[k];
            }
            if ((losses[i] < 2 && !beside_bad) || !others) continue; // one frame gets lost easily
            uint8_t r = (32 * others_lost + others * rounds / 2) / (others * rounds);
            if (r > 16) continue; // it is the link that is bad, or its signal
            int16_t sure = weight(losses[i], rounds, r);
            for (uint8_t side = 0; side < 2; side++) {
                int16_t w = weight(near_lost[side], near[side] * rounds, r);
                if (w > 0) sure += w;
            }
            if (sure >= CHANNEL_SURE) more |= 1UL << i;
        }
        return more;
    }

    static int16_t weight(uint8_t n, uint8_t frames, uint8_t r) // n of them lost
    {
        return n * watch_weight[r].lost + (frames - n) * watch_weight[r].came;
    }

    uint8_t find(uint8_t list, uint8_t place) const
    {
        uint8_t n = 0;
        while (n < num && (swap[n].list != list || swap[n].place != place)) n++;
        return n;
    }

    void mark_used(uint8_t list) // what is in use, or will be
    {
        memset(used, 0, sizeof(used));
        for (uint8_t i = 0; i < fhss->Listed(list); i++) use(fhss->Channel(list, i));
        for (uint8_t n = 0; n < num; n++) if (swap[n].list == list) use(swap[n].ch);
    }

    void use(uint8_t ch) { used[ch / 8] |= 1 << (ch % 8); }
    bool is_used(uint8_t ch) const { return used[ch / 8] & (1 << (ch % 8)); }

    bool put(uint8_t list, uint8_t place, uint8_t ch, uint32_t bad_ones)
    {
        uint8_t n = find(list, place);
        if (n >= num) {
            uint8_t of_list = 0;
            for (uint8_t k = 0; k < num; k++) if (swap[k].list == list) of_list++;
            if ((of_list >= fhss->Cnt(list) / 2 || num >= FHSS_SWAPS_MAX) && !give_back(list, bad_ones)) return false;
            n = num++;
            native[n] = fhss->Channel(list, place);
        }
        swap[n].list = list;
        swap[n].place = place;
        swap[n].ch = ch;
        lost[list][ch] = 0;
        use(ch);
        return true;
    }

    // there is no room for more: a place gets its own channel back, which is good again
    bool give_back(uint8_t list, uint32_t bad_ones)
    {
        for (uint8_t n = 0; n < num; n++) {
            if (swap[n].list != list || (bad_ones & (1UL << swap[n].place))) continue;
            if (quality[list][native[n]] < CHANNEL_UNKNOWN || is_used(native[n])) continue;
            lost[list][native[n]] = 0;
            use(native[n]);
            num--;
            swap[n] = swap[num];
            native[n] = native[num];
            return true;
        }
        return false;
    }

    // of the channels not in use the one farthest from the bad ones: what disturbs is often wider than one channel
    int16_t spare(uint8_t list, uint32_t from)
    {
        uint8_t cnt = fhss->BandCnt(list);
        int16_t best = -1;
        uint8_t best_far = 1; // beside a bad one is no gain
        for (uint8_t k = 0; k < cnt; k++) {
            uint8_t ch = (from + k) % cnt;
            if (is_used(ch) || quality[list][ch] < CHANNEL_UNKNOWN || !fhss->MayUse(list, ch)) continue;
            uint8_t far = 1;
            while (far < CHANNEL_FAR && !bad(list, ch - far) && !bad(list, ch + far)) far++;
            if (far > best_far) { best_far = far; best = ch; }
        }
        return best;
    }

    bool bad(uint8_t list, int16_t ch)
    {
        if (ch < 0 || ch >= fhss->BandCnt(list)) return false;
        return quality[list][ch] < CHANNEL_UNKNOWN * 3 / 4;
    }

    tFhss* fhss;
    uint8_t band; // what quality is of
    uint8_t quality[FHSS_LISTS][FHSS_CHANNELS_MAX]; // over some ten rounds
    uint8_t lost[FHSS_LISTS][FHSS_CHANNELS_MAX]; // a bit for each of the last 8 rounds
    uint8_t cycles; // since they were looked at
    tFhssSwap swap[FHSS_SWAPS_MAX]; // against the link's own channels, all of them
    uint8_t native[FHSS_SWAPS_MAX]; // the link's own channel in the place
    uint8_t num;
    bool due;
    uint8_t rest;
    uint8_t news;
    uint8_t used[(FHSS_CHANNELS_MAX + 7) / 8];
};


#endif // CHANNEL_WATCH_H
