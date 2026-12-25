//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// A queue of bytes
//*******************************************************
#ifndef FIFO_H
#define FIFO_H
#pragma once


#include <inttypes.h>
#include <string.h>


// holds SIZE - 1 bytes. All zero is an empty one, so a static one needs no Init()
template <class T, uint16_t SIZE> class tFifo
{
  public:
    static_assert(sizeof(T) == 1 && !(SIZE & (SIZE - 1)), "tFifo is for bytes, its size a power of 2");

    void Init(void) { in = out = 0; }
    void Flush(void) { in = out = 0; }

    uint16_t Available(void) const { return (uint16_t)(in - out) & (SIZE - 1); }
    uint16_t Room(void) const { return SIZE - 1 - Available(); }
    bool HasSpace(uint16_t len) const { return Room() >= len; }
    bool IsFull(void) const { return !Room(); }

    bool Put(T c)
    {
        if (IsFull()) return false;
        buf[in] = c;
        in = (in + 1) & (SIZE - 1);
        return true;
    }

    // what there is room for
    void PutBuf(const void* const from, uint16_t len)
    {
        uint16_t room = Room();
        if (len > room) len = room;
        uint16_t first = SIZE - in; // up to the end of buf
        if (first > len) first = len;
        memcpy(buf + in, from, first);
        memcpy(buf, (const uint8_t*)from + first, len - first);
        in = (in + len) & (SIZE - 1);
    }

    T Get(void) // 0 when there is none
    {
        if (in == out) return 0;
        T c = buf[out];
        out = (out + 1) & (SIZE - 1);
        return c;
    }

    // what is there, up to len_max
    uint16_t GetBuf(void* const to, uint16_t len_max)
    {
        uint16_t len = Available();
        if (len > len_max) len = len_max;
        uint16_t first = SIZE - out;
        if (first > len) first = len;
        memcpy(to, buf + out, first);
        memcpy((uint8_t*)to + first, buf, len - first);
        out = (out + len) & (SIZE - 1);
        return len;
    }

  private:
    uint16_t in; // where the next byte goes
    uint16_t out; // and the oldest one is
    T buf[SIZE];
};


#endif // FIFO_H
