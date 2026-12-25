//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Several receivers pass each other's frames on (Relay)
//*******************************************************
// A cycle is the Tx's frame and a turn for each receiver, all on one channel: each receiver can hear all the others. Each
// frame of the Tx has the cycle's plan, who has which turn:
//   - all is well: every receiver answers in its own turn, as without the network
//   - the Tx and a receiver do not hear each other well: in one cycle another receiver repeats the Tx's frame in the first
//     turn, then the hidden one answers, and in a turn after that, of this cycle or the next one, its frame is repeated too.
//     In the next cycle the others have their turns
// A frame is repeated as it is, sealed with the keys of the two it is between: who passes it on cannot read or change it.
// Each receiver tells how well it hears the others, and the Tx picks the one in between, tx_net.h. rx_net.h: the turns.
#ifndef NET_H
#define NET_H
#pragma once


#include "frame_types.h"


#define NET_LEN  3 // bytes of every frame, in front of the link header

// the first one: who repeated the frame, how many cycles after its own, and in which turn that or the receiver's own answer
// went out. Not under the MAC, and 0 when it is made
#define NET_BY            0x80
#define NET_BY_WHO_MASK   0x03
#define NET_BY_AGE_SHIFT  2
#define NET_BY_AGE_MASK   0x03
#define NET_BY_TURN_SHIFT 4
#define NET_BY_TURN_MASK  0x03

#define NET_AGE_MAX       NET_BY_AGE_MASK

// Tx: then who has each turn, and whose frame goes there, two bits each. LINK_HDR_TX_REPEAT: in the first it is the Tx's
// Rx: then one of the others, and how well this one hears it: NET_LEVEL_MASK, the slot in the upper bits; and what its cycle
// tells: a receiver without a link goes along with an answer that it hears
#define NET_LEVEL_MASK    0x3F
#define NET_LEVEL_SHIFT   6


struct tNetPlan
{
    uint8_t who[4];
    uint8_t whose[4]; // its own, or the last one heard of that receiver
    bool repeat; // the first turn is for the Tx's frame

    void Plain(void)
    {
        for (uint8_t i = 0; i < 4; i++) who[i] = whose[i] = i;
        repeat = false;
    }

    bool IsPlain(void) const
    {
        for (uint8_t i = 0; i < 4; i++) if (who[i] != i || whose[i] != i) return false;
        return !repeat;
    }

    void Pack(uint8_t* const to) const
    {
        to[0] = to[1] = 0;
        for (uint8_t i = 0; i < 4; i++) { to[0] |= who[i] << (2 * i); to[1] |= whose[i] << (2 * i); }
    }

    void Unpack(const uint8_t* const from, bool _repeat)
    {
        for (uint8_t i = 0; i < 4; i++) { who[i] = (from[0] >> (2 * i)) & 0x03; whose[i] = (from[1] >> (2 * i)) & 0x03; }
        repeat = _repeat;
    }

    bool Repeats(uint8_t turn) const { return (!turn && repeat) || who[turn] != whose[turn]; }

    // the turn in which that receiver sends a frame of its own, the first one if there are more; num: none
    uint8_t Own(uint8_t slot, uint8_t num) const
    {
        for (uint8_t i = 0; i < num; i++) if (!Repeats(i) && who[i] == slot) return i;
        return num;
    }
};


// a board without it has none of its code
bool net_on(void) { return HW_RELAY && Config.Net; }


// of a frame's signal, 1 .. 63: a dB each from -120 dBm on
uint8_t net_level(int8_t rssi) { return (rssi <= -119) ? 1 : (rssi >= -57) ? NET_LEVEL_MASK : rssi + 120; }


// a turn begins so long after the clock's tick
uint32_t net_turn_us(uint8_t turn) { return RX_ANSWER_US + (uint32_t)turn * Config.SlotPeriod_ms * 1000; }


#endif // NET_H
