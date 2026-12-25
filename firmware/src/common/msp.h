//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// MSP, the MultiWii Serial Protocol, as INAV speaks it
//*******************************************************
// v2: '$' 'X' type flag function(2) len(2) payload crc8        https://github.com/iNavFlight/inav/wiki/MSP-V2
// v1: '$' 'M' type len function payload xor                    len 255: the real one follows the function, 2 bytes
// type: '<' a request, '>' a response, '!' an error
#ifndef MSP_H
#define MSP_H
#pragma once


#include <inttypes.h>
#include <string.h>


#define MSP_PAYLOAD_LEN_MAX   768 // INAV has some longer than 512
#define MSP_HEADER_LEN        8 // v2
#define MSP_FRAME_LEN_MAX     (MSP_HEADER_LEN + MSP_PAYLOAD_LEN_MAX + 1)


typedef enum {
    MSP_TYPE_REQUEST    = '<',
    MSP_TYPE_RESPONSE   = '>',
    MSP_TYPE_ERROR      = '!',
} MSP_TYPE_ENUM;


typedef enum { // v2 only
    MSP_FLAG_NO_RESPONSE        = 0x01,
    MSP_FLAG_SOURCE_ID_RC_LINK  = 0x02, // the receiver asked, not the ground
} MSP_FLAG_ENUM;


typedef enum {
    MSP_REBOOT                          = 68,
    MSP_RAW_GPS                         = 106,
    MSP_ATTITUDE                        = 108,
    MSP_ALTITUDE                        = 109,
    MSP_BOXIDS                          = 119,
    MSP2_COMMON_SET_MSP_RC_LINK_STATS   = 0x100D,
    MSP2_COMMON_SET_MSP_RC_INFO         = 0x100E,
    MSP2_INAV_STATUS                    = 0x2000,
    MSP2_INAV_ANALOG                    = 0x2002,
    MSP2_RX_BIND                        = 0x3001,
} MSP_FUNCTION_ENUM;


typedef struct __attribute__((packed)) {
    uint32_t magic;
} tMspReboot;


typedef struct __attribute__((packed)) {
    uint8_t sublink_id;
    uint8_t valid_link;
    uint8_t uplink_rssi_perc;
    uint8_t uplink_rssi; // -dBm
    uint8_t downlink_link_quality;
    uint8_t uplink_link_quality;
    int8_t uplink_snr;
} tMspRcLinkStats;


typedef struct __attribute__((packed)) {
    uint8_t sublink_id;
    uint16_t uplink_tx_power; // mW
    uint16_t downlink_tx_power;
    char band[4];
    char mode[6];
} tMspRcInfo;


class tMspParser
{
  public:
    void Init(void) { n = size = 0; }
    void Reset(void) { Init(); }

    // true: a whole message with the right checksum is there, until the next byte
    bool Put(uint8_t c)
    {
        if (size && n >= size) Init(); // the one before
        buf[n++] = c;
        switch (n) {
        case 1:
            if (c != '$') Init();
            return false;
        case 2:
            if (c != 'X' && c != 'M') begin(c);
            return false;
        case 3:
            if (c != MSP_TYPE_REQUEST && c != MSP_TYPE_RESPONSE && c != MSP_TYPE_ERROR) begin(c);
            return false;
        }
        if (n < header_len()) return false;
        if (n == header_len()) {
            uint32_t whole = (uint32_t)n + PayloadLen() + 1; // a length close to 65535 does not go round
            if (whole > sizeof(buf)) Init(); else size = whole;
            return false;
        }
        if (n < size) return false;
        if (c == sum()) return true;
        Init();
        return false;
    }

    uint16_t Len(void) const { return size; }
    bool IsV2(void) const { return buf[1] == 'X'; }
    uint8_t Type(void) const { return buf[2]; }
    uint8_t Flag(void) const { return (IsV2()) ? buf[3] : 0; }
    uint16_t Function(void) const { return (IsV2()) ? u16(4) : buf[4]; }
    uint16_t PayloadLen(void) const { return (IsV2()) ? u16(6) : (buf[3] == 255) ? u16(5) : buf[3]; }
    uint8_t* Payload(void) { return buf + header_len(); }

    uint8_t buf[MSP_FRAME_LEN_MAX];

  private:
    // what broke off may have been the begin of the next one
    void begin(uint8_t c) { Init(); if (c == '$') buf[n++] = c; }

    uint16_t u16(uint8_t at) const { return buf[at] | ((uint16_t)buf[at + 1] << 8); }
    uint8_t header_len(void) const { return (IsV2()) ? MSP_HEADER_LEN : (buf[3] == 255) ? 7 : 5; }

    uint8_t sum(void) const
    {
        if (IsV2()) return crc8_dvb_s2_update(CRC8_DVB_S2_INIT, buf + 3, size - 4);
        uint8_t x = 0;
        for (uint16_t i = 3; i < size - 1; i++) x ^= buf[i];
        return x;
    }

    uint16_t n;
    uint16_t size; // of the message, once its length is known
};


// a v2 message, the length of it
uint16_t msp_message(uint8_t* const buf, uint8_t type, uint8_t flag, uint16_t function, const void* const payload, uint16_t len)
{
    buf[0] = '$';
    buf[1] = 'X';
    buf[2] = type;
    buf[3] = flag;
    buf[4] = function;
    buf[5] = function >> 8;
    buf[6] = len;
    buf[7] = len >> 8;
    if (len) memcpy(buf + MSP_HEADER_LEN, payload, len);
    buf[MSP_HEADER_LEN + len] = crc8_dvb_s2_update(CRC8_DVB_S2_INIT, buf + 3, len + 5);
    return MSP_HEADER_LEN + len + 1;
}


#endif // MSP_H
