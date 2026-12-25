//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Compression, 3rd part: between the serial port and the link
//*******************************************************
// The data of one receiver goes over the air compressed when both ends can. Nothing is to be set or agreed on: a data frame
// says whether its data is, the other frames whether their sender could read it. An end sends the data as it is until it has
// heard that, so an end that does not know this works too.
// What it takes is done in the main loop's spare time, a slice at a time: the link's own work waits for none of it.
// What the serial port has no room for waits as it came over the air, it takes the least there.
#ifndef STREAM_LINK_H
#define STREAM_LINK_H
#pragma once


#include "port_hold.h"


#if defined ESP32 || defined ESP8266 || defined STM32WL || defined STM32L4 || defined STM32F3 || \
    defined STM32G473xx || defined STM32G491xx || \
    (defined STM32G431xx && !defined DEVICE_HAS_DRONECAN && !defined DEVICE_HAS_DRONECAN_FD) // it takes 8 kB of RAM
#define USE_COMPRESSION
#endif


typedef uint16_t (*tPortRead)(uint8_t* const buf, uint16_t len_max);
typedef void (*tPortWrite)(uint8_t* const buf, uint16_t len);
typedef uint16_t (*tPortRoom)(void);


#ifdef USE_COMPRESSION

#include "stream_coder.h"


// both ends have to have the same. What a vehicle sends has more kinds of messages, and longer ones, than what it is sent
#define STREAM_DOWN       1536, 32
#define STREAM_UP         512, 20

#ifdef DEVICE_IS_TRANSMITTER
  #define STREAM_OUT      STREAM_UP
  #define STREAM_IN       STREAM_DOWN
#else
  #define STREAM_OUT      STREAM_DOWN
  #define STREAM_IN       STREAM_UP
#endif
#if defined STM32G431xx // never two lanes
  #define STREAM_IN_FIFO  512
#else
  #define STREAM_IN_FIFO  1024
#endif

#define STREAM_SLICE_US   40 // each way, and up to a chunk more
#define STREAM_CHUNK      16
#define STREAM_ASK_MS     300 // so long, and so many cycles, the other end has for a start of its stream
#define STREAM_ASK_CYCLES 10
#define STREAM_WORTH_BYTES 2048


class tStreamLink
{
  public:
    void Init(tPortRead _read, tPortWrite _write, tPortRoom _room)
    {
        read = _read;
        write = _write;
        room = _room;
        up = on = other_takes = other_packs = false;
        got = at = 0;
        sent = received = 0;
        still_ms = ask_ms = 0;
        wrote = stuck = start_due = unread = false;
        in_sum = out_sum = 0;
        ahead_max = 0;
        asked_num = 0;
        dec.Init();
    }

    // once a cycle. wanted: one receiver, and both ends send. data_max: so much can go out in it
    void Cycle(bool connected, bool _wanted, uint16_t data_max, uint16_t frame_ms)
    {
        wanted = _wanted;
        ahead_max = 2 * data_max;
        if (!connected) { // what arrived still goes out
            if (up) other_takes = other_packs = false; // until it is heard again
            up = on = false;
            return;
        }
        up = true;

        bool can = (wanted && other_takes);
        if (can && !on) {
            enc.Start(dec.Broken());
            if (dec.Broken()) ask_later(frame_ms); // it asks as well
            got = at = 0;
            in_sum = out_sum = 0;
            start_due = false;
        }
        on = can;

        if (wrote) {
            still_ms = 0;
        } else if (stuck && still_ms < PORT_DEAD_MS) {
            still_ms += (frame_ms < PORT_DEAD_MS / PORT_DEAD_FRAMES) ? frame_ms : PORT_DEAD_MS / PORT_DEAD_FRAMES + 1;
        }
        wrote = stuck = false;

        if (ask_ms > frame_ms) ask_ms -= frame_ms; else ask_ms = 0;
        if (dec.Asked()) start_due = true;
        if (dec.Anew()) start_due = true;
        if (!on || !enc.HasRoom()) return;
        if (start_due) enc.Restart();
        start_due = false;
        if (unread && dec.Lost() && !ask_ms) {
            unread = false;
            enc.AskStart();
            asked_num++;
            ask_later(frame_ms);
        }
    }

    //-- the frames' bit

    bool Takes(void) const { return wanted; }

    void Heard(bool is_data, bool packed)
    {
        if (is_data) other_packs = packed;
        if (packed) other_takes = true;
    }

    //-- what goes out

    bool On(void) const { return on; }

    // a payload in flight was given up: its stream begins anew with the next cycle
    void Again(void) { on = false; }

    // the next payload
    uint8_t Read(uint8_t* const buf, uint8_t len_max)
    {
        encode();
        uint8_t len = enc.GetBuf(buf, len_max);
        out_sum += len;
        if (out_sum >= STREAM_WORTH_BYTES) { in_sum /= 2; out_sum /= 2; }
        return len;
    }

    // len over the air carry about so much
    uint16_t Worth(uint16_t len) const
    {
        return (on && out_sum >= STREAM_WORTH_BYTES / 4 && in_sum > out_sum) ? (uint32_t)len * in_sum / out_sum : len;
    }

    uint16_t Waiting(uint16_t at_port) { return enc.Available() + (got - at + at_port) / 3; } // about so much over the air

    //-- what came in

    void Put(uint8_t* const buf, uint8_t len)
    {
        if (!len) return; // of a lane that had nothing to bring
        dec.Put(buf, len);
        if (dec.Lost()) unread = true;
    }

    // The link is gone, and nobody knows whether all that was acked is here. Else the stream goes on where it was: the
    // other end may not have noticed, and sends its payload until it is acked
    void Break(void) { dec.Break(); }

    // whether the next cycle's data may find no room. A port that takes nothing any more has nobody who reads: see port_hold.h
    bool Hold(uint16_t data_max) { return dec.Room() < data_max && still_ms < PORT_DEAD_MS; }
    bool Packed(void) const { return other_packs; }

    //-- in the main loop

    void Do(void)
    {
        if (on) encode();
        decode();
    }

    // bytes at the serial port since it was asked last
    uint16_t Sent(void) { uint16_t n = sent; sent = 0; return n; }
    uint16_t Received(void) { uint16_t n = received; received = 0; return n; }

    uint16_t asked_num; // times the other end's stream made no sense: a payload got lost, or came twice

  private:
    // not again before the answer had the time to come
    void ask_later(uint16_t frame_ms) { ask_ms = (STREAM_ASK_CYCLES * frame_ms > STREAM_ASK_MS) ? STREAM_ASK_CYCLES * frame_ms : STREAM_ASK_MS; }

    // no more than the next payloads take: at the port it is not old yet, see mavlink_coalesce.h
    bool enc_has_room(void) { return enc.HasRoom() && enc.Available() < ahead_max; }

    void encode(void)
    {
        uint16_t t_us = micros16();
        do {
            if (at >= got) {
                at = 0;
                got = (enc_has_room()) ? read(chunk, sizeof(chunk)) : 0;
                sent += got;
                in_sum += got;
            }
            while (at < got && enc_has_room()) enc.Put(chunk[at++]);
        } while (got && at >= got && (uint16_t)(micros16() - t_us) < STREAM_SLICE_US);
    }

    void decode(void)
    {
        uint16_t t_us = micros16();
        uint8_t buf[STREAM_CHUNK];
        uint8_t n;
        do {
            if (dec.Lost()) return;
            uint16_t space = room();
            bool dead = (still_ms >= PORT_DEAD_MS);
            uint8_t most = (dead || space > sizeof(buf)) ? sizeof(buf) : space;
            if (!most) { stuck = true; return; }
            n = 0;
            while (n < most && dec.Get(&buf[n])) n++;
            if (dec.Lost()) unread = true;
            if (!n) return;
            if (n <= space) wrote = true; else stuck = true;
            write(buf, n);
            received += n;
        } while (n == sizeof(buf) && (uint16_t)(micros16() - t_us) < STREAM_SLICE_US);
    }

    tPortRead read;
    tPortWrite write;
    tPortRoom room;
    tStreamEncoder<STREAM_OUT, 512> enc;
    tStreamDecoder<STREAM_IN, STREAM_IN_FIFO> dec;
    uint8_t chunk[STREAM_CHUNK]; // from the port
    uint8_t got, at;
    uint16_t sent, received;
    uint32_t in_sum, out_sum; // of the last STREAM_WORTH_BYTES or so
    uint16_t ahead_max;
    uint16_t still_ms; // the port took nothing
    uint16_t ask_ms;
    bool wanted;
    bool up;
    bool on;
    bool other_takes;
    bool other_packs;
    bool wrote, stuck;
    bool start_due;
    bool unread; // something came that made no sense
};

#else

class tStreamLink
{
  public:
    void Init(tPortRead _read, tPortWrite _write, tPortRoom _room) {}
    void Cycle(bool connected, bool wanted, uint16_t data_max, uint16_t frame_ms) {}
    bool Takes(void) const { return false; }
    void Heard(bool is_data, bool packed) {}
    bool On(void) const { return false; }
    void Again(void) {}
    uint8_t Read(uint8_t* const buf, uint8_t len_max) { return 0; }
    uint16_t Worth(uint16_t len) const { return len; }
    uint16_t Waiting(uint16_t at_port) { return 0; }
    void Put(uint8_t* const buf, uint8_t len) {}
    void Break(void) {}
    bool Hold(uint16_t data_max) { return false; }
    bool Packed(void) const { return false; }
    void Do(void) {}
    uint16_t Sent(void) { return 0; }
    uint16_t Received(void) { return 0; }
};

#endif


#endif // STREAM_LINK_H
