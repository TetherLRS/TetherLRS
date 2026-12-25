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
// When the frames get shorter, with another mode, a payload that is too long now waits for the next ack: if it did not
// arrive before, its first part goes under the same number, and what is left next. Lanes become one frame then, or what
// is left of lane A's would come after lane B's.
// It is cut as well when it does not arrive: a short frame gets through between the frames of others where a long one is
// always hit. The next payloads are short then too, and get longer again with each one that arrives.
#ifndef LINK_SENDER_H
#define LINK_SENDER_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include "arq.h"
#include "frame_types.h"
#include "modes.h"


#ifndef LINK_LANE_NUM
  #ifdef USE_SX2
    #define LINK_LANE_NUM  2
  #else
    #define LINK_LANE_NUM  1
  #endif
#endif
#define SENDER_SHORTER_AFTER  3 // answers that a payload has not arrived: half of it from now on,
#define SENDER_SHORT_MIN      24 // but at least so much

#define LINK_LANE_A  0
#define LINK_LANE_B  (LINK_LANE_NUM - 1) // with one radio there is none, and what is there for it never runs


// How often a payload goes out before a newer one takes its place. Transparent data goes until it arrives, so none is
// missing, but where several receivers wait for one another there is an end to it. MAVLink and MSP data
// gets old and their messages may be lost: the poorer the link, the sooner the new ones go.
uint8_t link_tries(uint8_t mode, bool transparent, bool shared, int32_t frame_cnt)
{
    if (transparent) return (shared) ? ARQ_TRIES_SHARED : ARQ_TRIES_FOREVER;
    if (mode_is_quick(mode)) return (frame_cnt >= 800) ? 4 : (frame_cnt >= 700) ? 3 : 2;
    return (frame_cnt >= 800) ? 3 : 2;
}


typedef uint8_t (*tLinkFetch)(uint8_t* const data, uint8_t len_max); // new data, 0 when there is none


class tLinkSender
{
  public:
    void Init(void)
    {
        for (uint8_t l = 0; l < LINK_LANE_NUM; l++) { arq[l].Init(); kind[l] = FRAME_KIND_DATA; packed[l] = false; tag[l] = 0; len[l] = 0; }
        b_left = false;
        b_answered = false;
        left_unsure = false;
        rest_len = 0;
        room_max = room_now = FRAME_DATA_MAX;
        not_arrived = 0;
        may_cut = false;
        on_lanes = false;
    }

    // one: a single receiver, nobody has the whole of a payload that is cut
    void SetCut(bool one) { may_cut = one; }

    void SetTries(uint8_t tries_max) { arq[0].SetTries(tries_max); arq[LINK_LANE_B].SetTries(tries_max); }

    void Drop(void) { arq[0].Drop(); arq[LINK_LANE_B].Drop(); b_left = left_unsure = false; rest_len = 0; }

    // the link is not up yet, the other end took a payload of that number last
    void Skip(uint8_t ack) { arq[0].Skip(ack); arq[LINK_LANE_B].seq = arq[0].seq; }

    // the link is up, but the other end can have started again unnoticed: what it says it took last must not be the next
    // number, or that payload would look like one it has
    void SkipIdle(uint8_t ack)
    {
        if (!arq[0].pending && !arq[LINK_LANE_B].pending && !b_left && !rest_len) Skip(ack);
    }

    //-- what the other end says of the payloads

    void Answer(uint8_t lane, bool has_it)
    {
        if (LINK_LANE_NUM < 2 || lane == LINK_LANE_A) {
            if (!arq[0].pending) { arq[0].Answer(has_it); return; }
            arq[0].Answer(has_it);
            if (has_it) {
                not_arrived = 0;
                room_now = (room_now < FRAME_DATA_MAX / 2) ? 2 * room_now : FRAME_DATA_MAX;
                return;
            }
            // no copy of it is on its way any more
            if (++not_arrived >= SENDER_SHORTER_AFTER) {
                not_arrived = 0;
                room_now = ((len[0] < room_now) ? len[0] : room_now) / 2;
                if (room_now < SENDER_SHORT_MIN) room_now = SENDER_SHORT_MIN;
            }
            uint8_t room = (room_now < room_max) ? room_now : room_max;
            if (len[0] > room && kind[0] == FRAME_KIND_DATA && may_cut && !on_lanes) {
                if (rest_len) memmove(&data[0][len[0]], &data[0][rest_at], rest_len);
                rest_at = room;
                rest_len += len[0] - room;
                len[0] = room;
            }
            return;
        }
        if (left_unsure && has_it) b_left = false; // it had arrived before the lanes became one
        if (left_unsure && !has_it) on_lanes = false; // nothing waits there to go out after lane A's
        left_unsure = false;
        b_answered = true;
        arq[LINK_LANE_B].Answer(has_it);
    }

    void NoAnswer(uint8_t lane) { arq[lane].NoAnswer(); }

    //-- the lanes

    void SetRoom(uint8_t data_max) { room_max = data_max; } // what a payload may have from now on

    // as long as lane A's is not acked lane B's may have to go again, also when it was acked: see tBondReorder::GiveUp()
    void ToSingle(void)
    {
        if (LINK_LANE_NUM < 2) return;
        if (b_left) { arq[LINK_LANE_B].pending = false; return; } // that one waits already, and nothing went beside it
        left_acked = !arq[LINK_LANE_B].pending;
        b_left = (len[LINK_LANE_B] && (arq[LINK_LANE_A].pending || !left_acked));
        left_unsure = (b_left && (left_acked || !b_answered));
        if (b_left && !left_unsure) on_lanes = false;
        left_len = len[LINK_LANE_B];
        arq[LINK_LANE_B].pending = false;
    }

    void ToLanes(void)
    {
        arq[LINK_LANE_B].Drop();
        arq[LINK_LANE_B].seq = arq[0].seq; // the lanes' payloads pair by their number
        // what is left of lane B goes on lane A, its own answers are of others now. No word of it since: the last one holds
        if (left_unsure && left_acked) b_left = false;
        if (!b_left) len[LINK_LANE_B] = 0; // it has arrived, the next number is not its own
        left_unsure = false;
        b_answered = true;
    }

    //-- a new payload

    // for a command: it does not wait for a payload of lane B that has no data, as the one beside another command
    bool Free(bool lanes, bool cmd = false) const
    {
        if (LINK_LANE_NUM > 1 && left_unsure) return false; // whether lane B's last payload arrived is not known yet
        return arq[0].Free() && (!lanes || arq[LINK_LANE_B].Free() || (cmd && !len[LINK_LANE_B]));
    }

    // data_max: what a new frame may carry; the old payload stays when there is no new data. True for a new one.
    // new_packed: the new data is compressed
    bool Load(bool lanes, uint8_t data_max, tLinkFetch fetch, bool new_packed = false)
    {
        if (!Free(lanes)) return false;
        uint8_t room = data_max;
        if (data_max > room_now) data_max = room_now;
        uint8_t len_a;
        bool older = HasRest(); // first alone, on lane A: it stays in order, and can be cut again
        if (rest_len) {
            len_a = take_rest(data_max);
        } else
        if (LINK_LANE_NUM > 1 && b_left) {
            if (left_len > room && left_len <= room_max && left_len <= room_now) return false; // the next cycle has the room
            len_a = (left_len < data_max) ? left_len : data_max;
            memmove(data[LINK_LANE_A], data[LINK_LANE_B], left_len); // with one lane they are the same
            packed[LINK_LANE_A] = packed[LINK_LANE_B];
            rest_at = len_a;
            rest_len = left_len - len_a;
            b_left = false;
        } else {
            len_a = fetch(data[0], data_max);
            if (!len_a) return false;
            packed[LINK_LANE_A] = new_packed;
        }
        take(0, FRAME_KIND_DATA, 0, len_a);
        on_lanes = false;
        if (lanes) { // also when empty: the lanes keep one number
            uint8_t len_b = (older) ? 0 : fetch(data[LINK_LANE_B], data_max);
            if (len_b) packed[LINK_LANE_B] = new_packed;
            take(LINK_LANE_B, FRAME_KIND_DATA, 0, len_b);
            on_lanes = (len_b > 0);
        }
        return true;
    }

    // a command, written to Data(0) when Free(): lane A has it, lane B a payload without data under the same number
    void LoadCmd(bool lanes, uint8_t cmd_len, uint8_t _tag = 0)
    {
        take(0, FRAME_KIND_CMD, _tag, cmd_len);
        on_lanes = false;
        if (lanes) take(LINK_LANE_B, FRAME_KIND_DATA, _tag, 0);
    }

    //-- what goes out

    // the payload of a lane, if it has one that fits
    bool Pending(uint8_t lane) const { return arq[lane].pending; }
    bool Fits(uint8_t lane, uint8_t data_room) const { return len[lane] <= data_room && len[lane] <= room_max; }

    void Sent(uint8_t lane)
    {
        arq[lane].Sent();
        if (LINK_LANE_NUM > 1 && lane == LINK_LANE_B) b_answered = false;
    }

    uint8_t* Data(uint8_t lane) { return data[lane]; }
    uint8_t Len(uint8_t lane) const { return len[lane]; }
    uint8_t Kind(uint8_t lane) const { return kind[lane]; }
    bool Packed(uint8_t lane) const { return packed[lane]; }
    uint8_t Tag(uint8_t lane) const { return tag[lane]; } // the sender's own note: whom the payload is for
    bool Left(void) const { return b_left; }
    bool HasRest(void) const { return rest_len || b_left; } // of older data: it goes before a command, which would have its place

    tArqSender arq[LINK_LANE_NUM];

  private:
    // a payload that was cut waits where it was
    uint8_t take_rest(uint8_t data_max)
    {
        uint8_t n = (rest_len < data_max) ? rest_len : data_max;
        memmove(data[LINK_LANE_A], &data[LINK_LANE_A][rest_at], n);
        rest_at += n;
        rest_len -= n;
        return n;
    }

    void take(uint8_t lane, uint8_t _kind, uint8_t _tag, uint8_t _len)
    {
        arq[lane].Take();
        kind[lane] = _kind;
        tag[lane] = _tag;
        len[lane] = _len;
    }

    uint8_t kind[LINK_LANE_NUM];
    bool packed[LINK_LANE_NUM];
    uint8_t tag[LINK_LANE_NUM];
    uint8_t len[LINK_LANE_NUM];
    uint8_t data[LINK_LANE_NUM][FRAME_DATA_MAX];
    bool b_left; // lane B's payload waits for lane A
    uint8_t left_len; // its data
    bool left_acked; // it had arrived, as lane B's answers said
    bool b_answered; // the other end was heard since lane B sent last
    bool left_unsure; // its next answer tells whether what is left had arrived
    uint8_t room_max; // what the mode has
    uint8_t room_now; // what gets through
    uint8_t not_arrived; // in a row
    bool may_cut;
    bool on_lanes; // the payload in flight has one beside it, which comes right after it: this one can not be cut
    uint8_t rest_at, rest_len; // in lane A's data
};


#endif // LINK_SENDER_H
