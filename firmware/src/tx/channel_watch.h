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
// The receivers are told all the swaps at once, a command, and the Tx goes by them when each connected one has it. If one
// does not have it, or has an old one, the places that differ are lost: these are then bad too, and it is told again.
#ifndef CHANNEL_WATCH_H
#define CHANNEL_WATCH_H
#pragma once


#include "../common/fhss.h"


#define CHANNEL_UNKNOWN         192 // of 255
#define CHANNEL_GOOD            204 // 80 % of the frames
#define CHANNEL_BAD             115 // 45 %: six lost in a row, or most of many
#define CHANNEL_FAR             8 // channels away from a bad one is as good as it gets
#define CHANNEL_TELL_REST       8 // payloads until the receivers are told once more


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
    }

    //-- each second, in a cycle's spare time

    void Update1Hz(uint32_t random)
    {
        for (uint8_t list = 0; list < fhss->Lists(); list++) {
            mark_used(list);
            uint8_t good = 0;
            for (uint8_t i = 0; i < fhss->Cnt(list); i++) if (quality[list][fhss->Channel(list, i)] >= CHANNEL_GOOD) good++;
            // what was bad may be good again after a minute or two
            for (uint8_t ch = 0; ch < fhss->BandCnt(list); ch++) {
                if (quality[list][ch] < CHANNEL_UNKNOWN && !is_used(ch)) quality[list][ch]++;
            }
            if (due || good < fhss->Cnt(list) / 6 + 1) continue; // it is the link that is bad, or its signal

            for (uint8_t i = 0; i < fhss->Cnt(list); i++) {
                if (quality[list][fhss->Channel(list, i)] >= CHANNEL_BAD) continue;
                int16_t ch = spare(list, random + i);
                if (ch < 0) break;
                if (!put(list, i, ch)) continue;
                news++;
            }
        }
        if (news) due = true;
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

    bool put(uint8_t list, uint8_t place, uint8_t ch)
    {
        uint8_t n = find(list, place);
        if (n >= num) {
            uint8_t of_list = 0;
            for (uint8_t k = 0; k < num; k++) if (swap[k].list == list) of_list++;
            if (of_list >= fhss->Cnt(list) / 2 || num >= FHSS_SWAPS_MAX) return false;
            num++;
        }
        swap[n].list = list;
        swap[n].place = place;
        swap[n].ch = ch;
        use(ch);
        return true;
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
        return quality[list][ch] < CHANNEL_BAD + (CHANNEL_UNKNOWN - CHANNEL_BAD) / 2;
    }

    tFhss* fhss;
    uint8_t band; // what quality is of
    uint8_t quality[FHSS_LISTS][FHSS_CHANNELS_MAX];
    tFhssSwap swap[FHSS_SWAPS_MAX]; // against the link's own channels, all of them
    uint8_t num;
    bool due;
    uint8_t rest;
    uint8_t news;
    uint8_t used[(FHSS_CHANNELS_MAX + 7) / 8];
};


#endif // CHANNEL_WATCH_H
