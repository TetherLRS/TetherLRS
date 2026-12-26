//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// FRAME TYPES & DEFS
//*******************************************************
#ifndef FRAME_TYPES_H
#define FRAME_TYPES_H
#pragma once


#include <inttypes.h>
#include "common_conf.h"
#include "setup_types.h"


#ifndef PACKED
  #define PACKED(__Declaration__)  __Declaration__ __attribute__((packed)) // that's for __GNUC__
#endif


//-------------------------------------------------------
// what a frame carries
//-------------------------------------------------------

// two bits of the header, a third one tells which end it is from
typedef enum {
    FRAME_KIND_DATA = 0, // the serial ports' data, a payload of the ARQ
    FRAME_KIND_CMD, // a command, a payload of the ARQ too
    FRAME_KIND_EMPTY, // no data: the header alone, with its ack; the ARQ does not count it
    FRAME_KIND_PLAIN, // the key exchange of the privacy levels, not sealed with the session's keys, not a payload either
} FRAME_KIND_ENUM;


//-------------------------------------------------------
// normal Tx,Rx frames
//-------------------------------------------------------

// a frame on air: 2 bytes sync word, 5 bytes status, the length byte in the one mode whose frames all have the same
// length, the upper 3 bytes of the cycle's number for several receivers with a privacy level, the link header where
// there is one, the MAC with a privacy level, the data, 2 bytes CRC
#define FRAME_STATUS_LEN        5
#define FRAME_HEADER_LEN        (2 + FRAME_STATUS_LEN)
#define FRAME_CRC_LEN           2
#define FRAME_BYTES_S(half,period_ms)  ((1000UL * ((half) - FRAME_HEADER_LEN - FRAME_CRC_LEN)) / (period_ms)) // the data of a mode, each way at once
#define FRAME_BODY_MAX          (FRAME_LEN_MAX - FRAME_HEADER_LEN)
#define FRAME_DATA_MAX          (FRAME_BODY_MAX - FRAME_CRC_LEN)
#define FRAME_CMD_PAYLOAD_LEN   57 // commands are at most this long: they fit half a cycle, whatever comes before them

// the link header: when more than one receiver answers or the radios are bonded, in plain text but under the MAC
#define LINK_HDR_TX_ACK_3_MASK  0x07 // Tx: the ack for slot 3, the others are in the status
#define LINK_HDR_TX_SLOT_SHIFT  4    // Tx: the slot a command is for, and whose stats the status carries
#define LINK_HDR_SLOT_MASK      0x03
#define LINK_HDR_RX_SLOT_MASK   0x03 // Rx: the slot it answers in
#define LINK_HDR_RX_ACK_B_SHIFT 2    // Rx, one frame on both radios: the ack for lane B, 3 bits
#define LINK_HDR_TX_REPEAT      0x08 // Tx, Relay: the first turn is for a receiver that repeats this frame
#define LINK_HDR_RX_DIRECT      0x40 // Rx, Relay: it heard the Tx itself in this cycle
#define LINK_HDR_TX_ALL         0x40 // Tx: a command for every receiver; the slot field names the one whose own settings it carries
#define LINK_HDR_LANE_B         0x04 // bonded radios, a frame each: this one is lane B's
#define LINK_HDR_BOND_SINGLE    0x80 // bonded radios: this frame went out of both, read it as one lane


PACKED(
typedef struct
{
    uint32_t seq_no : 3; // the number of the payload in it
    uint32_t ack : 3; // the number of the last payload that arrived
    uint32_t kind : 2; // FRAME_KIND_ENUM
    uint32_t from_rx : 1;
    uint32_t antenna : 1;
    uint32_t transmit_antenna : 1;
    uint32_t rssi_u7 : 7;
    uint32_t : 5;
    uint32_t packed : 1;
    uint32_t : 16;
}) tFrameStatus; // 5 bytes, what both ends' frames have in common


PACKED(
typedef struct
{
    uint32_t seq_no : 3;
    uint32_t ack : 3;
    uint32_t kind : 2;
    uint32_t from_rx : 1;
    uint32_t antenna : 1;
    uint32_t transmit_antenna : 1;
    uint32_t rssi_u7 : 7;
    uint32_t LQ_serial_u5 : 5;
    uint32_t packed : 1; // a frame with data: it is compressed; the others: this end can read that, see stream_link.h
    uint32_t hold : 1; // the serial port the answers' data goes to is full: no new data for now
    uint32_t cycle : 8; // what the frame says of its cycle's number, see tFhss
    uint32_t rx_silent : 1; // the receiver does not transmit (Tx Downlink off)
    uint32_t ack_1 : 3; // several receivers: the acks for slots 1 and 2; one frame on both radios: ack_1 is lane B's
    uint32_t ack_2 : 3;
}) tTxFrameStatus; // 5 bytes


PACKED(
typedef struct
{
    uint32_t seq_no : 3;
    uint32_t ack : 3;
    uint32_t kind : 2;
    uint32_t from_rx : 1;
    uint32_t antenna : 1;
    uint32_t transmit_antenna : 1;
    uint32_t rssi_u7 : 7;
    uint32_t LQ_serial_u5 : 5;
    uint32_t packed : 1; // as the Tx's
    uint32_t LQ_link_u5 : 5; // the Rx's link LQ, what the world gets to see
    uint32_t hold : 1; // as the Tx's, for the data that comes down
    uint32_t missed : 2; // a bit per radio: nothing of the Tx came on its channel this cycle
    uint32_t power_code : 3; // the Rx's power index + 1, 0 = not known
    uint32_t queued : 5; // what the Rx still has to send, in FRAME_QUEUED_UNIT bytes; in an empty frame what did not fit
}) tRxFrameStatus; // 5 bytes

#define FRAME_QUEUED_UNIT       6 // 31 of them are more than the longest frame
#define FRAME_QUEUED_MAX        31


// one type for both directions; the first two bytes stay here, the rest goes on air
PACKED(
typedef struct
{
    uint8_t len; // on air, from the sync word to the CRC
    uint8_t data_len;
    uint16_t sync_word;
    union {
        tFrameStatus status;
        tTxFrameStatus tx;
        tRxFrameStatus rx;
    };
    uint8_t body[FRAME_BODY_MAX];
}) tFrame;

#define FRAME_AIR(frame)        ((uint8_t*)(frame) + 2)


//-------------------------------------------------------
// Bind frames
// are sent on the bind frequency in Long
//-------------------------------------------------------

// the signature is another one in a version that these do not go with
#define BIND_SIGNATURE_LEN  8
#define BIND_SIGNATURE_TX   "TLRS\x02\x02\x03\x04"
#define BIND_SIGNATURE_RX   "TLRS\x02\x03\x02\x01"

PACKED(
typedef struct
{
    uint8_t signature[BIND_SIGNATURE_LEN];

    uint8_t connected : 1;
    uint8_t spare1 : 7;

    tCommonSetup common; // the peer's radios in it are this end's

    uint8_t slot; // the receiver binding now gets it, BIND_SLOT_KEEP: it keeps its own

    uint8_t key_kind; // BIND_KEY_ENUM, what is in key
    uint8_t key[32];

    uint32_t one_way_count; // the Tx's last one way session

    uint8_t spare2[14];

    uint16_t crc;
}) tTxBindFrame; // 91 bytes


PACKED(
typedef struct
{
    uint8_t signature[BIND_SIGNATURE_LEN];

    uint8_t connected : 1;
    uint8_t done : 1; // it has everything, and starts over soon
    uint8_t spare1 : 6;

    uint8_t radio_count; // 1 or 2
    uint8_t radio_bands; // bit per SETUP_FREQUENCY_BAND_ENUM it can run
    uint16_t modes; // bit per MODE_ENUM it can run with the Tx's settings, 0: it has not heard them yet

    uint8_t key_kind; // BIND_KEY_PUBLIC once it has heard the Tx's
    uint8_t key[32];

    uint8_t spare2[43];

    uint16_t crc;
}) tRxBindFrame; // 91 bytes


//-------------------------------------------------------
// Commands
// they are payloads of the normal frames, FRAME_KIND_CMD; the two of the key exchange go in FRAME_KIND_PLAIN
//-------------------------------------------------------
// Tx -> Rx
// CMD_GET_RX_SETUPDATA           only 1 cmd byte          -> the Rx answers with RX_SETUPDATA
// CMD_GET_RX_SETUPDATA_WRELOAD   only 1 cmd byte          -> the Rx answers with RX_SETUPDATA
// CMD_GET_RX_SETUPDATA_STARTUP   1 cmd byte + the session's randoms, sealed: with a privacy level
//                                -> the Rx answers with RX_SETUPDATA, or with RX_HELLO when they are not an answer to its last one
// CMD_SET_RX_PARAMS              tTxCmdFrameRxParams      -> the Rx answers with RX_SETUPDATA
// CMD_STORE_RX_PARAMS            tx -> rx, the same as SET -> no response, rx reboots
// CMD_GET_RX_LOG                 1 cmd byte + the page    -> the Rx answers with RX_LOG
// CMD_SET_CHANNELS               1 cmd byte + tFhssSwap each -> no response, its ack is enough
// CMD_UPDATE_RX                  1 cmd byte + bytes of the tool's frames, update_frames.h -> RX_UPDATE for each whole one
// Rx -> Tx
// CMD_RX_SETUPDATA               tRxCmdFrameRxSetupData
// CMD_RX_HELLO                   1 cmd byte + the 8 byte random the next STARTUP has to name + its 8 byte MAC
// CMD_RX_LOG                     tRxCmdFrameRxLog
// CMD_RX_UPDATE                  1 cmd byte + tUpdateStatus

typedef enum {
    FRAME_CMD_NONE = 0,
//not used    FRAME_CMD_RX_REBOOT,  // tx -> rx, rx reboots
//not used    FRAME_CMD_RX_BIND,    // tx -> rx, rx goes into bind mode
    // some of these commands have additional data
    FRAME_CMD_GET_RX_SETUPDATA = 32,    // tx -> rx, ask for parameters & metadata
    FRAME_CMD_RX_SETUPDATA,             // rx -> tx, return parameters & metadata
    FRAME_CMD_SET_RX_PARAMS,            // tx -> rx, set parameters
    FRAME_CMD_STORE_RX_PARAMS,          // tx -> rx, set and store parameters, reboots
    FRAME_CMD_GET_RX_SETUPDATA_WRELOAD, // tx -> rx, reload parameters
    FRAME_CMD_GET_RX_SETUPDATA_STARTUP, // tx -> rx, ask for param & metadata, send session random
    FRAME_CMD_SET_LINK,                 // tx -> rx, Mode = auto: go on in this mode and band from that cycle on, tTxCmdFrameSetLink
    FRAME_CMD_RX_HELLO,                 // rx -> tx, the random the next STARTUP has to name, so an old one is worth nothing
    FRAME_CMD_GET_RX_LOG,               // tx -> rx, ask for a page of its event log
    FRAME_CMD_RX_LOG,                   // rx -> tx, that page
    FRAME_CMD_UPDATE_RX,                // tx -> rx, some of a new firmware for it
    FRAME_CMD_RX_UPDATE,                // rx -> tx, how far that is
    FRAME_CMD_SET_CHANNELS,             // tx -> rx, the link's clock, and the channels in the place of disturbed ones, all there are: tTxCmdFrameSetChannels
    FRAME_CMD_START_STREAM,             // tx -> rx, several receivers: compress what goes down, from the start of a stream, see stream_link.h
} FRAME_CMD_ENUM;


// Rx Parameter structure
// limit to 4 bits, so max 16 options per parameter; is also the limit of the masks in params.h
PACKED(
typedef struct
{
    uint8_t Power : 4;
    uint8_t Diversity : 4;
    uint8_t SerialBaudrate : 4;
    uint8_t SerialLinkMode : 4;
    uint8_t SendRadioStatus : 4;
    uint8_t SerialPort : 4;
    uint8_t MavlinkSystemID : 4;
    uint8_t MavCoalesce : 4;
    uint8_t Downlink : 4;
    uint8_t SerialOut2 : 4;
    uint8_t SerialBaudrate2 : 4;
    uint8_t Test : 4;
    uint8_t Slot : 4;
    uint8_t MavRound : 4;
}) tCmdFrameRxParameters; // 7 bytes


PACKED(
typedef struct
{
    int32_t first : 12;
    int32_t second : 12;
}) tCmdFramePowers; // in mW, or below 0 in dBm; CMD_POWER_NONE: there is no such one

#define CMD_POWER_NONE  2047


// send from Rx as response to commands GET_RX_SETUPDATA, SET_RX_PARAMS, GET_RX_SETUPDATA_WRELOAD, GET_RX_SETUPDATA_STARTUP
PACKED(
typedef struct
{
    uint8_t cmd;
    uint8_t key_tag; // crypto_key_tag()
    // rx setup meta data 1
    uint16_t firmware_version_u16; // 16.64.64
    uint16_t setup_layout_u16; // 16.64.64
    char device_name_20[20];
    int8_t actual_power_dbm;
    uint8_t actual_diversity : 3;
    uint8_t radio_count : 2; // radios the receiver has, 1 or 2
    uint8_t regions : 3; // a bit per REGION_ENUM it has
    // rx parameter values
    // BindPhrase, FrequencyBand, Mode must be equal to Tx, otherwise Rx wouldn't connect, so don't have to be send
    tCmdFrameRxParameters RxParams; // 7 bytes
    // rx setup meta data 2, parameter metadata
    uint16_t FrequencyBand_allowed_mask;
    uint16_t Mode_allowed_mask; // MODE_ENUM goes past 8
    tCmdFramePowers Power_list[4];
    uint8_t Diversity_allowed_mask;
    uint8_t SerialPort_allowed_mask;
    uint8_t SerialOut2_allowed_mask;
    uint8_t radio_bands; // bit per SETUP_FREQUENCY_BAND_ENUM it can run
    uint16_t Mode_allowed_mask_band2; // the modes it can run on RF Band 2
}) tRxCmdFrameRxSetupData; // 57 bytes


// Both tell when the cycle they are sent in began on the link's clock (fhss.h): without a privacy level the frames only
// tell the cycle's place in the round. They are brought up to date each time they go out
PACKED(
typedef struct
{
    uint8_t cmd;
    uint32_t time_ms;
    uint8_t mode : 4;
    uint8_t band : 4;
    uint8_t cycles; // until the first one there, 1: the next one
}) tTxCmdFrameSetLink;

PACKED(
typedef struct
{
    uint8_t cmd;
    uint32_t time_ms;
    uint8_t swap[0]; // tFhssSwap
}) tTxCmdFrameSetChannels;


// send from Tx to do SET_RX_PARAMS, STORE_RX_PARAMS
PACKED(
typedef struct
{
    uint8_t cmd;
    uint8_t spare;
    // rx parameter values
    char BindPhrase_6[6];
    uint8_t FrequencyBand : 4;
    uint8_t Mode : 4;
    uint8_t Ortho : 4;
    uint8_t Privacy : 4;
    uint8_t Region;
    uint8_t DynPower;
    uint8_t RxNet;
    uint8_t RadioScheme;
    tCmdFrameRxParameters RxParams; // 7 bytes
    uint32_t CustomFreqKHz;
    uint16_t CustomSpanKHz;
    uint8_t CustomLbt;
    uint8_t CustomPowerMaxDbm;
    uint16_t tx_firmware_version_u16; // 16.64.64
    uint16_t tx_setup_layout_u16; // 16.64.64
    uint8_t RxCount;
    uint8_t Band2;
    uint8_t spare3[15];
}) tTxCmdFrameRxParams; // 50 bytes


// for type casting to get the header
PACKED(
typedef struct
{
    uint8_t cmd;
}) tCmdFrameHeader; // 1 byte



#endif // FRAME_TYPES_H
