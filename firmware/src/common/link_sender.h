//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What an end of the link sends next: a payload once more, a new one, or a frame without data
//*******************************************************
// The payloads wait here in plain text, one per lane: every time one goes out its frame is built and sealed anew, with
// a nonce of its own. With bonded radios both lanes take their payloads together, A the first bytes and B the next, and
// under one number, so the other end can put them in order (bond.h).
// When the lanes become one frame on both radios, a payload of lane B that has not arrived goes next, on lane A.
#ifndef LINK_SENDER_H
#define LINK_SENDER_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include "arq.h"
#include "frame_types.h"
#include "setup_types.h"


#ifndef LINK_LANE_NUM
  #ifdef USE_SX2
    #define LINK_LANE_NUM  2
  #else
    #define LINK_LANE_NUM  1
  #endif
#endif
#define LINK_LANE_A  0
#define LINK_LANE_B  (LINK_LANE_NUM - 1) // with one radio there is none, and what is there for it never runs


// How often a payload goes out before a newer one takes its place. Transparent data goes until it arrives, so none is
// missing, but where several receivers or two lanes wait for one another there is an end to it. MAVLink and MSP data
// gets old and their messages may be lost: the poorer the link, the sooner the new ones go.
uint8_t link_tries(uint8_t mode, bool transparent, bool shared, int32_t frame_cnt)
{
    if (transparent) return (shared) ? ARQ_TRIES_SHARED : ARQ_TRIES_FOREVER;
    if (mode == MODE_FLRC_111HZ) return (frame_cnt >= 800) ? 4 : (frame_cnt >= 700) ? 3 : 2;
    return (frame_cnt >= 800) ? 3 : 2;
}


typedef uint8_t (*tLinkFetch)(uint8_t* const data, uint8_t len_max); // new data, 0 when there is none


class tLinkSender
{
  public:
    void Init(void)
    {
        for (uint8_t l = 0; l < LINK_LANE_NUM; l++) { arq[l].Init(); kind[l] = FRAME_KIND_DATA; tag[l] = 0; len[l] = 0; }
        b_left = false;
        b_answered = false;
    }

    void SetTries(uint8_t tries_max) { arq[0].SetTries(tries_max); arq[LINK_LANE_B].SetTries(tries_max); }

    void Drop(void) { arq[0].Drop(); arq[LINK_LANE_B].Drop(); b_left = false; }

    // the link is not up yet, the other end took a payload of that number last
    void Skip(uint8_t ack) { arq[0].Skip(ack); arq[LINK_LANE_B].seq = arq[0].seq; }

    //-- what the other end says of the payloads

    void Answer(uint8_t lane, bool has_it)
    {
        if (LINK_LANE_NUM < 2 || lane == LINK_LANE_A) { arq[0].Answer(has_it); return; }
        b_answered = true;
        if (b_left && has_it) b_left = false; // it had arrived before the lanes became one
        arq[LINK_LANE_B].Answer(has_it);
    }

    void NoAnswer(uint8_t lane) { arq[lane].NoAnswer(); }

    //-- the lanes

    void ToSingle(void)
    {
        if (arq[LINK_LANE_B].pending) b_left = true;
        arq[LINK_LANE_B].pending = false;
    }

    void ToLanes(void)
    {
        arq[LINK_LANE_B].Drop();
        arq[LINK_LANE_B].seq = arq[0].seq; // the lanes' payloads pair by their number
    }

    //-- a new payload

    // for a command: it does not wait for a payload of lane B that has no data, as the one beside another command
    bool Free(bool lanes, bool cmd = false) const
    {
        if (LINK_LANE_NUM > 1 && b_left && !b_answered) return false; // whether lane B's last payload arrived is not known yet
        return arq[0].Free() && (!lanes || arq[LINK_LANE_B].Free() || (cmd && !len[LINK_LANE_B]));
    }

    // data_max: what a new frame may carry; the old payload stays when there is no new data. True for a new one
    bool Load(bool lanes, uint8_t data_max, tLinkFetch fetch, uint8_t _tag = 0)
    {
        if (!Free(lanes)) return false;
        uint8_t len_a;
        if (LINK_LANE_NUM > 1 && b_left) {
            if (len[LINK_LANE_B] > data_max) return false; // the next cycle has the room
            len_a = len[LINK_LANE_B];
            memcpy(data[LINK_LANE_A], data[LINK_LANE_B], len_a);
            b_left = false;
        } else {
            len_a = fetch(data[0], data_max);
            if (!len_a) return false;
        }
        take(0, FRAME_KIND_DATA, _tag, len_a);
        if (lanes) take(LINK_LANE_B, FRAME_KIND_DATA, _tag, fetch(data[LINK_LANE_B], data_max)); // also when empty: the lanes keep one number
        return true;
    }

    // a command, written to Data(0) when Free(): lane A has it, lane B a payload without data under the same number
    void LoadCmd(bool lanes, uint8_t cmd_len, uint8_t _tag = 0)
    {
        take(0, FRAME_KIND_CMD, _tag, cmd_len);
        if (lanes) take(LINK_LANE_B, FRAME_KIND_DATA, _tag, 0);
    }

    //-- what goes out

    // the payload of a lane, if it has one that fits
    bool Pending(uint8_t lane) const { return arq[lane].pending; }
    bool Fits(uint8_t lane, uint8_t data_room) const { return len[lane] <= data_room; }

    void Sent(uint8_t lane)
    {
        arq[lane].Sent();
        if (LINK_LANE_NUM > 1 && lane == LINK_LANE_B) b_answered = false;
    }

    uint8_t* Data(uint8_t lane) { return data[lane]; }
    uint8_t Len(uint8_t lane) const { return len[lane]; }
    uint8_t Kind(uint8_t lane) const { return kind[lane]; }
    uint8_t Tag(uint8_t lane) const { return tag[lane]; } // the sender's own note: whom the payload is for
    bool Left(void) const { return b_left; }

    tArqSender arq[LINK_LANE_NUM];

  private:
    void take(uint8_t lane, uint8_t _kind, uint8_t _tag, uint8_t _len)
    {
        arq[lane].Take();
        kind[lane] = _kind;
        tag[lane] = _tag;
        len[lane] = _len;
    }

    uint8_t kind[LINK_LANE_NUM];
    uint8_t tag[LINK_LANE_NUM];
    uint8_t len[LINK_LANE_NUM];
    uint8_t data[LINK_LANE_NUM][FRAME_DATA_MAX];
    bool b_left; // lane B's payload waits for lane A
    bool b_answered; // the other end was heard since lane B sent last
};


#endif // LINK_SENDER_H
