//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// How long the steps of a cycle take
//*******************************************************
// The longest of each since they were asked for last: what a mode's period has to leave room for on the slowest boards.
// The command line shows them with "timing". They cost a few additions a cycle, so they are always there.
#ifndef TX_CYCLE_TIMES_H
#define TX_CYCLE_TIMES_H
#pragma once


#include <inttypes.h>


#define CYCLE_PREPARE_US  750 // from the cycle's tick to its frame: the time to make it, always the same


class tCycleTimes
{
  public:
    void Clear(void)
    {
        made_us = read_us = turn_max_us = 0;
        turn_min_us = left_us = UINT16_MAX;
        answers = 0;
    }

    void Made(uint16_t us) { if (us > made_us) made_us = us; }

    // the first receiver's answer: turn, from the frame's end to its start; left, from its end to the next cycle
    void Answer(uint16_t turn_us, uint16_t _left_us)
    {
        if (turn_us > turn_max_us) turn_max_us = turn_us;
        if (turn_us < turn_min_us) turn_min_us = turn_us;
        if (_left_us < left_us) left_us = _left_us;
        if (answers < UINT16_MAX) answers++;
    }

    void Read(uint16_t us) { if (us > read_us) read_us = us; }

    uint16_t made_us; // from the cycle's tick until its frame is made and in the radio
    uint16_t read_us; // from an answer's end until it is read, opened and passed on
    uint16_t turn_min_us, turn_max_us, left_us;
    uint16_t answers;
};


#endif // TX_CYCLE_TIMES_H
