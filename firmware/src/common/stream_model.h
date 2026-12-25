//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Compression, 1st half: which byte comes next
//*******************************************************
// Telemetry says the same things again and again: a message is much like the last one of its kind. So for every kind the
// last payload is kept, and each of its places has a guess, the byte that was there, and a state, whether it was right
// the last times. The header and the checksum follow from what came before, too. Of a message are left the bytes
// that did change, and they do as they did before: of each place the size of the last change is kept, and which way it went.
// The messages of MAVLink 1 and 2 and of MSP are found in the stream as it goes by. What is none of them is guessed from
// the two bytes before. The guess may be anything, the data is not changed by it: a wrong one costs a byte.
// Both ends run the same model over the same bytes, so it must depend on nothing else.
#ifndef STREAM_MODEL_H
#define STREAM_MODEL_H
#pragma once


#include <inttypes.h>
#include <string.h>


#define MODEL_LOOSE_SIZE   512 // MUST be 2^N
#define MODEL_NONE         0xFF

// the probability that a guess is right, in 1/65536; how fast it follows
#define MODEL_RATE         5


// what a byte of a message is, by its place
typedef enum {
    FIELD_START = 0,
    FIELD_START2, // MSP's second letter
    FIELD_ZERO, // flags
    FIELD_LEN,
    FIELD_LEN_HIGH,
    FIELD_SEQ,
    FIELD_SYS,
    FIELD_COMP,
    FIELD_ID,
    FIELD_ID_MID,
    FIELD_ID_HIGH,
    FIELD_CHECK,
    FIELD_CHECK2,
    FIELD_LOOSE, // in no message
    FIELD_PAYLOAD,
    FIELD_NUM = FIELD_PAYLOAD,
} MODEL_FIELD_ENUM;


typedef enum {
    PROTO_MAVLINK2 = 0,
    PROTO_MAVLINK1,
    PROTO_MSP1,
    PROTO_MSP2,
    PROTO_NUM,
} MODEL_PROTO_ENUM;


const uint8_t model_header[PROTO_NUM][11] = {
    { FIELD_START, FIELD_LEN, FIELD_ZERO, FIELD_ZERO, FIELD_SEQ, FIELD_SYS, FIELD_COMP, FIELD_ID, FIELD_ID_MID, FIELD_ID_HIGH, FIELD_PAYLOAD },
    { FIELD_START, FIELD_LEN, FIELD_SEQ, FIELD_SYS, FIELD_COMP, FIELD_ID, FIELD_PAYLOAD },
    { FIELD_START, FIELD_START2, FIELD_COMP, FIELD_LEN, FIELD_ID, FIELD_PAYLOAD },
    { FIELD_START, FIELD_START2, FIELD_COMP, FIELD_ZERO, FIELD_ID, FIELD_ID_MID, FIELD_LEN, FIELD_LEN_HIGH, FIELD_PAYLOAD },
};


template <uint16_t PLACES, uint8_t KINDS> class tStreamModel
{
  public:
    void Init(void)
    {
        memset(this, 0, sizeof(*this));
        for (uint16_t i = 0; i < sizeof(chance) / sizeof(chance[0]); i++) chance[i] = 32768;
        for (uint8_t i = 0; i < 32; i++) for (uint8_t n = 0; n < 8; n++) size_chance[i][n] = 32768;
        for (uint16_t i = 0; i < sizeof(way_chance) / sizeof(way_chance[0]); i++) way_chance[i] = 32768;
        for (uint16_t i = 0; i < sizeof(next_chance) / sizeof(next_chance[0]); i++) next_chance[i] = 32768;
        field = FIELD_LOOSE;
        last_kind = MODEL_NONE;
        prepare();
    }

    uint8_t Guess(void) const { return guess; }
    uint8_t Guess2(void) const { return guess2; } // another one where the first is wrong, the same one when there is none
    uint16_t* Chance(void) { return &chance[context]; }
    uint16_t* Chance2(void) { return &chance[256 + FIELD_NUM * 4]; }

    // a payload's byte that changed: the size of the change, which way, and the bit below its top one
    bool HasChange(void) const { return place < PLACES; }
    uint16_t* ChanceSize(void) { return &size_chance[(state[place] >> 5) * 4 + (pos & 3)][0]; }
    uint16_t* ChanceWay(void) { return &way_chance[(state[place] >> 4) * 4 + (pos & 3)]; }
    uint16_t* ChanceNext(uint8_t s) { return &next_chance[(s - 1) * 4 + (pos & 3)]; }

    static uint8_t Size(uint8_t d) // its bits: 8 is -128 only
    {
        uint8_t n = 0;
        for (uint8_t a = (d & 0x80) ? -d : d; a; a >>= 1) n++;
        return n;
    }

    // how sure the guess was grows or falls with every one
    static void Learn(uint16_t* const c, bool right)
    {
        if (right) *c += (UINT16_MAX - *c) >> MODEL_RATE; else *c -= *c >> MODEL_RATE;
    }

    // the byte that was next
    void Next(uint8_t c)
    {
        bool right = (c == guess);
        if (field < FIELD_NUM) hits[field] = (hits[field] << 1) | right;
        if (loose_at < MODEL_LOOSE_SIZE) loose[loose_at] = c;

        switch (field) {
        case FIELD_LOOSE:
        case FIELD_START:
            if (!start(c)) field = FIELD_LOOSE;
            break;
        case FIELD_START2:
            if (c == 'X') proto = PROTO_MSP2; else if (c != 'M') field = FIELD_LOOSE;
            if (field != FIELD_LOOSE) header_next();
            break;
        case FIELD_PAYLOAD:
            check_add(c);
            payload_byte(c);
            if (++pos >= len) field = FIELD_CHECK;
            break;
        case FIELD_CHECK:
            if (proto >= PROTO_MSP1) { done(); break; }
            check_low = c;
            field = FIELD_CHECK2;
            break;
        case FIELD_CHECK2:
            if (kind != MODEL_NONE) kinds[kind].extra = mavlink_extra(c);
            done();
            break;
        default:
            header_byte(c);
            header_next();
        }

        before2 = before;
        before = c;
        prepare();
    }

  private:
    enum { UNIT = 8 }; // places are given out in these

    typedef struct {
        uint16_t id;
        uint16_t at; // its places
        uint16_t used; // when it came last, in messages
        uint8_t room; // so many places, in units; 0: the entry is free
        uint8_t proto;
        uint8_t sys;
        uint8_t comp;
        uint8_t len;
        uint8_t extra; // MAVLink's CRC_EXTRA, as the checksums show it
        uint8_t then; // the kind that came after it, and the one before that
        uint8_t then2;
    } tKind;

    bool start(uint8_t c)
    {
        switch (c) {
        case 0xFD: proto = PROTO_MAVLINK2; break;
        case 0xFE: proto = PROTO_MAVLINK1; break;
        case '$': proto = PROTO_MSP1; break;
        default: return false;
        }
        head = 0;
        len = 0;
        id = 0;
        sys = 0;
        flags = 0;
        check = (proto <= PROTO_MAVLINK1) ? 0xFFFF : 0;
        header_next();
        return true;
    }

    void header_byte(uint8_t c)
    {
        switch (field) {
        case FIELD_ZERO: flags |= c; break;
        case FIELD_LEN: len = c; break;
        case FIELD_LEN_HIGH: len |= (uint16_t)c << 8; break;
        case FIELD_SEQ: seq = c; break;
        case FIELD_SYS: sys = c; break;
        case FIELD_COMP: comp = c; break;
        case FIELD_ID: id = c; break;
        case FIELD_ID_MID: id |= (uint16_t)c << 8; break;
        }
        if (proto != PROTO_MSP1 && proto != PROTO_MSP2) { check_add(c); return; }
        if (field != FIELD_COMP) check_add(c); // MSP: not the direction
    }

    void header_next(void)
    {
        field = model_header[proto][++head];
        if (field != FIELD_PAYLOAD) return;

        if (proto <= PROTO_MAVLINK1) seqs[(sys + comp) & 3] = seq;
        kind = find();
        pos = 0;
        changed = changed2 = false;
        if (!len) field = FIELD_CHECK;
    }

    // the entry of this kind of message, with places enough: a new one, or the one that was not needed for the longest time
    uint8_t find(void)
    {
        now++;
        uint8_t k = MODEL_NONE;
        uint8_t oldest = 0;
        for (uint8_t i = 0; i < KINDS; i++) {
            if (!kinds[i].room) { if (kinds[oldest].room) oldest = i; continue; }
            if (kinds[i].id == id && kinds[i].comp == comp && kinds[i].sys == sys && kinds[i].proto == proto) { k = i; break; }
            if (kinds[oldest].room && (uint16_t)(now - kinds[i].used) > (uint16_t)(now - kinds[oldest].used)) oldest = i;
        }
        uint8_t need = (len > 255) ? 256 / UNIT : (len + UNIT - 1) / UNIT;
        if (!need) need = 1;

        tKind* e;
        if (k == MODEL_NONE) {
            k = oldest;
            e = &kinds[k];
            uint8_t room = e->room;
            uint16_t at = e->at;
            memset(e, 0, sizeof(*e));
            e->id = id;
            e->proto = proto;
            e->sys = sys;
            e->comp = comp;
            e->then = e->then2 = MODEL_NONE;
            e->room = room;
            e->at = at;
            if (room < need) places(e, need);
            memset(&last[e->at], 0, e->room * UNIT);
            memset(&state[e->at], 0, e->room * UNIT);
        } else {
            e = &kinds[k];
            if (e->room < need) {
                uint16_t from = e->at;
                uint16_t had = e->room * UNIT;
                places(e, need);
                for (uint16_t i = 0; i < e->room * UNIT; i++) { // what it had, and nothing yet beyond
                    last[e->at + i] = (i < had) ? last[from + i] : 0;
                    state[e->at + i] = (i < had) ? state[from + i] : 0;
                }
            }
        }
        e->used = now;
        e->len = (len > 255) ? 255 : len;

        if (last_kind != MODEL_NONE && kinds[last_kind].then != k) {
            kinds[last_kind].then2 = kinds[last_kind].then;
            kinds[last_kind].then = k;
        }
        last_kind = k;
        return k;
    }

    // new ones while there are any, then those of the kind that was not needed for the longest time and has enough
    void places(tKind* const e, uint8_t need)
    {
        if (places_used + need * UNIT <= PLACES) {
            e->at = places_used;
            e->room = need;
            places_used += need * UNIT;
            return;
        }
        tKind* old = nullptr;
        for (uint8_t i = 0; i < KINDS; i++) {
            tKind* o = &kinds[i];
            if (o == e || o->room < need) continue;
            if (!old || (uint16_t)(now - o->used) > (uint16_t)(now - old->used)) old = o;
        }
        if (!old) { // a long one: over all of them
            e->at = (uint16_t)(id * 40503u) % (PLACES / UNIT - need + 1) * UNIT;
            e->room = need;
            return;
        }
        uint16_t at = old->at;
        uint8_t room = old->room;
        old->at = e->at; // what this one had is enough for a start, or none
        old->room = (e->room) ? e->room : 1;
        e->at = at;
        e->room = room;
    }

    void payload_byte(uint8_t c)
    {
        if (place >= PLACES) return;
        bool same = (c == last[place]);
        uint8_t s = state[place];
        uint8_t how = s & 0xF0;
        if (!same) {
            uint8_t d = c - last[place];
            uint8_t n = Size(d);
            how = ((n < 8) ? n : 7) << 5 | ((d & 0x80) >> 3);
        }
        state[place] = how | (((s << 1) | same) & 0x0F);
        last[place] = c;
        changed2 = changed;
        changed = !same;
    }

    void done(void)
    {
        if (kind != MODEL_NONE) { // MAVLink leaves out zeros at the end
            for (uint16_t i = len; i < kinds[kind].room * UNIT; i++) last[kinds[kind].at + i] = 0;
        }
        field = FIELD_START;
    }

    //-- the guess

    void prepare(void)
    {
        guess = 0;
        loose_at = MODEL_LOOSE_SIZE;
        place = PLACES;
        context = 256 + field * 4 + ((field < FIELD_NUM) ? (hits[field] & 3) : 0);
        guess2 = 0;
        bool second = false;

        // the kind that is to come, as it followed the last one
        const tKind* e = (last_kind != MODEL_NONE && kinds[last_kind].then != MODEL_NONE) ? &kinds[kinds[last_kind].then] : nullptr;

        switch (field) {
        case FIELD_LOOSE:
            loose_at = ((before * 37) ^ (before2 * 101)) & (MODEL_LOOSE_SIZE - 1);
            guess = loose[loose_at];
            break;
        case FIELD_START:
            guess = (!e || e->proto == PROTO_MAVLINK2) ? 0xFD : (e->proto == PROTO_MAVLINK1) ? 0xFE : '$';
            break;
        case FIELD_START2:
            guess = (e && e->proto == PROTO_MSP1) ? 'M' : 'X';
            break;
        case FIELD_LEN:
            if (proto == PROTO_MSP2) { // the kind is known by now
                e = by_id();
                if (e) guess = e->len;
                break;
            }
            if (e) guess = e->len;
            if (e && kinds[last_kind].then2 != MODEL_NONE) { guess2 = kinds[kinds[last_kind].then2].len; second = true; }
            break;
        case FIELD_SEQ:
            guess = seqs[(e) ? (e->sys + e->comp) & 3 : 0] + 1;
            break;
        case FIELD_SYS:
        case FIELD_COMP:
        case FIELD_ID:
        case FIELD_ID_MID:
            e = by_len();
            if (e) guess = (field == FIELD_SYS) ? e->sys : (field == FIELD_COMP) ? e->comp : (field == FIELD_ID) ? e->id : e->id >> 8;
            break;
        case FIELD_PAYLOAD:
            if (kind == MODEL_NONE || pos >= kinds[kind].room * UNIT) break;
            place = kinds[kind].at + pos;
            guess = last[place];
            context = past(place) * 16 + ((changed) ? 8 : 0) + ((changed2) ? 4 : 0) + (pos & 3);
            break;
        case FIELD_CHECK:
            guess = (proto >= PROTO_MSP1) ? check : mavlink_check();
            break;
        case FIELD_CHECK2:
            guess = mavlink_check() >> 8;
            break;
        }
        if (!second) guess2 = guess;
    }

    // of what is known of the message so far: the kind expected, if it fits, or the last one that does
    const tKind* by_len(void) const
    {
        const tKind* best = nullptr;
        for (uint8_t n = 0; n < 2; n++) {
            uint8_t k = (last_kind == MODEL_NONE) ? MODEL_NONE : (n) ? kinds[last_kind].then2 : kinds[last_kind].then;
            if (k != MODEL_NONE && fits(&kinds[k])) return &kinds[k];
        }
        for (uint8_t i = 0; i < KINDS; i++) {
            if (!fits(&kinds[i])) continue;
            if (!best || (uint16_t)(now - kinds[i].used) < (uint16_t)(now - best->used)) best = &kinds[i];
        }
        return best;
    }

    bool fits(const tKind* const e) const
    {
        if (!e->room || e->proto != proto) return false;
        if (proto != PROTO_MSP2 && e->len != len) return false;
        if (field == FIELD_ID_MID && (e->id & 0xFF) != id) return false;
        return true;
    }

    const tKind* by_id(void) const
    {
        for (uint8_t i = 0; i < KINDS; i++) {
            if (kinds[i].room && kinds[i].id == id && kinds[i].comp == comp && kinds[i].proto == proto) return &kinds[i];
        }
        return nullptr;
    }

    //-- the checksums

    static uint16_t crc16(uint16_t crc, uint8_t c)
    {
        uint8_t t = c ^ crc;
        t ^= t << 4;
        return (crc >> 8) ^ ((uint16_t)t << 8) ^ ((uint16_t)t << 3) ^ (t >> 4);
    }

    void check_add(uint8_t c)
    {
        switch (proto) {
        case PROTO_MSP1: check ^= c; break;
        case PROTO_MSP2: // CRC8 DVB-S2
            check ^= c;
            for (uint8_t i = 0; i < 8; i++) check = (check & 0x80) ? (uint8_t)(check << 1) ^ 0xD5 : (uint8_t)(check << 1);
            break;
        default: check = crc16(check, c);
        }
    }

    uint16_t mavlink_check(void) const { return crc16(check, (kind != MODEL_NONE) ? kinds[kind].extra : 0); }

    // which extra byte gives the checksum that came: crc16() backwards
    uint8_t mavlink_extra(uint8_t check_high) const
    {
        uint8_t t = check_high ^ (check_high >> 5);
        t = (t & 0x0F) | ((t ^ (t << 4)) & 0xF0);
        return t ^ (uint8_t)check;
    }

    uint8_t past(uint16_t place) const { return state[place] & 0x0F; }

    uint8_t last[PLACES];
    uint8_t state[PLACES]; // of a place: the last four times, 1: the guess was right, and above how it changed last
    uint16_t size_chance[32][8];
    uint16_t way_chance[64];
    uint16_t next_chance[32];
    uint8_t loose[MODEL_LOOSE_SIZE]; // by the two bytes before
    tKind kinds[KINDS];
    uint16_t chance[256 + FIELD_NUM * 4 + 1];
    uint8_t hits[FIELD_NUM];
    uint8_t seqs[4]; // by sender

    uint16_t places_used;
    uint16_t now; // messages
    uint8_t last_kind;

    // the message going by
    uint8_t field;
    uint8_t proto;
    uint8_t head; // of its header
    uint8_t kind;
    uint8_t sys, comp, seq, flags;
    uint16_t id;
    uint16_t len;
    uint16_t pos;
    uint16_t check;
    uint8_t check_low;
    bool changed, changed2; // the bytes before
    uint8_t before, before2;

    // the next byte
    uint8_t guess;
    uint8_t guess2;
    uint16_t context;
    uint16_t place;
    uint16_t loose_at;
};


#endif // STREAM_MODEL_H
