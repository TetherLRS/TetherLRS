//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The messages of the MAVLink and MSP modes, whole, as they go over the wire
//*******************************************************
// A handler at each end takes them from the port, looks at some, adds its own and lets go through what is whole and right.
// In a compressed stream (stream_link.h) and with MSP they go over the link as they are. Else Rx Ser Link Mode = mavlinkX
// sends the MAVLink ones in a short form; the two can follow one another, a message tells by how it begins.
#ifndef LINK_MESSAGES_H
#define LINK_MESSAGES_H
#pragma once


#include "libs/fifo.h"
#include "mavlink/fmav.h"
#include "thirdparty/mavlinkx.h"
#include "msp.h"


extern tSetup Setup;
extern tStats stats;


#define RADIO_LINK_SYSTEM_ID  (51 + Setup.Rx.MavlinkSystemID) // as SiK radios, with component 68


// Only one of the modes is on, so the two handlers of an end have their buffers and queues in the same memory. Who finds
// the other one's there begins anew
[[maybe_unused]] static const void* link_memory_owner = nullptr;


// Rx Ser Link Mode, but with Rx Test = loopback the tool's data goes through as it is, whatever the mode
[[maybe_unused]] static uint8_t link_mode_now(void)
{
    return (Setup.Rx.Test == RX_TEST_LOOPBACK) ? SERIAL_LINK_MODE_TRANSPARENT : Setup.Rx.SerialLinkMode;
}


//-------------------------------------------------------
// MAVLink
//-------------------------------------------------------

#define LINK_MAVLINK_LEN_MAX  300 // the longest, and the short one that may come with it


template <uint16_t SIZE> class tMavlinkParserOf // of messages up to SIZE, the others are none
{
  public:
    void Init(void) { status = {}; is_plain = true; }
    void Reset(void) { fmav_parse_reset(&status); }

    // true: a whole message is there, until the next byte. One of a dialect unknown here is taken as it is
    bool Put(uint8_t c)
    {
        fmav_parse_and_check_to_frame_buf(&result, buf, &status, c);
        if (SIZE < FASTMAVLINK_FRAME_LEN_MAX && status.rx_cnt == 3 && status.rx_frame_len > SIZE) Reset();
        return (result.res == FASTMAVLINK_PARSE_RESULT_OK || result.res == FASTMAVLINK_PARSE_RESULT_MSGID_UNKNOWN);
    }

    // the same for what may come in the short form
    bool PutPlainOrShort(uint8_t c)
    {
        if (status.rx_state == FASTMAVLINK_PARSE_STATE_IDLE) is_plain = (c == FASTMAVLINK_MAGIC_V2 || c == FASTMAVLINK_MAGIC_V1);
        if (is_plain) return Put(c);
        fmavX_parse_and_checkX_to_frame_buf(&result, buf, &status, c);
        return (result.res == FASTMAVLINK_PARSE_RESULT_OK);
    }

    bool Known(void) const { return result.res == FASTMAVLINK_PARSE_RESULT_OK; }
    uint16_t Len(void) const { return result.frame_len; }
    uint16_t Unfinished(void) const { return (status.rx_state == FASTMAVLINK_PARSE_STATE_IDLE) ? 0 : status.rx_cnt; }
    uint8_t Seq(void) const { return (is_v2()) ? buf[4] : buf[2]; }
    uint8_t PayloadLen(void) const { return buf[1]; }
    uint8_t* Payload(void) { return buf + ((is_v2()) ? FASTMAVLINK_HEADER_V2_LEN : FASTMAVLINK_HEADER_V1_LEN); }

    // into the structure of its message. The zeros at its end were left out
    template <class T> void Decode(T* const payload)
    {
        uint8_t len = PayloadLen();
        memset(payload, 0, sizeof(T));
        memcpy(payload, Payload(), (len < sizeof(T)) ? len : sizeof(T));
    }

    // its payload was changed
    void NewCrc(void)
    {
        uint16_t n = Payload() - buf + PayloadLen();
        uint16_t crc = fmav_crc_calculate(buf + 1, n - 1);
        fmav_crc_accumulate(&crc, result.crc_extra);
        buf[n] = crc;
        buf[n + 1] = crc >> 8;
    }

    // of a known one the short form
    uint16_t Shorten(uint8_t* const out, fmav_message_t* const work)
    {
        fmav_frame_buf_to_msg(work, &result, buf);
        return fmavX_msg_to_frame_bufX(out, work);
    }

    fmav_result_t result; // its msgid, sysid, compid and targets
    uint8_t buf[SIZE];

  private:
    bool is_v2(void) const { return buf[0] == FASTMAVLINK_MAGIC_V2; }

    fmav_status_t status;
    bool is_plain;
};

typedef tMavlinkParserOf<LINK_MAVLINK_LEN_MAX> tMavlinkParser;


// what a ground station and an autopilot show of the link
uint16_t link_radio_status(uint8_t* const buf, uint8_t txbuf, fmav_status_t* const status)
{
    int8_t snr = stats.GetLastSnr();
    int16_t noise = 10 - snr; // it is the only field for it
    if (noise < 0) noise = 0;
    if (noise > 127) noise = 127;
    if (snr == SNR_INVALID) noise = UINT8_MAX;
    return fmav_msg_radio_status_pack_to_frame_buf(
        buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO,
        rssi_i8_to_ap(stats.GetLastRssi()), rssi_i8_to_ap(stats.received_rssi), txbuf, noise, UINT8_MAX, 0, 0, status);
}


//-------------------------------------------------------
// The port
//-------------------------------------------------------

// whether a message finds room at a serial port, where it goes whole or not at all. A port with a smaller queue has to be empty
bool link_message_fits(uint16_t room, uint16_t len_max)
{
    static uint16_t room_most = 0;
    if (room > room_most) room_most = room;
    return room >= ((room_most < len_max) ? room_most : len_max);
}


#endif // LINK_MESSAGES_H
