//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Two antennas: the better one to send with, and to hear with where there is one radio with a switch for both
//*******************************************************
// Each hop fades in its own way, so what counts is what an antenna hears on average over some cycles. A frame it did
// not hear counts as well, as one well below. test/test_diversity.cpp has it on a path of which the best is known.
#ifndef DIVERSITY_H
#define DIVERSITY_H
#pragma once


#include <inttypes.h>
#include "common_types.h"


#define DIVERSITY_LEVEL_MIN  (-140 * 16) // 1/16 dBm


class tAntennaChoice
{
  public:
    void Init(uint16_t cycle_ms)
    {
        level[0] = level[1] = DIVERSITY_LEVEL_MIN;
        antenna = ANTENNA_1;
        silent = 0;
        seed = 1;
        weight_both = weight(100, 3, cycle_ms);
        weight_one = weight(40, 2, cycle_ms);
        pause_min = pause = 1000 / cycle_ms;
        pause_max = 8 * pause_min;
        trial = 0;
    }

    uint8_t Antenna(void) const { return antenna; }
    void SetAntenna(uint8_t _antenna) { antenna = _antenna; }

    // two radios, each cycle; the rssi of one that heard no valid frame does not matter
    void Both(bool heard1, bool heard2, int8_t rssi1, int8_t rssi2)
    {
        if (!heard1 && !heard2) { silence(8); return; }
        silent = 0;
        int16_t l1 = rssi1 * 16;
        int16_t l2 = rssi2 * 16;
        if (!heard1) l1 = missed(level[0], l2);
        if (!heard2) l2 = missed(level[1], l1);
        follow(0, l1, weight_both);
        follow(1, l2, weight_both);
        if (level[0] != level[1]) antenna = (level[0] > level[1]) ? ANTENNA_1 : ANTENNA_2;
    }

    // one radio on Antenna(), each cycle. What the other one hears is only known by a trial: when this one gets bad, and
    // else after a pause, a longer one each time that it was in vain
    void One(bool heard, int8_t rssi)
    {
        if (heard) silent = 0; else if (silence(6)) return;
        uint8_t other = antenna ^ 1;
        follow(antenna, (heard) ? rssi * 16 : level[antenna] - 20 * 16, weight_one);
        level[other] += (level[antenna] + 2 * 16 - level[other]) / pause + 1;

        if (trial && --trial == 0 && pause > pause_min) pause /= 2; // it was better
        if (level[other] <= level[antenna] + 16) return;
        if (trial) {
            trial = 0;
            if (pause < pause_max) pause *= 2;
        } else {
            trial = weight_one;
        }
        antenna = other;
    }

  private:
    static uint8_t weight(uint16_t time_ms, uint8_t min, uint16_t cycle_ms)
    {
        return (time_ms > min * cycle_ms) ? time_ms / cycle_ms : min;
    }

    static int16_t missed(int16_t mean, int16_t other) { return ((mean < other) ? mean : other) - 3 * 16; }

    void follow(uint8_t a, int16_t l, uint8_t w)
    {
        level[a] += (l - level[a]) / w;
        if (level[a] < DIVERSITY_LEVEL_MIN) level[a] = DIVERSITY_LEVEL_MIN;
    }

    // no frame says anything of the antennas, but the one in use may be the one that hears nothing. Not by turns, which
    // could go with the hops
    bool silence(uint8_t cycles) // true: it lasts longer than that
    {
        if (silent < cycles) { silent++; return false; }
        seed = 214013 * seed + 2531011;
        if ((seed >> 30) == 0) antenna ^= 1;
        return true;
    }

    int16_t level[2]; // 1/16 dBm
    uint8_t antenna;
    uint8_t silent;
    uint32_t seed;
    uint8_t weight_both;
    uint8_t weight_one;
    uint16_t pause; // cycles
    uint16_t pause_min;
    uint16_t pause_max;
    uint8_t trial; // cycles left of it
};


#endif // DIVERSITY_H
