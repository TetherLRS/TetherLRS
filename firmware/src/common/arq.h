//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Each payload arrives once and in order, or is given up
//*******************************************************
// A payload has a number, 0 to 7, and goes out again every cycle until the other end has it: every frame back carries
// the number of the last payload that arrived. Only a payload moves the number on. A frame without one has no number,
// is not sent again and waits for no answer.
// One payload in flight, numbered and acked in the frames back, is the way of mLRS's ARQ by OlliW. There the ack is one
// bit, so the payload after one that was given up looked acked before it arrived; with the whole number it does not.
#ifndef ARQ_H
#define ARQ_H
#pragma once


#include <inttypes.h>


#define ARQ_SEQ_MASK        0x07
#define ARQ_TRIES_FOREVER   0
#define ARQ_TRIES_SHARED    9 // transparent data that several receivers wait for together


class tArqSender
{
  public:
    void Init(void)
    {
        seq = 0;
        tries = 0;
        tries_max = ARQ_TRIES_FOREVER;
        pending = false;
        acked = false;
    }

    // a payload that has gone out so many times makes room for a newer one, if there is any
    void SetTries(uint8_t _tries_max) { tries_max = _tries_max; }

    void Drop(void) { pending = false; acked = false; } // the link is gone, nobody waits for it

    void Answer(bool has_it) { acked = pending && has_it; if (acked) pending = false; }
    void NoAnswer(void) { acked = false; }
    bool Has(uint8_t ack) const { return ack == seq; }

    // nothing is in flight: the next number must not be the one the other end took last, or it would look acked
    void Skip(uint8_t ack) { if (((ack - seq) & ARQ_SEQ_MASK) == 1) seq = ack; }

    bool Free(void) const { return !pending || (tries_max != ARQ_TRIES_FOREVER && tries >= tries_max); }
    void Take(void) { seq = (seq + 1) & ARQ_SEQ_MASK; tries = 0; pending = true; }
    void Sent(void) { if (tries < UINT8_MAX) tries++; }
    void NotSent(void) { if (tries) tries--; }

    uint8_t seq; // of the payload in flight, or the last one
    uint8_t tries; // times it went out
    uint8_t tries_max;
    bool pending; // it is not acked yet
    bool acked; // the last answer acked it
};


class tArqReceiver
{
  public:
    void Init(void) { seq = 0; known = false; lost = false; }

    void Drop(void) { known = false; } // the link is gone; the ack stays the last payload's

    // a payload came: true when it is a new one; lost then tells that one before it never came. to_the_end: its sender
    // does not go on before it is acked, so after a loss of the link the same number is still the same payload
    bool Payload(uint8_t _seq, bool to_the_end = false)
    {
        uint8_t step = (_seq - seq) & ARQ_SEQ_MASK;
        bool fresh = (!known && !to_the_end) || step != 0;
        lost = !known || step > 1;
        seq = _seq & ARQ_SEQ_MASK;
        known = true;
        return fresh;
    }

    uint8_t seq; // of the last payload: the ack
    bool known; // there was one since the link came up
    bool lost;
};


#endif // ARQ_H
