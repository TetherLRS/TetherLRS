//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Telemetry for the tests: messages of ten kinds as they are, whose values move a little. And what a ground station sends
//*******************************************************
#ifndef TEST_TELEMETRY_H
#define TEST_TELEMETRY_H
#pragma once


#include <cstdint>
#include <initializer_list>
#include <vector>


typedef std::vector<uint8_t> tBytes;

static uint32_t telemetry_rnd_state = 1;
static uint32_t telemetry_rnd(uint32_t n) { telemetry_rnd_state = telemetry_rnd_state * 1664525u + 1013904223u; return (telemetry_rnd_state >> 8) % n; }


static uint16_t crc16(uint16_t crc, uint8_t c)
{
    uint8_t t = c ^ crc;
    t ^= t << 4;
    return (crc >> 8) ^ ((uint16_t)t << 8) ^ ((uint16_t)t << 3) ^ (t >> 4);
}

static void mavlink_frame(tBytes& s, bool v2, uint8_t seq, uint8_t sys, uint32_t id, const tBytes& payload, uint8_t extra)
{
    size_t from = s.size();
    size_t len = payload.size();
    if (v2) {
        while (len > 1 && !payload[len - 1]) len--;
        for (int b : { 0xFD, (int)len, 0, 0, (int)seq, (int)sys, 1, (int)(id & 0xFF), (int)(id >> 8 & 0xFF), (int)(id >> 16) }) s.push_back(b);
    } else {
        for (int b : { 0xFE, (int)len, (int)seq, (int)sys, 1, (int)id }) s.push_back(b);
    }
    s.insert(s.end(), payload.begin(), payload.begin() + len);
    uint16_t crc = 0xFFFF;
    for (size_t i = from + 1; i < s.size(); i++) crc = crc16(crc, s[i]);
    crc = crc16(crc, extra);
    s.push_back(crc);
    s.push_back(crc >> 8);
}

static void msp_frame(tBytes& s, bool v2, uint16_t id, const tBytes& payload)
{
    size_t from = s.size();
    if (v2) {
        for (int b : { (int)'$', (int)'X', (int)'>', 0, (int)(id & 0xFF), (int)(id >> 8), (int)(payload.size() & 0xFF), (int)(payload.size() >> 8) }) s.push_back(b);
    } else {
        for (int b : { (int)'$', (int)'M', (int)'>', (int)payload.size(), (int)id }) s.push_back(b);
    }
    s.insert(s.end(), payload.begin(), payload.end());
    uint8_t ck = 0;
    for (size_t i = from + 3; i < s.size(); i++) {
        ck ^= s[i];
        if (v2) for (int b = 0; b < 8; b++) ck = (ck & 0x80) ? (ck << 1) ^ 0xD5 : ck << 1;
    }
    s.push_back(ck);
}

[[maybe_unused]] static tBytes telemetry(int kind, size_t size) // 0: MAVLink 2, 1: MAVLink 1, 2: MSP v1, 3: MSP v2, 4: all of them
{
    // HEARTBEAT, ATTITUDE, GPS_RAW_INT, STATUSTEXT, GLOBAL_POSITION_INT, SERVO_OUTPUT_RAW, VFR_HUD, SYS_STATUS,
    // FILE_TRANSFER_PROTOCOL, PARAM_VALUE
    struct { uint32_t id; int len; uint8_t extra; tBytes p; } m[10] = {
        { 0, 9, 50, {} }, { 30, 28, 39, {} }, { 24, 30, 24, {} }, { 253, 51, 83, {} }, { 33, 28, 104, {} }, { 36, 21, 222, {} },
        { 74, 20, 20, {} }, { 1, 31, 124, {} }, { 110, 254, 84, {} }, { 22, 25, 220, {} } };
    for (auto& x : m) while ((int)x.p.size() < x.len) x.p.push_back(telemetry_rnd(256));
    m[0].p[5] = 0; // of no known autopilot: the receiver would ask it things
    tBytes s;
    uint8_t seq = 0;
    for (int n = 0; s.size() < size; n++) {
        int i = (n % 23 == 22) ? 8 : (n % 7 == 6) ? 9 : n % 8;
        for (size_t k = 0; k < m[i].p.size(); k += 4) if (telemetry_rnd(3) == 0) m[i].p[k] += telemetry_rnd(5) - 2;
        int what = (kind == 4) ? telemetry_rnd(4) : kind;
        if (what < 2) mavlink_frame(s, what == 0, seq++, 1, m[i].id, m[i].p, m[i].extra); else msp_frame(s, what == 3, m[i].id + ((what == 3) ? 0x2000 : 0), m[i].p);
    }
    return s;
}


[[maybe_unused]] static tBytes from_ground(bool is_msp, size_t size)
{
    // HEARTBEAT, MANUAL_CONTROL, REQUEST_DATA_STREAM, TIMESYNC, SYSTEM_TIME, COMMAND_LONG, PARAM_REQUEST_READ, MISSION_ITEM_INT
    struct { uint32_t id; int len; uint8_t extra; tBytes p; } m[8] = {
        { 0, 9, 50, {} }, { 69, 11, 243, {} }, { 66, 6, 148, {} }, { 111, 16, 34, {} }, { 2, 12, 137, {} }, { 76, 33, 152, {} },
        { 20, 20, 214, {} }, { 73, 37, 38, {} } };
    for (auto& x : m) while ((int)x.p.size() < x.len) x.p.push_back(telemetry_rnd(256));
    const uint16_t ask[8] = { 0x2000, 0x2002, 106, 108, 109, 0x2000, 119, 0x2003 }; // MSP requests have no payload
    tBytes s;
    uint8_t seq = 0;
    for (int n = 0; s.size() < size; n++) {
        if (is_msp) {
            msp_frame(s, true, (n % 25 == 24) ? 0x2100 + telemetry_rnd(200) : ask[n % 8], {});
            s[s.size() - 7] = '<';
            continue;
        }
        int i = (n % 31 == 30) ? 7 : (n % 11 == 10) ? 5 + n % 2 : (n % 10 == 9) ? 0 : (n % 10 == 4) ? 2 + n / 10 % 3 : 1;
        if (i == 1) for (size_t k = 0; k < 8; k += 2) if (telemetry_rnd(3) == 0) m[i].p[k] += telemetry_rnd(20) - 10; // the sticks
        if (i > 2) for (size_t k = 0; k < 4; k++) m[i].p[k] = telemetry_rnd(256);
        mavlink_frame(s, true, seq++, 255, m[i].id, m[i].p, m[i].extra);
    }
    return s;
}


// the messages in it; what is none is skipped
[[maybe_unused]] static std::vector<tBytes> messages(const tBytes& s)
{
    std::vector<tBytes> all;
    for (size_t at = 0; at + 8 < s.size(); ) {
        const uint8_t* p = &s[at];
        size_t len = 0;
        if (p[0] == 0xFD) len = 12 + p[1];
        if (p[0] == 0xFE) len = 8 + p[1];
        if (p[0] == '$' && p[1] == 'M') len = 6 + p[3];
        if (p[0] == '$' && p[1] == 'X') len = 9 + p[6] + 256 * p[7];
        if (len && at + len <= s.size() && len < 800) all.push_back(tBytes(p, p + len));
        at += (len) ? len : 1;
    }
    return all;
}


#endif // TEST_TELEMETRY_H
