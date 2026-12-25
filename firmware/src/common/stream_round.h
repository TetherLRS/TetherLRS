//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Compression: telemetry with fewer digits
//*******************************************************
// The last digits of a float are noise which no guess finds, and most of what is left of compressed telemetry. While the
// link is full the floats of the MAVLink messages below are rounded to 12 bits, to 0.01 % of their value: an attitude to
// 0.02 degrees at the worst, a speed of 30 m/s to 4 mm/s. The checksum is made anew, and one that was wrong stays wrong.
// Never a position, an altitude or a pressure, which need their digits, nor any other message: parameters, missions and
// commands arrive as they were sent. Nor one with a signature, which would not hold any more.
// The messages are found in the stream as it goes by, and only touched behind one whose checksum was right.
#ifndef STREAM_ROUND_H
#define STREAM_ROUND_H
#pragma once


#include <stdint.h>


#define ROUND_WORDS(from,to)  (((2ULL << (to)) - 1) & ~((1ULL << (from)) - 1)) // of 4 bytes, both ends included

typedef struct {
    uint16_t id;
    uint8_t extra; // of its checksum
    uint64_t words; // a bit for each float
} tStreamRoundMsg;

const tStreamRoundMsg stream_round_msgs[] = {
    {  30,  39, ROUND_WORDS(1, 6) }, // ATTITUDE
    {  31, 246, ROUND_WORDS(1, 11) }, // ATTITUDE_QUATERNION
    {  32, 185, ROUND_WORDS(4, 6) }, // LOCAL_POSITION_NED: the speeds
    {  61, 167, ROUND_WORDS(2, 17) }, // ATTITUDE_QUATERNION_COV
    {  62, 183, ROUND_WORDS(0, 4) }, // NAV_CONTROLLER_OUTPUT
    {  74,  20, ROUND_WORDS(0, 1) | ROUND_WORDS(3, 3) }, // VFR_HUD: not the altitude
    {  83,  22, ROUND_WORDS(1, 8) }, // ATTITUDE_TARGET
    {  85, 140, ROUND_WORDS(4, 11) }, // POSITION_TARGET_LOCAL_NED: not the position
    {  87, 150, ROUND_WORDS(4, 11) }, // POSITION_TARGET_GLOBAL_INT: not the altitude
    { 105,  93, ROUND_WORDS(2, 10) }, // HIGHRES_IMU: not the pressures
    { 168,   1, ROUND_WORDS(0, 2) }, // WIND
    { 178,  47, ROUND_WORDS(0, 2) }, // AHRS2: not the altitude
    { 193,  71, ROUND_WORDS(0, 4) }, // EKF_STATUS_REPORT
    { 230, 163, ROUND_WORDS(2, 9) }, // ESTIMATOR_STATUS
    { 231, 105, ROUND_WORDS(2, 6) | ROUND_WORDS(8, 9) }, // WIND_COV: not the altitude
    { 241,  90, ROUND_WORDS(2, 4) }, // VIBRATION
    { 331,  91, ROUND_WORDS(5, 56) }, // ODOMETRY: not the position
};


class tStreamRound
{
  public:
    void Init(void) { pos = 0; good = false; }

    // the next byte, and those that go on now: at most 4, a float goes in one. on: whether a message that begins here may
    uint8_t Put(uint8_t c, bool on, uint8_t* const out)
    {
        *out = c;
        if (!pos) {
            head = (c == 0xFD) ? 10 : (c == 0xFE) ? 6 : 0;
            if (!head) { good = false; return 1; }
            msg = nullptr;
            tail = 0;
            id = 0;
            crc_in = crc_out = 0xFFFF;
            wanted = on && good;
            pos = 1;
            return 1;
        }
        uint16_t at = pos++;
        if (at < head) {
            header(at, c);
            return 1;
        }
        at -= head;
        if (at < len) return (msg) ? payload(at, c, out) : 1;

        at -= len;
        if (msg && at < 2) {
            if (!at) { add(&crc_in, msg->extra); add(&crc_out, msg->extra); was = c ^ crc_in; }
            uint8_t wrong = (at) ? c ^ (crc_in >> 8) : was;
            *out = wrong ^ ((at) ? crc_out >> 8 : crc_out);
            if (at) good = !was && !wrong;
        }
        if (at + 1 >= 2 + tail) pos = 0;
        return 1;
    }

  private:
    void header(uint8_t at, uint8_t c)
    {
        add(&crc_in, c);
        if (at == 1) len = c;
        if (head == 10 && at == 2 && c) {
            tail = (c & 0x01) ? 13 : 0; // a signature
            wanted = false;
        }
        uint8_t first = (head == 10) ? 7 : 5; // the message's number is last
        if (at >= first) id |= (uint32_t)c << (8 * (at - first));
        if (at < head - 1) return;
        for (const tStreamRoundMsg& m : stream_round_msgs) if (m.id == id) msg = &m;
        crc_out = crc_in;
    }

    uint8_t payload(uint16_t at, uint8_t c, uint8_t* const out)
    {
        add(&crc_in, c);
        // a float whose end is not sent, as it is 0, stays
        if (!wanted || (at | 3) >= len || !((msg->words >> (at / 4)) & 1)) { add(&crc_out, c); return 1; }
        value = (value >> 8) | ((uint32_t)c << 24);
        if ((at & 3) < 3) return 0;
        if ((value & 0x7FFFFFFF) < 0x7F7FFC00) value = (value + 0x400) & ~0x7FFUL; // not a NaN, nor what would become infinite
        for (uint8_t i = 0; i < 4; i++) { out[i] = value >> (8 * i); add(&crc_out, out[i]); }
        return 4;
    }

    static void add(uint16_t* const crc, uint8_t c)
    {
        uint8_t x = c ^ (uint8_t)*crc;
        x ^= x << 4;
        *crc = (*crc >> 8) ^ ((uint16_t)x << 8) ^ ((uint16_t)x << 3) ^ (x >> 4);
    }

    const tStreamRoundMsg* msg; // nullptr: none of them
    uint32_t id;
    uint32_t value;
    uint16_t pos; // in the message, 0: before one
    uint16_t crc_in, crc_out;
    uint8_t head, len, tail;
    uint8_t was; // not 0: the checksum's first byte was wrong
    bool good; // the last message was one, and nothing came since that is none
    bool wanted;
};


#endif // STREAM_ROUND_H
