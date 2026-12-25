//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// How the two ends share a cycle: who has data gets the air
//*******************************************************
// A cycle has room for so many bytes, the ground's frame and the receiver's answer together. Every frame says its own
// length and the answer follows the frame at once, so what the ground does not use is the receiver's. The ground
// decides: each answer tells how much the receiver has left to send, and the ground's next frame leaves room for it.
// With data waiting on both sides it is half each. While the receiver has data now and then, the ground's frames leave room
// for a small answer: its next message goes in the cycle it comes in, not in the one after it was told.
// A receiver that hears nothing answers when a half frame would have ended, with half a cycle at most. Where the ground
// may be sending a longer one, because it was told that it can or did so last, the receiver waits for the end of the
// longest and answers with what is left then: it never talks over a frame still on its way.
// Frames longer than half go only while the frames arrive: they are lost more easily.
#ifndef SHARE_H
#define SHARE_H
#pragma once


#include <inttypes.h>


#define SHARE_LONG_AFTER  8 // frames heard in a row before one longer than half
#define SHARE_SMALL  32 // data bytes of a small answer
#define SHARE_SMALL_CYCLES  64 // since the receiver had data last


typedef struct
{
    uint8_t sum; // bytes a cycle has room for
    uint8_t half; // the longest frame when both have data
    uint8_t cap; // the longest frame at all
    uint8_t empty; // a frame without data: header, link header, nonce and MAC, CRC
} tShareConf;


class tShare
{
  public:
    void Init(const tShareConf& _conf)
    {
        conf = _conf;
        if (conf.cap > conf.sum - conf.empty) conf.cap = conf.sum - conf.empty; // an answer without data always fits
        good = 0;
        room = conf.half;
    }

    const tShareConf& Conf(void) const { return conf; }

  protected:
    void heard(void) { if (good < UINT8_MAX) good++; }
    uint8_t longest(void) const { return (good >= SHARE_LONG_AFTER) ? conf.cap : conf.half; }

    tShareConf conf;
    uint8_t good; // frames heard in a row
    uint8_t room; // what the other end's frame leaves, or has to be left for it
};


class tShareTx : public tShare
{
  public:
    // the receiver's answer; blocked: it has a payload that did not fit, queued: the bytes of it, else the bytes left;
    // data: it brought some
    void Heard(bool blocked, uint8_t queued, bool data)
    {
        heard();
        missed = 0;
        if (data || queued) small = SHARE_SMALL_CYCLES; else if (small) small--;
        if (small && queued < SHARE_SMALL) queued = SHARE_SMALL;
        uint8_t data_max = conf.cap - conf.empty;
        room = conf.sum - conf.empty - ((queued < data_max) ? queued : data_max);
        if (!blocked && room < conf.half) room = conf.half; // what is left can be cut to fit
    }

    void Missed(void)
    {
        good = 0;
        if (missed < UINT8_MAX) missed++;
        if (room > conf.half || missed > 1) room = conf.half;
    }

    // the longest frame with a new payload; one sent again keeps its length, the answer gets less then
    uint8_t Limit(void) const { return (room < longest()) ? room : longest(); }

  private:
    uint8_t missed = 0;
    uint8_t small = 0; // cycles left with room for a small answer
};


class tShareRx : public tShare
{
  public:
    void Heard(uint8_t len)
    {
        heard();
        ground_long = (len > conf.half); // it goes again as it is if the ground misses the answer
        room = (len < conf.sum - conf.empty) ? conf.sum - len : conf.empty; // whatever a broken length says
        if (room > conf.cap) room = conf.cap;
    }

    void Missed(void)
    {
        good = 0;
        room = (ground_long) ? conf.sum - conf.cap : conf.half;
    }

    // what the answer told: with little left here the ground may send a long frame
    void Told(uint8_t queued) { if (conf.empty + queued < conf.sum - conf.half) ground_long = (conf.cap > conf.half); }

    bool GroundLong(void) const { return ground_long; } // the next frame may be longer than half
    uint8_t Room(void) const { return room; } // the longest answer that fits
    uint8_t Limit(void) const { return (room < longest()) ? room : longest(); } // the longest with a new payload

  private:
    bool ground_long = false;
};


#endif // SHARE_H
