//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// A serial port that is slower than the link
//*******************************************************
// Transparent data that comes over the air and finds the port's queue full would be lost. So each frame says whether the
// next one's data will have room, and if not the other end keeps its new data for now: there is a queue there too, and
// a USB port there makes the program wait. A port that takes nothing any more has nobody who reads. What waited for it would be old
// when somebody does, so then it is lost as it comes.
#ifndef PORT_HOLD_H
#define PORT_HOLD_H
#pragma once


#include <inttypes.h>


#define PORT_DEAD_MS     500 // it took nothing for so long,
#define PORT_DEAD_FRAMES 3 // over at least so many frames


class tPortHold
{
  public:
    void Init(void) { last_room = 0; still_ms = 0; }

    // for each frame: the room in the port's queue, how much may come before the next one, and how long that is
    bool Update(uint16_t room, uint16_t data_max, uint16_t frame_ms)
    {
        bool moved = (room > last_room || room >= data_max);
        last_room = room;
        if (moved) {
            still_ms = 0;
        } else if (still_ms < PORT_DEAD_MS) {
            still_ms += (frame_ms < PORT_DEAD_MS / PORT_DEAD_FRAMES) ? frame_ms : PORT_DEAD_MS / PORT_DEAD_FRAMES + 1;
        }
        return room < data_max && still_ms < PORT_DEAD_MS;
    }

  private:
    uint16_t last_room;
    uint16_t still_ms;
};


#endif // PORT_HOLD_H
