//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Compression, 2nd half: the bytes that go over the air
//*******************************************************
// A range coder writes down for each byte whether the model's guess was right, which costs the less the surer the guess
// was, and if not the byte itself, or in a payload how far it is from the guess: small changes cost less. The result is
// one long stream, cut into payloads wherever a frame ends. The link delivers it whole and in order while it lasts, or
// both ends would no longer have the same model.
//   - a payload that is not full ends with a flush, so all that went in can be read out
//   - a start is a mark at the begin of a payload: from there on both begin anew. The sender makes one when the link comes up,
//     and when the other end asks for it, since what that one hears makes no sense. A start of the link says as well when
//     its sender can not read the other end's stream; an answer never does, or the two would go on starting for ever
//   - every so many bytes comes a check of them, in case a spoiled frame got by the CRC
// The decoder takes its bytes one by one, and decides as soon as whatever may come after cannot change it any more. So the bytes a
// flush needs are the ones it reads.
#ifndef STREAM_CODER_H
#define STREAM_CODER_H
#pragma once


#include "stream_model.h"
#include "libs/fifo.h"


#define STREAM_VERSION       2 // another one when the model or the coder change: both ends have to run the same
#define STREAM_START_LEN     4
#define STREAM_CHECK_BYTES   1024

const uint8_t stream_start[STREAM_START_LEN - 1] = { 0xC5, 0x54, 0x4B + STREAM_VERSION }; // and:
#define STREAM_START_BOTH    0x9E // the other end's stream too
#define STREAM_START_THIS    0x61


typedef enum { // written as a guess that was wrong, and the guess as the byte
    STREAM_ESC_FLUSH = 0,
    STREAM_ESC_ASK, // for a start of the other end's stream
    STREAM_ESC_NUM,
} STREAM_ESC_ENUM;


uint8_t stream_sum(uint8_t sum, uint8_t c) { return (uint8_t)((sum << 3) | (sum >> 5)) + c; }


//-------------------------------------------------------
// Encoder
//-------------------------------------------------------

#define STREAM_ROOM  32 // more than one byte makes with a check, a question, a flush and a start


template <uint16_t PLACES, uint8_t KINDS, uint16_t FIFO> class tStreamEncoder
{
  public:
    // the link is up: what was to be sent before is gone. both: the other end's stream has to begin anew as well
    void Start(bool both)
    {
        fifo.Init();
        start_after = 0;
        begin((both) ? STREAM_START_BOTH : STREAM_START_THIS);
    }

    // the other end asks for it: it can not read what is made already
    void Restart(void)
    {
        if (start_after || starting) return; // one is on its way
        fifo.Init();
        begin(STREAM_START_THIS);
    }

    // the other end's stream makes no sense. Its end may find the same of this one: the question comes with a start, after
    // what is made already
    void AskStart(void)
    {
        if (!start_after && !starting) {
            flush();
            start_after = fifo.Available();
            begin(STREAM_START_THIS);
        }
        escape(STREAM_ESC_ASK);
    }

    bool HasRoom(void) { return fifo.HasSpace(STREAM_ROOM + behind); }

    void Put(uint8_t c)
    {
        uint8_t g = model.Guess();
        uint8_t g2 = model.Guess2();
        put_bit(model.Chance(), c == g);
        if (c != g) {
            if (model.HasChange()) {
                put_change(c - g);
            } else {
                if (g2 != g) put_bit(model.Chance2(), c == g2);
                if (g2 == g || c != g2) put_raw(c ^ g, 8);
            }
        }
        model.Next(c);
        dirty = true;
        sum = stream_sum(sum, c);
        if (++sum_cnt >= STREAM_CHECK_BYTES) {
            put_raw(sum, 8);
            sum_cnt = 0;
        }
    }

    // a payload: all there is when it has the room, else the next part
    uint8_t GetBuf(uint8_t* const buf, uint8_t len_max)
    {
        if (starting && len_max < 2 * STREAM_START_LEN) return 0; // whole, or it is none
        if (dirty && !start_after && fifo.Available() < len_max) flush();
        uint16_t len = fifo.Available();
        if (start_after && len > start_after) len = start_after;
        if (len > len_max) len = len_max;
        fifo.GetBuf(buf, len);
        starting = false;
        if (start_after) {
            start_after -= len;
            if (!start_after) starting = true;
        }
        return len;
    }

    uint16_t Available(void) { return fifo.Available() + ((dirty) ? 2 : 0); }

  private:
    void begin(uint8_t mark)
    {
        fifo.PutBuf((void*)stream_start, STREAM_START_LEN - 1);
        fifo.Put(mark);
        starting = !start_after;
        model.Init();
        coder_init();
        sum = 0;
        sum_cnt = 0;
    }

    void coder_init(void)
    {
        low = 0;
        range = UINT32_MAX;
        behind = 0;
        has_first = false;
        dirty = false;
    }

    void escape(uint8_t what)
    {
        put_bit(model.Chance(), false);
        if (model.HasChange()) {
            put_change(0);
        } else {
            if (model.Guess2() != model.Guess()) put_bit(model.Chance2(), false);
            put_raw(0, 8);
        }
        put_raw(what, 2);
        dirty = true;
    }

    // its size, which way, and what is below its top bit. A size of 8 is -128 only: the other way it is an escape
    void put_change(uint8_t d)
    {
        uint8_t s = (d) ? model.Size(d) : 8;
        uint16_t* t = model.ChanceSize();
        uint16_t* way = model.ChanceWay();
        uint8_t n = 1;
        for (uint8_t k = 4; k; k >>= 1) {
            bool b = (s - 1) & k;
            put_bit(&t[n], b);
            n = n * 2 + b;
        }
        put_bit(way, d & 0x80);
        if (s < 2 || s == 8) return;
        uint8_t rest = ((d & 0x80) ? (uint8_t)-d : d) & ((1 << (s - 1)) - 1);
        bool top = rest >> (s - 2);
        put_bit(model.ChanceNext(s), top);
        if (s > 2) put_raw(rest & ((1 << (s - 2)) - 1), s - 2);
    }

    void flush(void)
    {
        if (!dirty) return;
        escape(STREAM_ESC_FLUSH);
        // the shortest number that lies within the range whatever comes after it
        uint8_t n = 1;
        uint32_t rest;
        uint64_t v;
        for (;; n++) {
            rest = (n >= 4) ? 0 : UINT32_MAX >> (8 * n);
            v = (low + rest) & ~(uint64_t)rest;
            if (v + rest < low + range) break;
        }
        low = v;
        for (uint8_t i = 0; i <= n; i++) shift(); // one more, the last one stays behind
        coder_init();
    }

    void put_bit(uint16_t* const chance, bool right)
    {
        norm();
        uint32_t bound = (range >> 16) * *chance;
        if (right) {
            range = bound;
        } else {
            low += bound;
            range -= bound;
        }
        model.Learn(chance, right);
    }

    void put_raw(uint8_t v, uint8_t bits)
    {
        norm();
        range >>= bits;
        low += (uint64_t)range * v;
    }

    void norm(void)
    {
        while (range < (1UL << 24)) {
            range <<= 8;
            shift();
        }
    }

    // the top byte goes out, but the one before it only when no carry can reach it any more
    void shift(void)
    {
        if ((uint32_t)low < 0xFF000000UL || (low >> 32)) {
            uint8_t carry = low >> 32;
            if (has_first) fifo.Put(first + carry);
            for (; behind; behind--) fifo.Put(0xFF + carry);
            has_first = true;
            first = (uint32_t)low >> 24;
        } else {
            behind++;
        }
        low = (uint32_t)low << 8;
    }

    tStreamModel<PLACES, KINDS> model;
    tFifo<uint8_t, FIFO> fifo;
    uint64_t low;
    uint32_t range;
    uint16_t behind; // 0xFF bytes after first
    uint8_t first;
    bool has_first;
    bool dirty; // there is something in it a flush has to bring out
    bool starting; // the next payload begins with a start
    uint16_t start_after; // bytes until one
    uint8_t sum;
    uint16_t sum_cnt;
};


//-------------------------------------------------------
// Decoder
//-------------------------------------------------------

template <uint16_t PLACES, uint8_t KINDS, uint16_t FIFO> class tStreamDecoder
{
  public:
    void Init(void)
    {
        fifo.Init();
        start_in = 0;
        has_start = false;
        lost = true;
        broken = false;
        asked = false;
        anew = false;
    }

    // a payload may be missing: what is here still goes out, what comes then has to begin with a start
    void Break(void) { broken = true; }

    // whatever comes makes no sense until there is a start
    void Lose(void) { Init(); }
    bool Lost(void) const { return lost; }
    bool Broken(void) const { return lost || broken; }

    // the other end wants a start of this one's stream
    bool Asked(void) { bool a = asked; asked = false; return a; }

    // it began its stream anew though this end could read it, and wants this one's to: it lost it with the link
    bool Anew(void) { bool a = anew; anew = false; return a; }

    bool HasSpace(uint16_t len) { return fifo.HasSpace(len); }
    uint16_t Room(void) { return FIFO - 1 - fifo.Available(); }

    // a payload as it came
    void Put(uint8_t* const buf, uint8_t len)
    {
        uint8_t mark = (len >= STREAM_START_LEN && !memcmp(buf, stream_start, STREAM_START_LEN - 1)) ? buf[STREAM_START_LEN - 1] : 0;
        bool start = (mark == STREAM_START_BOTH || mark == STREAM_START_THIS);
        if (start) {
            if (!lost && !broken && mark == STREAM_START_BOTH) anew = true;
            if (lost || has_start) { // nobody needs what is before it
                fifo.Init();
                begin();
            } else {
                start_in = fifo.Available();
                has_start = true;
            }
        }
        if (broken && !start) Lose();
        broken = false;
        if (lost) return;
        uint8_t from = (start) ? STREAM_START_LEN : 0;
        if (!fifo.HasSpace(len - from)) { Lose(); return; }
        fifo.PutBuf((void*)(buf + from), len - from);
    }

    // the next byte of the data; false when it is not known yet
    bool Get(uint8_t* const c)
    {
        while (!next(c)) {
            if (!has_start || start_in) return false;
            begin(); // what was before it is read, or makes no byte any more
        }
        return true;
    }

  private:
    enum { STEP_GUESS = 0, STEP_GUESS2, STEP_BYTE, STEP_SIZE, STEP_WAY, STEP_NEXT, STEP_REST, STEP_ESC, STEP_CHECK };

    bool next(uint8_t* const c)
    {
        while (1) {
            if (lost) return false;
            switch (step) {
            case STEP_GUESS:
                if (!get_bit(model.Chance(), &right)) return false;
                if (right) { *c = model.Guess(); return taken(*c); }
                if (model.HasChange()) { step = STEP_SIZE; node = 1; break; }
                step = (model.Guess2() != model.Guess()) ? STEP_GUESS2 : STEP_BYTE;
                break;
            case STEP_GUESS2:
                if (!get_bit(model.Chance2(), &right)) return false;
                if (right) { *c = model.Guess2(); return taken(*c); }
                step = STEP_BYTE;
                break;
            case STEP_BYTE:
                if (!get_raw(8)) return false;
                if (value) { *c = value ^ model.Guess(); return taken(*c); }
                step = STEP_ESC;
                break;
            case STEP_SIZE:
                if (!get_bit(&model.ChanceSize()[node], &right)) return false;
                node = node * 2 + right;
                if (node >= 8) { node -= 7; step = STEP_WAY; }
                break;
            case STEP_WAY:
                if (!get_bit(model.ChanceWay(), &right)) return false;
                down = right;
                if (node == 8) {
                    if (down) { *c = model.Guess() - 128; return taken(*c); }
                    step = STEP_ESC;
                    break;
                }
                rest = 1;
                if (node == 1) return changed(c);
                step = STEP_NEXT;
                break;
            case STEP_NEXT:
                if (!get_bit(model.ChanceNext(node), &right)) return false;
                rest = 2 + right;
                if (node == 2) return changed(c);
                step = STEP_REST;
                break;
            case STEP_REST:
                if (!get_raw(node - 2)) return false;
                rest = (rest << (node - 2)) | value;
                return changed(c);
            case STEP_ESC:
                if (!get_raw(2)) return false;
                step = STEP_GUESS;
                if (value == STREAM_ESC_FLUSH) coder_init(); else
                if (value == STREAM_ESC_ASK) asked = true; else Lose();
                break;
            case STEP_CHECK:
                if (!get_raw(8)) return false;
                step = STEP_GUESS;
                if (value != sum) Lose();
                break;
            }
        }
    }

    bool changed(uint8_t* const c) { *c = model.Guess() + ((down) ? (uint8_t)-rest : rest); return taken(*c); }

    void begin(void)
    {
        has_start = false;
        start_in = 0;
        lost = false;
        model.Init();
        coder_init();
        step = STEP_GUESS;
        sum = 0;
        sum_cnt = 0;
    }

    void coder_init(void)
    {
        code = 0;
        range = UINT32_MAX;
        missing = 4;
    }

    bool taken(uint8_t c)
    {
        model.Next(c);
        sum = stream_sum(sum, c);
        step = STEP_GUESS;
        if (++sum_cnt >= STREAM_CHECK_BYTES) {
            sum_cnt = 0;
            step = STEP_CHECK;
        }
        return true;
    }

    uint32_t open(void) const { return (missing >= 4) ? UINT32_MAX : (1UL << (8 * missing)) - 1; } // what the bytes to come can add

    bool more(void) // false: there is none, or it makes no sense
    {
        if (!missing) { Lose(); return false; }
        if (has_start && !start_in) return false; // the stream ends here
        if (!fifo.Available()) return false;
        missing--;
        code += (uint32_t)fifo.Get() << (8 * missing);
        if (has_start) start_in--;
        return true;
    }

    void norm(void)
    {
        while (range < (1UL << 24)) {
            range <<= 8;
            code <<= 8;
            missing++;
        }
    }

    bool get_bit(uint16_t* const chance, bool* const is)
    {
        norm();
        uint32_t bound = (range >> 16) * *chance;
        while (1) {
            uint64_t most = (uint64_t)code + open();
            if (most < bound) { *is = true; range = bound; break; }
            if (code >= bound && most < range) { *is = false; code -= bound; range -= bound; break; }
            if (!more()) return false;
        }
        model.Learn(chance, *is);
        return true;
    }

    bool get_raw(uint8_t bits)
    {
        norm();
        uint32_t part = range >> bits;
        while (1) {
            if (missing < 4) {
                uint32_t v = code / part;
                if (v < (1UL << bits) && code - v * part + open() < part) {
                    value = v;
                    code -= v * part;
                    range = part;
                    return true;
                }
            }
            if (!more()) return false;
        }
    }

    tStreamModel<PLACES, KINDS> model;
    tFifo<uint8_t, FIFO> fifo;
    uint32_t code; // where the stream is within the range, as far as its bytes are known
    uint32_t range;
    uint8_t missing; // so many are not
    uint8_t step;
    uint8_t value;
    bool right;
    uint8_t node; // the size of a change, and where in finding it
    uint8_t rest;
    bool down;
    uint8_t sum;
    uint16_t sum_cnt;
    bool lost;
    bool broken;
    bool asked;
    bool anew;
    bool has_start; // there is one in the fifo,
    uint16_t start_in; // after so many bytes
};


#endif // STREAM_CODER_H
