//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The link's messages in the MAVLink and MSP modes, in either of two formats
//*******************************************************
// mavlinkX and mspX are short forms. In a compressed stream (stream_link.h) the messages go in their usual form: the stream
// knows it, and leaves less of them than of the short one. The two can follow one another, a message tells by how it begins.
#ifndef LINK_MESSAGES_H
#define LINK_MESSAGES_H
#pragma once


#include "mavlink/fmav.h"
#include "mavlink/fmav_extension.h"
#include "thirdparty/mavlinkx.h"
#include "protocols/msp_protocol.h"
#include "thirdparty/mspx.h"


#define LINK_MAVLINK_LEN_MAX  300 // the longest, and the short one that may come with it


// is_plain: the message being parsed, it is kept from byte to byte
void link_parse_mavlink_to_frame_buf(fmav_result_t* const result, uint8_t* const buf, fmav_status_t* const status, bool* const is_plain, uint8_t c)
{
    if (status->rx_state == FASTMAVLINK_PARSE_STATE_IDLE) *is_plain = (c == FASTMAVLINK_MAGIC_V2 || c == FASTMAVLINK_MAGIC_V1);
    if (*is_plain) {
        fmav_parse_and_check_to_frame_buf(result, buf, status, c);
    } else {
        fmavX_parse_and_checkX_to_frame_buf(result, buf, status, c);
    }
}


uint8_t link_parse_msp_to_msg(msp_message_t* const msg, msp_status_t* const status, bool* const is_plain, char c)
{
    if (status->state == MSP_PARSE_STATE_MAGIC_2) *is_plain = (c != MSPX_MAGIC_2);
    return (*is_plain) ? msp_parse_to_msg(msg, status, c) : msp_parseX_to_msg(msg, status, c);
}


// whether a message finds room at a serial port, where it goes whole or not at all. A port with a smaller queue has to be empty
bool link_message_fits(uint16_t room, uint16_t len_max)
{
    static uint16_t room_most = 0;
    if (room > room_most) room_most = room;
    return room >= ((room_most < len_max) ? room_most : len_max);
}


#endif // LINK_MESSAGES_H
