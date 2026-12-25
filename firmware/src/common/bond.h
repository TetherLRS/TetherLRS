//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Bonded radios: two lanes, A on radio 1 and B on radio 2, each with its own ARQ
//*******************************************************
// The sender takes new data for both lanes only when both are free (tTransmitArq::WouldAdvance on each), A gets the
// first bytes and B the next, and both carry the same seq no. So the receiving side can put A's payload out at once
// and hold B's until A's of the same cycle is there: the order out is always A, B, A, B. A B whose A never came
// (the retries ran out) goes out before the next A, so what did arrive keeps its order.
// When the lanes become one frame on both radios, what is left goes on lane A: its payload, which may be cut then, and lane
// B's behind it. One that is held here would go out before the rest of A's, so it has to come again.
#ifndef BOND_H
#define BOND_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include "arq.h"
#include "frame_types.h"
#include "link_sender.h"


#define BOND_LANE_A  0
#define BOND_LANE_B  1
#define BOND_DATA_MAX  (FRAME_HALF_LEN_MAX - FRAME_HEADER_LEN - FRAME_CRC_LEN) // bonded radios send half frames at most


class tBondReorder
{
  public:
    void Init(void (*_emit)(uint8_t* const data, uint8_t len, bool packed));
    void Accepted(uint8_t lane, uint8_t seq_no, uint8_t* const data, uint8_t len, bool packed);
    void GiveUp(tArqReceiver* const rarq_b);
    void Drop(void);

  private:
    void (*emit)(uint8_t* const data, uint8_t len, bool packed);
    uint8_t out_seq_a; // the seq no of the last A put out
    bool out_a_valid;
    uint8_t hold[(LINK_LANE_NUM > 1) ? BOND_DATA_MAX : 1]; // one radio has no lane B
    uint8_t hold_len;
    uint8_t hold_seq;
    bool hold_packed;
    bool hold_valid;
};


void tBondReorder::Init(void (*_emit)(uint8_t* const data, uint8_t len, bool packed))
{
    emit = _emit;
    out_seq_a = 0;
    out_a_valid = false;
    hold_len = 0;
    hold_seq = 0;
    hold_packed = false;
    hold_valid = false;
}


void tBondReorder::Accepted(uint8_t lane, uint8_t seq_no, uint8_t* const data, uint8_t len, bool packed)
{
    if (LINK_LANE_NUM < 2) { emit(data, len, packed); return; }

    if (lane == BOND_LANE_A) {
        if (hold_valid && hold_seq != seq_no) { // a B whose A never came: out before this newer A
            emit(hold, hold_len, hold_packed);
            hold_valid = false;
        }
        emit(data, len, packed);
        out_seq_a = seq_no;
        out_a_valid = true;
        if (hold_valid && hold_seq == seq_no) { // B was waiting for this A
            emit(hold, hold_len, hold_packed);
            hold_valid = false;
        }
        return;
    }

    // lane B
    if (out_a_valid && out_seq_a == seq_no) { // its A is out already
        emit(data, len, packed);
        return;
    }
    if (hold_valid && hold_seq != seq_no) emit(hold, hold_len, hold_packed); // an older B still waiting: its A is lost, out in order
    if (len > sizeof(hold)) len = sizeof(hold);
    memcpy(hold, data, len);
    hold_len = len;
    hold_seq = seq_no;
    hold_packed = packed;
    hold_valid = true;
}


// the lanes become one frame: the ack is again of the payload before the one held, and its sender knows that it is left
void tBondReorder::GiveUp(tArqReceiver* const rarq_b)
{
    if (hold_valid) rarq_b->seq = (rarq_b->seq - 1) & ARQ_SEQ_MASK;
    hold_valid = false;
}


// the link is gone: the numbers of the next one are its own, a lane B payload would go by an old A's
void tBondReorder::Drop(void)
{
    if (LINK_LANE_NUM < 2) return;
    if (hold_valid) emit(hold, hold_len, hold_packed);
    hold_valid = false;
    out_a_valid = false;
}


#endif // BOND_H
