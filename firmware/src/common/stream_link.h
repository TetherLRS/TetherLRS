//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Compression, 3rd part: between the serial port and the link
//*******************************************************
// The data goes over the air compressed when both ends can. Nothing is to be set or agreed on: a data frame says whether its
// data is, the other frames whether their sender could read it. An end sends the data as it is until it has heard that, so
// an end that does not know this works too.
// What goes to several receivers does not: it is given up when one of them does not get it. What comes from them does, if
// this end has the memory for a stream of each, and as there is no stream to them that could ask for theirs, a command does.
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
typedef void (*tPortWrite)(uint8_t slot, uint8_t* const buf, uint16_t len);
typedef uint16_t (*tPortRoom)(void);


#ifdef USE_COMPRESSION

#include "stream_coder.h"
#ifndef DEVICE_IS_TRANSMITTER
#include "stream_round.h"
#endif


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
#if defined DEVICE_IS_TRANSMITTER && (defined ESP32 || defined STM32WL || defined STM32G473xx || defined STM32G491xx) // 5 kB each
  #define STREAM_IN_NUM   RX_SLOT_NUM
#else
  #define STREAM_IN_NUM   1
#endif

#define STREAM_SLICE_US   40 // each way, and up to a chunk more
#define STREAM_CHUNK      8 // up to 50 us of an ESP8285
#define STREAM_ASK_MS     300 // so long, and so many cycles, the other end has for a start of its stream
#define STREAM_ASK_CYCLES 10
#define STREAM_WORTH_BYTES 2048
#define STREAM_FULL_MS    2000 // so long after more than two cycles' data waited last, the floats are still rounded


class tStreamLink
{
  public:
    void Init(tPortRead _read, tPortWrite _write, tPortRoom _room)
    {
        read = _read;
        write = _write;
        room = _room;
        up = 0;
        on = false;
        got = at = 0;
        sent = received = 0;
        still_ms = 0;
        wrote = stuck = start_due = false;
        in_sum = out_sum = 0;
        ahead_max = 0;
        full_ms = 0;
        may_round = false;
        asked_num = 0;
        turn = 0;
        for (uint8_t s = 0; s < STREAM_IN_NUM; s++) {
            ins[s].ask_ms = 0;
            ins[s].takes = ins[s].packs = ins[s].unread = false;
            ins[s].dec.Init();
        }
    }

    // once a cycle. connected: a bit for each other end. wanted: there is one, and both ends send. data_max: so much can go
    // out in it
    void Cycle(uint8_t connected, bool _wanted, uint16_t data_max, uint16_t _frame_ms)
    {
        wanted = _wanted;
        frame_ms = _frame_ms;
        ahead_max = 2 * data_max;
        if (full_ms > frame_ms) full_ms -= frame_ms; else full_ms = 0;
        for (uint8_t s = 0; s < STREAM_IN_NUM; s++) { // what arrived still goes out
            if ((up & ~connected) & (1 << s)) ins[s].takes = ins[s].packs = false; // until it is heard again
            if (ins[s].ask_ms > frame_ms) ins[s].ask_ms -= frame_ms; else ins[s].ask_ms = 0;
        }
        up = connected;
        if (!connected) {
            on = false;
            return;
        }

        tIn* in = &ins[0];
        bool can = (wanted && in->takes);
        if (can && !on) {
            enc.Start(in->dec.Broken());
            if (in->dec.Broken()) Ask(0); // it asks as well
            got = at = 0;
#ifndef DEVICE_IS_TRANSMITTER
            round.Init();
#endif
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

        if (in->dec.Asked()) start_due = true;
        if (in->dec.Anew()) start_due = true;
        if (!on || !enc.HasRoom()) return;
        if (start_due) enc.Restart();
        start_due = false;
        if (in->unread && in->dec.Lost() && !in->ask_ms) {
            enc.AskStart();
            Ask(0);
        }
    }

    //-- several receivers

    // Tx: whether a receiver's stream is to start, now that it told that it knows how; Ask() when the command goes
    bool StartDue(uint8_t slot) const
    {
        if (STREAM_IN_NUM < RX_SLOT_NUM || slot >= STREAM_IN_NUM) return false; // all of them or none
        const tIn* in = &ins[slot];
        return in->takes && !in->ask_ms && (in->dec.Lost() || !in->packs);
    }

    // not again before the answer had the time to come
    void Ask(uint8_t slot)
    {
        tIn* in = &ins[slot];
        if (in->unread) asked_num++;
        in->unread = false;
        in->ask_ms = (STREAM_ASK_CYCLES * frame_ms > STREAM_ASK_MS) ? STREAM_ASK_CYCLES * frame_ms : STREAM_ASK_MS;
    }

    // Rx: that command came
    void Start(void)
    {
        ins[0].takes = true;
        start_due = true;
    }

    //-- the frames' bit

    bool Takes(void) const { return wanted; }

    void Heard(uint8_t slot, bool is_data, bool packed)
    {
        if (slot >= STREAM_IN_NUM) return;
        if (is_data) ins[slot].packs = packed;
        if (packed) ins[slot].takes = true;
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

    void Put(uint8_t slot, uint8_t* const buf, uint8_t len)
    {
        if (!len || slot >= STREAM_IN_NUM) return; // of a lane that had nothing to bring
        ins[slot].dec.Put(buf, len);
        if (ins[slot].dec.Lost()) ins[slot].unread = true;
    }

    // The link is gone, and nobody knows whether all that was acked is here. Else the stream goes on where it was: the
    // other end may not have noticed, and sends its payload until it is acked
    void Break(void) { ins[0].dec.Break(); }

    // whether the next cycle's data, so much from each end, may find no room. A port that takes nothing any more has nobody
    // who reads: see port_hold.h
    bool Hold(uint16_t data_max)
    {
        if (still_ms >= PORT_DEAD_MS) return false;
        for (uint8_t s = 0; s < STREAM_IN_NUM; s++) if (ins[s].dec.Room() < data_max) return true;
        return false;
    }

    // whether all the data that comes is
    bool Packed(void) const
    {
        for (uint8_t s = 0; s < STREAM_IN_NUM; s++) if ((up & (1 << s)) && !ins[s].packs) return false;
        return up && up < (1 << STREAM_IN_NUM);
    }

    //-- in the main loop

    void Do(void)
    {
        if (on) encode();
        decode();
    }

    // bytes at the serial port since it was asked last
    uint16_t Sent(void) { uint16_t n = sent; sent = 0; return n; }
    uint16_t Received(void) { uint16_t n = received; received = 0; return n; }

    bool may_round; // telemetry's floats, while the link is full
    uint16_t asked_num; // times the other end's stream made no sense: a payload got lost, or came twice

  private:
    // another end's stream
    typedef struct {
        tStreamDecoder<STREAM_IN, STREAM_IN_FIFO> dec;
        uint16_t ask_ms;
        bool takes; // it could read one
        bool packs; // its data is one
        bool unread; // something came that made no sense
    } tIn;

    // no more than the next payloads take: at the port it is not old yet, see mavlink_coalesce.h
    bool enc_has_room(void) { return enc.HasRoom() && enc.Available() < ahead_max; }

    void encode(void)
    {
        uint16_t t_us = micros16();
        do {
            if (at >= got) {
                at = 0;
                got = (enc_has_room()) ? take() : 0;
            }
            while (at < got && enc_has_room()) enc.Put(chunk[at++]);
            if (!enc_has_room()) full_ms = STREAM_FULL_MS;
        } while (got && at >= got && (uint16_t)(micros16() - t_us) < STREAM_SLICE_US);
    }

    uint8_t take(void)
    {
#ifdef DEVICE_IS_TRANSMITTER
        uint8_t n = read(chunk, STREAM_CHUNK);
        uint8_t len = n;
#else
        uint8_t buf[STREAM_CHUNK];
        uint8_t n = read(buf, sizeof(buf));
        uint8_t len = 0;
        for (uint8_t i = 0; i < n; i++) len += round.Put(buf[i], may_round && full_ms, &chunk[len]);
#endif
        sent += n;
        in_sum += n;
        return len;
    }

    // of one end as long as there is something, so that what came together also goes out together
    void decode(void)
    {
        uint16_t t_us = micros16();
        uint8_t buf[STREAM_CHUNK];
        uint8_t nothing = 0;
        do {
            tIn* in = &ins[turn];
            uint8_t n = 0;
            if (!in->dec.Lost()) {
                uint16_t space = room();
                bool dead = (still_ms >= PORT_DEAD_MS);
                uint8_t most = (dead || space > sizeof(buf)) ? sizeof(buf) : space;
                if (!most) { stuck = true; return; }
                while (n < most && in->dec.Get(&buf[n])) n++;
                if (in->dec.Lost()) in->unread = true;
                if (n) {
                    if (n <= space) wrote = true; else stuck = true;
                    write(turn, buf, n);
                    received += n;
                }
                if (n == most) continue;
            }
            if (++turn >= STREAM_IN_NUM) turn = 0;
            nothing++;
        } while (nothing < STREAM_IN_NUM && (uint16_t)(micros16() - t_us) < STREAM_SLICE_US);
    }

    tPortRead read;
    tPortWrite write;
    tPortRoom room;
    tStreamEncoder<STREAM_OUT, 512> enc;
    tIn ins[STREAM_IN_NUM];
    uint8_t turn; // whose stream is read
#ifndef DEVICE_IS_TRANSMITTER
    tStreamRound round;
#endif
    uint8_t chunk[STREAM_CHUNK + 4]; // from the port, and what is left of a float
    uint8_t got, at;
    uint16_t sent, received;
    uint32_t in_sum, out_sum; // of the last STREAM_WORTH_BYTES or so
    uint16_t ahead_max;
    uint16_t full_ms;
    uint16_t still_ms; // the port took nothing
    uint16_t frame_ms;
    bool wanted;
    uint8_t up; // a bit for each other end
    bool on;
    bool wrote, stuck;
    bool start_due;
};

#else

class tStreamLink
{
  public:
    void Init(tPortRead _read, tPortWrite _write, tPortRoom _room) {}
    void Cycle(uint8_t connected, bool wanted, uint16_t data_max, uint16_t frame_ms) {}
    bool StartDue(uint8_t slot) const { return false; }
    void Ask(uint8_t slot) {}
    void Start(void) {}
    bool Takes(void) const { return false; }
    void Heard(uint8_t slot, bool is_data, bool packed) {}
    bool On(void) const { return false; }
    void Again(void) {}
    uint8_t Read(uint8_t* const buf, uint8_t len_max) { return 0; }
    uint16_t Worth(uint16_t len) const { return len; }
    uint16_t Waiting(uint16_t at_port) { return 0; }
    void Put(uint8_t slot, uint8_t* const buf, uint8_t len) {}
    void Break(void) {}
    bool Hold(uint16_t data_max) { return false; }
    bool Packed(void) const { return false; }
    void Do(void) {}
    uint16_t Sent(void) { return 0; }
    uint16_t Received(void) { return 0; }

    bool may_round;
};

#endif


#endif // STREAM_LINK_H
