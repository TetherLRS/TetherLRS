//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// A new firmware for the receiver, over the link: what the tool and the receiver say to each other
//*******************************************************
// The tool is on the ground radio's CLI, whose command update rx passes the tool's bytes on to the receiver as commands
// of the link, and the receiver's answers back. The link's data goes on beside it, as far as there is room. It ends when
// nothing comes from the tool for UPDATE_TMO_MS.
//   tool -> receiver    tUpdateFrame + len bytes + CRC
//   receiver -> tool    tUpdateStatus
// The CRC is MAVLink's, of all before it. Each status tells the byte the receiver waits for: the tool sends on from there,
// so whatever gets lost goes again, and a transfer goes on where it was after the link was lost.
#ifndef UPDATE_FRAMES_H
#define UPDATE_FRAMES_H
#pragma once


#include <stdint.h>


#define UPDATE_START            'U'
#define UPDATE_DATA_MAX         240
#define UPDATE_TMO_MS           3000


typedef enum {
    UPDATE_ASK = 0, // only the status is wanted; a failure told already is over with it
    UPDATE_BEGIN, // value: the image's length, data: UPDATE_ID_LEN bytes that tell it from others. The same one goes on where it was
    UPDATE_DATA, // value: the first byte's place
    UPDATE_END, // value: the image's length. The receiver checks it, and waits
    UPDATE_GO, // it restarts with it
} UPDATE_FRAME_ENUM;

#define UPDATE_ID_LEN           8


PACKED(
typedef struct
{
    uint8_t start;
    uint8_t what;
    uint8_t len;
    uint32_t value;
}) tUpdateFrame; // 7 bytes


typedef enum {
    UPDATE_STATE_NOT_HERE = 0, // this board cannot
    UPDATE_STATE_READY,
    UPDATE_STATE_WRITING,
    UPDATE_STATE_CHECKED, // it is whole, and for this board
    UPDATE_STATE_DONE, // it restarts with the new one
    UPDATE_STATE_FAILED, // error tells why
} UPDATE_STATE_ENUM;

typedef enum {
    UPDATE_BAD_NONE = 0,
    UPDATE_BAD_SIZE, // no room for it
    UPDATE_BAD_FLASH, // it does not take what is written
    UPDATE_BAD_OTHER, // a firmware for another board, or another major version, which the ground radio would not hear
    UPDATE_BAD_DAMAGED, // no whole image
} UPDATE_BAD_ENUM;


PACKED(
typedef struct
{
    uint8_t start;
    uint8_t state;
    uint8_t error;
    uint8_t id; // the last byte of what BEGIN told: another one is about an older transfer
    uint32_t next; // the byte it waits for
    uint8_t running[8]; // of the firmware it runs: the first bytes of its ELF's SHA256, which are in the image too
    uint16_t crc;
}) tUpdateStatus; // 18 bytes


void update_status_close(tUpdateStatus* const s)
{
    s->start = UPDATE_START;
    s->crc = fmav_crc_calculate((uint8_t*)s, sizeof(tUpdateStatus) - 2);
}


#endif // UPDATE_FRAMES_H
