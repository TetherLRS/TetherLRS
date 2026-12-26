//------------------------------
// The MavlinkX library
// Copyright (c) OlliW, OlliW42, www.olliw.eu
// All Rights Reserved.
// Permission to use, copy, modify, and/or distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies, and
// that the use of this software in a product is acknowledged in the product
// documentation or a location viewable to users.
//------------------------------
// MavlinkX
// builds on top of fastMavlink library, https://github.com/olliw42/fastmavlink
//------------------------------
#pragma once
#ifndef MAVLINKX_H
#define MAVLINKX_H


#define MAVLINKX_COMPRESSION // compression with O3 costs ca 8 kB flash
#define MAVLINKX_O3
#define MAVLINKX_CHECKRANGE // enables CHECKRANGE, CHECKRANGEBUF, but only if also DEBUG_ENABLED

// encode: saves ~400 bytes, decode: saves ~800 bytes, combined: saves ~3200 bytes !?!?
#define MAVLINKX_ENCODE_BITBUFFER_ENABLE
#define MAVLINKX_DECODE_BITBUFFER_ENABLE

#if defined ESP8266 || defined ESP32
#define MAVLINKX_O3 // esp seem not to work without, at least BetaFpv 1w Micro does not
#endif

//-------------------------------------------------------
// MavlinkX
//-------------------------------------------------------
// we parse the stream and simply substitute the header

// the original fmav construct for sending looks like:
//
//    if (fmav_parse_and_check_to_frame_buf(&result_link_in, buf_link_in, &status_link_in, c)) {
//        fmav_frame_buf_to_msg(&msg_serial_out, &result_link_in, buf_link_in);
//        uint16_t len = fmav_msg_to_frame_buf(_buf, &msg_serial_out);
//        serial.putbuf(_buf, len);
//    }
//
// this reads the complete frame, so adds a bit latency
// should be good enough for applications

// header structure (indentation indicates that field depends on flags)
// the header is designed to be extensible, and yet be backwards and forward compatible
//
// STX1                       STX                 STXV1
// STX2                       len                 len
// flags                      incompat_flag       seq
//   flagsext                 compat_flag         sysid
// len                        seq                 compid
// seq                        sysid               msgid
// sysid                      compid
//   sysid2                   msgid1
// compid                     msgid2
//   tsysid                   msgid3
//     tsysid2
//   tcompid
// msgid1
//   msgid2
//   msgid3
//   crcextra
// crc8

// TODO: do we really need two STX bytes?
// log analysis suggests that all bytes occur, but most have probabilities below 1%, but not less than ca 0.15%
// this means that a byte occurs once in about ca 500 bytes
// which is rare but not super rare
// since we backtrack the header this still might be ok

// TODO: should we backtrack if the crc16 doesn't match?
// we instead reset parser on frame lost, equally resolves the issue


#ifdef MAVLINKX_O3
  #ifdef __GNUC__
    #pragma GCC push_options
    #pragma GCC optimize ("O3")
  #endif
#endif


#define MAVLINKX_MAGIC_1              0x6F // 'o'
#define MAVLINKX_MAGIC_2              0x77 // 'w'
#define MAVLINKX_HEADER_LEN_MAX       17 // can be 9 to 17
#define MAVLINKX_FRAME_LEN_MAX        287 // =  HEADER_LEN_MAX + PAYLOAD_LEN_MAX + CHECKSUM_LEN + SIGNATURE_LEN


typedef enum {
    MAVLINKX_FLAGS_IS_V1              = 0x01,
    MAVLINKX_FLAGS_HAS_MSGID16        = 0x02,
    MAVLINKX_FLAGS_HAS_TARGETS        = 0x08,
    MAVLINKX_FLAGS_HAS_CRC_EXTRA      = 0x10, // not yet used, indicates the possibility
    MAVLINKX_FLAGS_IS_COMPRESSED      = 0x40,
    MAVLINKX_FLAGS_HAS_EXTENSION      = 0x80,
} fmavx_flags_e;


typedef enum {
    MAVLINKX_FLAGS_EXT_HAS_SIGNATURE  = 0x01,
    MAVLINKX_FLAGS_EXT_HAS_MSGID24    = 0x02,
    MAVLINKX_FLAGS_EXT_HAS_SYSID16    = 0x04, // not yet used, indicates the possibility
} fmavx_flags_ext_e;


typedef enum { // extend fastMavlink's FASTMAVLINK_PARSE_STATE enum
    FASTMAVLINK_PARSE_STATE_MAGIC_2 = 100,
    FASTMAVLINK_PARSE_STATE_FLAGS,
    FASTMAVLINK_PARSE_STATE_FLAGS_EXTENSION,
    FASTMAVLINK_PARSE_STATE_TARGET_SYSID,
    FASTMAVLINK_PARSE_STATE_TARGET_COMPID,
    FASTMAVLINK_PARSE_STATE_CRC_EXTRA,
    FASTMAVLINK_PARSE_STATE_CRC8,
} fmavx_parse_state_e;


typedef struct
{
    uint8_t flags;
    uint8_t flags_ext;
    uint8_t header[MAVLINKX_HEADER_LEN_MAX + 2];
    uint16_t pos;
    uint16_t pos_of_len;
    uint8_t target_sysid;
    uint8_t target_compid;
    uint8_t crc_extra;
    uint8_t rx_payload_len;

    // for compression
    uint8_t out_bit;
    uint16_t in_pos;
    uint8_t in_bit;
    uint32_t bit_buf; // it's a good idea to make it as large as possible ;)
    uint8_t bit_cnt;
} fmavx_status_t;


void fmavX_status_reset(fmavx_status_t* const xstatus)
{
    xstatus->flags = 0;
    xstatus->flags_ext = 0;
    xstatus->pos = 0;
}


typedef struct
{
    uint8_t compression_enabled;
} fmavx_config_t;

static fmavx_config_t fmavx_config_g = {}; // we use a global here


void fmavX_config_compression(uint8_t compression_flag)
{
    fmavx_config_g.compression_enabled = (compression_flag) ? 1 : 0;
}


// TODO: shouldn't be global
fmavx_status_t fmavx_status = {};


#ifdef MAVLINKX_COMPRESSION
uint8_t _fmavX_payload_compress(uint8_t* const payload_out, uint16_t* const len_out, const uint8_t* const payload, uint16_t len);
void _fmavX_payload_decompress(uint8_t* const payload_out, uint16_t* const len_out, uint16_t len);
#endif


//-------------------------------------------------------
// Init
//-------------------------------------------------------

// call it once before using the library
FASTMAVLINK_FUNCTION_DECORATOR void fmavX_init(void)
{
    memset((uint8_t*)&fmavx_status, 0, sizeof(fmavx_status));

    fmavx_config_g.compression_enabled = 0; // disable it per default
}


//-------------------------------------------------------
// Crc8
//-------------------------------------------------------
// catalogue of quite many crcs
// - https://reveng.sourceforge.io/crc-catalogue/1-15.htm
// standard reference for "best" crcs
// - https://users.ece.cmu.edu/~koopman/crc/index.html
// good source, explains also Koopman representation well (ch. 7.2):
// - http://www.sunshine2k.de/articles/coding/crc/understanding_crc.html
//
// CRSF's crc8: 0xD5 = 0x1D5 = 0xEA in Koopman notation, used in CRC-8/DVB-S2
//
// based on Koopman, we choose 0x83 (in Koopman notation) = 0x107 = 0x07
// note: 0x07 appears to be quite popular, used in CRC-8/ROHC, CRC-8/SMBUS, CRC-8/I-432-1
// note: 0x07 is amenable for fast crc calculation, see
// https://www.dsp-weimich.com/programming/cyclic-redundancy-check-crc-bitwise-lookup-table-fast-crc-without-lookup-table-reversing-crc-c-implementation-using-the-octave-gnu-tool/
// fmavx_crc8_accumulate() is derived following this reference.
//
// brute force algorithm:
// *crc ^= data;
// for (uint8_t i = 0; i < 8; i++) {
//     *crc = (*crc & 0x80) ? (*crc << 1) ^ 0x07 : (*crc << 1);
// }
//
// with init 0x00 it corresponds to CRC-8 (see https://crccalc.com/), and 123456789 -> 0xF4
//
// since the first byte is always the STX and thus not zero, we could init the crc with 0. But
// we prefer to follow common practice and init with 0xFF.
//
// check "123456789" -> 0xFB


#define MAVLINKX_CRC8_INIT  0xFF
#define MAVLINKX_CRC8_POLY  0x07


FASTMAVLINK_FUNCTION_DECORATOR void fmavX_crc8_accumulate(uint8_t* const crc, uint8_t data)
{
uint8_t tmp1, tmp2;

    *crc ^= data;
    tmp1 = *crc << 1;
    if (*crc & 0x80) tmp1 ^= MAVLINKX_CRC8_POLY;
    tmp2 = tmp1 << 1;
    if (tmp1 & 0x80) tmp2 ^= MAVLINKX_CRC8_POLY;
    *crc = tmp2 ^ tmp1 ^ *crc;
}


// TetherLRS: once, and without a table of 256 bytes: the header is all it is for
__attribute__((noinline)) FASTMAVLINK_FUNCTION_DECORATOR uint8_t fmavX_crc8_calculate(const uint8_t* buf, uint16_t len)
{
    uint8_t crc = MAVLINKX_CRC8_INIT;
    while (len--) {
        fmavX_crc8_accumulate(&crc, *buf++);
    }
    return crc;
}


FASTMAVLINK_FUNCTION_DECORATOR void fmavX_crc8_init(uint8_t* crc)
{
    *crc = MAVLINKX_CRC8_INIT;
}


//-------------------------------------------------------
// Access Protectors
//-------------------------------------------------------

#if defined DEBUG_ENABLED && defined MAVLINKX_CHECKRANGE
#define CHECKRANGE(i,s)   {if((i)>=s) while(1){}}
#define CHECKRANGEBUF(i)  {if((i)>=296) while(1){}}
#else
#define CHECKRANGE(i,s)
#define CHECKRANGEBUF(i)
#endif


//-------------------------------------------------------
// Converter
//-------------------------------------------------------
// convert fmav msg structure into fmavX packet
// fmav_message_t has all info on the packet which we need, so it's quite straightforward to do

FASTMAVLINK_FUNCTION_DECORATOR uint16_t fmavX_msg_to_frame_bufX(uint8_t* const buf, const fmav_message_t* const msg)
{
    uint8_t flags_ext = 0;

    // new magic
    // we want to identify something which is really rare
    buf[0] = MAVLINKX_MAGIC_1;
    buf[1] = MAVLINKX_MAGIC_2;

    // flags
    buf[2] = 0;
    if (msg->magic == FASTMAVLINK_MAGIC_V1) {
        buf[2] |= MAVLINKX_FLAGS_IS_V1;
    }
    if (msg->incompat_flags & FASTMAVLINK_INCOMPAT_FLAGS_SIGNED) {
        buf[2] |= MAVLINKX_FLAGS_HAS_EXTENSION;
        flags_ext |= MAVLINKX_FLAGS_EXT_HAS_SIGNATURE;
    }
    // can be > 0 only if we know the message, so this implicitly does it only if we know the message
    if (msg->target_sysid > 0 || msg->target_compid > 0) {
        buf[2] |= MAVLINKX_FLAGS_HAS_TARGETS;
    }
    if (msg->msgid < 256) {
        // no flag needed
    } else
    if (msg->msgid < 65536) {
        buf[2] |= MAVLINKX_FLAGS_HAS_MSGID16;
    } else {
        buf[2] |= MAVLINKX_FLAGS_HAS_EXTENSION;
        flags_ext |= MAVLINKX_FLAGS_EXT_HAS_MSGID24;
    }

    // we should do it based on whether we know the message, but we don't currently have that info easily available in msg
    // if (known) buf[2] |= MAVLINKX_FLAGS_HAS_CRC_EXTRA;

    uint16_t pos = 3;

    // flags extension
    if (buf[2] & MAVLINKX_FLAGS_HAS_EXTENSION) {
        buf[pos++] = flags_ext;
    }

    // more
#ifdef MAVLINKX_COMPRESSION
    uint8_t pos_of_len = pos; // len may have to be corrected later depending on success of compression
#endif
    buf[pos++] = msg->len;
    buf[pos++] = msg->seq;
    buf[pos++] = msg->sysid;
    buf[pos++] = msg->compid;

CHECKRANGEBUF(pos);

    // targets
    if (buf[2] & MAVLINKX_FLAGS_HAS_TARGETS) {
        buf[pos++] = msg->target_sysid;
        buf[pos++] = msg->target_compid;
    }

    // msgid
    buf[pos++] = (uint8_t)msg->msgid;
    if (buf[2] & MAVLINKX_FLAGS_HAS_MSGID16) {
        buf[pos++] = (uint8_t)((msg->msgid) >> 8);
    }
    if (flags_ext & MAVLINKX_FLAGS_EXT_HAS_MSGID24) {
        buf[pos++] = (uint8_t)((msg->msgid) >> 16);
    }

    // extra crc
    if (buf[2] & MAVLINKX_FLAGS_HAS_CRC_EXTRA) {
        buf[pos++] = msg->crc_extra;
    }

CHECKRANGEBUF(pos);

#ifdef MAVLINKX_COMPRESSION
    // crc8
    // we postpone crc8 calculation to after payload compression, since flags may change
    //uint8_t crc8 = fmavX_crc8_calculate(buf, pos);
    //buf[pos++] = crc8;

    // payload
    // we should want to remove the targets if there are any, for the moment we just don't
    // do compression, but do not advance pos since we need to do crc8

    uint16_t len;
    if (fmavx_config_g.compression_enabled &&
        _fmavX_payload_compress(&(buf[pos + 1]), &len, msg->payload, msg->len)) {
        buf[2] |= MAVLINKX_FLAGS_IS_COMPRESSED;
CHECKRANGEBUF(pos_of_len);
        buf[pos_of_len] = len;
    } else {
        len = msg->len;
        memcpy(&(buf[pos + 1]), msg->payload, msg->len);
    }

    // now we can do crc8
    uint8_t crc8 = fmavX_crc8_calculate(buf, pos);
    buf[pos++] = crc8;

    pos += len;
#else
    // crc8
    uint8_t crc8 = fmavX_crc8_calculate(buf, pos);
    buf[pos++] = crc8;

    // payload
    memcpy(&(buf[pos]), msg->payload, msg->len);
    pos += msg->len;
#endif

CHECKRANGEBUF(pos);

    // crc16
    buf[pos++] = (uint8_t)msg->checksum;
    buf[pos++] = (uint8_t)((msg->checksum) >> 8);

CHECKRANGEBUF(pos);

    // signature
    if (msg->incompat_flags & FASTMAVLINK_INCOMPAT_FLAGS_SIGNED) {
        memcpy(&(buf[pos]), msg->signature_a, FASTMAVLINK_SIGNATURE_LEN);
        pos += FASTMAVLINK_SIGNATURE_LEN;
    }

CHECKRANGEBUF(pos);

    return pos;
}


//-------------------------------------------------------
// Parser
//-------------------------------------------------------
// parse the fmavX stream into regular fmav frame_buf
// returns NONE, HAS_HEADER, or OK

__attribute__((noinline)) FASTMAVLINK_FUNCTION_DECORATOR void _fmavX_parse_headerX_to_frame_buf(uint8_t* const buf, fmav_status_t* const status, uint8_t c)
{
CHECKRANGE(fmavx_status.pos,MAVLINKX_HEADER_LEN_MAX + 2);
    fmavx_status.header[fmavx_status.pos++] = c; // memorize

    switch (status->rx_state) {
    case FASTMAVLINK_PARSE_STATE_MAGIC_2:
        if (c == MAVLINKX_MAGIC_2) {
            status->rx_state = FASTMAVLINK_PARSE_STATE_FLAGS;
        } else {
            fmav_parse_reset(status);
        }
        return;

    case FASTMAVLINK_PARSE_STATE_FLAGS: {
        fmavx_status.flags = c;
        fmavx_status.flags_ext = 0; // ensure it's zero, makes ifs below simpler as we don't have to check for HAS_EXTENSION

        uint8_t magic = (fmavx_status.flags & MAVLINKX_FLAGS_IS_V1) ? FASTMAVLINK_MAGIC_V1 : FASTMAVLINK_MAGIC_V2;
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = magic; // 0: STX

        if (fmavx_status.flags & MAVLINKX_FLAGS_HAS_EXTENSION) {
            status->rx_state = FASTMAVLINK_PARSE_STATE_FLAGS_EXTENSION;
            return;
        }

        status->rx_state = FASTMAVLINK_PARSE_STATE_LEN;
        return; }

    case FASTMAVLINK_PARSE_STATE_FLAGS_EXTENSION:
        fmavx_status.flags_ext = c;

        status->rx_state = FASTMAVLINK_PARSE_STATE_LEN;
        return;

    case FASTMAVLINK_PARSE_STATE_LEN:
        fmavx_status.pos_of_len = status->rx_cnt;
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // 1: len
        fmavx_status.rx_payload_len = c;

        if (fmavx_status.flags & MAVLINKX_FLAGS_IS_V1) {
            status->rx_header_len = FASTMAVLINK_HEADER_V1_LEN;
            status->rx_frame_len = (uint16_t)c + (FASTMAVLINK_HEADER_V1_LEN + FASTMAVLINK_CHECKSUM_LEN);
        } else {
            status->rx_header_len = FASTMAVLINK_HEADER_V2_LEN;
            status->rx_frame_len = (uint16_t)c + (FASTMAVLINK_HEADER_V2_LEN + FASTMAVLINK_CHECKSUM_LEN);

            uint8_t incompat_flags = 0;
            if (fmavx_status.flags_ext & MAVLINKX_FLAGS_EXT_HAS_SIGNATURE) incompat_flags |= FASTMAVLINK_INCOMPAT_FLAGS_SIGNED;
CHECKRANGEBUF(status->rx_cnt);
            buf[status->rx_cnt++] = incompat_flags; // 2: incompat_flags
CHECKRANGEBUF(status->rx_cnt);
            buf[status->rx_cnt++] = 0; // 3: compat_flags

            if (incompat_flags & FASTMAVLINK_INCOMPAT_FLAGS_SIGNED) {
                status->rx_frame_len += FASTMAVLINK_SIGNATURE_LEN;
            }
        }

CHECKRANGEBUF(status->rx_frame_len);

        status->rx_state = FASTMAVLINK_PARSE_STATE_SEQ;
        return;

    case FASTMAVLINK_PARSE_STATE_SEQ:
    case FASTMAVLINK_PARSE_STATE_SYSID:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // 4: seq, 5: sysid

        status->rx_state++;
        return;

    case FASTMAVLINK_PARSE_STATE_COMPID:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // 6: compid

        if (fmavx_status.flags & MAVLINKX_FLAGS_HAS_TARGETS) { // has targets
            status->rx_state = FASTMAVLINK_PARSE_STATE_TARGET_SYSID;
            return;
        }

        status->rx_state = FASTMAVLINK_PARSE_STATE_MSGID_1;
        return;

    case FASTMAVLINK_PARSE_STATE_TARGET_SYSID:
        // we don't do anything with it currently
        fmavx_status.target_sysid = c;
        status->rx_state = FASTMAVLINK_PARSE_STATE_TARGET_COMPID;
        return;

    case FASTMAVLINK_PARSE_STATE_TARGET_COMPID:
        // we don't do anything with it currently
        fmavx_status.target_compid = c;
        status->rx_state = FASTMAVLINK_PARSE_STATE_MSGID_1;
        return;

    case FASTMAVLINK_PARSE_STATE_MSGID_1:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // 7: msgid1

        if ( !(fmavx_status.flags & MAVLINKX_FLAGS_HAS_MSGID16) &&
             !(fmavx_status.flags_ext & MAVLINKX_FLAGS_EXT_HAS_MSGID24) ) { // has no msgid2, msgid3

CHECKRANGEBUF(status->rx_cnt);
            buf[status->rx_cnt++] = 0; // 8: msgid2
CHECKRANGEBUF(status->rx_cnt);
            buf[status->rx_cnt++] = 0; // 9: msgid3

            if (fmavx_status.flags & MAVLINKX_FLAGS_HAS_CRC_EXTRA) { // has crcextra
                status->rx_state = FASTMAVLINK_PARSE_STATE_CRC_EXTRA;
                return;
            }

            status->rx_state = FASTMAVLINK_PARSE_STATE_CRC8;
            return;
        }

        status->rx_state = FASTMAVLINK_PARSE_STATE_MSGID_2;
        return;

    case FASTMAVLINK_PARSE_STATE_MSGID_2:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // 8: msgid2

        if (!(fmavx_status.flags_ext & MAVLINKX_FLAGS_EXT_HAS_MSGID24)) { // has no msgid3

CHECKRANGEBUF(status->rx_cnt);
            buf[status->rx_cnt++] = 0; // 9: msgid3

            if (fmavx_status.flags & MAVLINKX_FLAGS_HAS_CRC_EXTRA) { // has crcextra
                status->rx_state = FASTMAVLINK_PARSE_STATE_CRC_EXTRA;
                return;
            }

            status->rx_state = FASTMAVLINK_PARSE_STATE_CRC8;
            return;
        }

        status->rx_state = FASTMAVLINK_PARSE_STATE_MSGID_3;
        return;

    case FASTMAVLINK_PARSE_STATE_MSGID_3:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // 9: msgid3

        if (fmavx_status.flags & MAVLINKX_FLAGS_HAS_CRC_EXTRA) { // has crcextra
            status->rx_state = FASTMAVLINK_PARSE_STATE_CRC_EXTRA;
            return;
        }

        status->rx_state = FASTMAVLINK_PARSE_STATE_CRC8;
        return;

    case FASTMAVLINK_PARSE_STATE_CRC_EXTRA:
        // we don't do anything with it currently
        fmavx_status.crc_extra = c;
        status->rx_state = FASTMAVLINK_PARSE_STATE_CRC8;
        return;
    }
}


FASTMAVLINK_FUNCTION_DECORATOR uint8_t fmavX_parseX_to_frame_buf(fmav_result_t* const result, uint8_t* const buf, fmav_status_t* const status, uint8_t c)
{
    if (status->rx_cnt >= MAVLINKX_FRAME_LEN_MAX) { // this should never happen, but play it safe
        status->rx_state = FASTMAVLINK_PARSE_STATE_IDLE;
    }

    switch (status->rx_state) {
    case FASTMAVLINK_PARSE_STATE_IDLE:
        status->rx_cnt = 0;
        if (c == MAVLINKX_MAGIC_1) {
            fmavX_status_reset(&fmavx_status);
CHECKRANGE(fmavx_status.pos,MAVLINKX_HEADER_LEN_MAX + 2);
            fmavx_status.header[fmavx_status.pos++] = MAVLINKX_MAGIC_1; // memorize
            status->rx_state = FASTMAVLINK_PARSE_STATE_MAGIC_2;
        }
        result->res = FASTMAVLINK_PARSE_RESULT_NONE;
        return FASTMAVLINK_PARSE_RESULT_NONE;

    case FASTMAVLINK_PARSE_STATE_MAGIC_2:
    case FASTMAVLINK_PARSE_STATE_FLAGS:
    case FASTMAVLINK_PARSE_STATE_FLAGS_EXTENSION:
    case FASTMAVLINK_PARSE_STATE_LEN:
    case FASTMAVLINK_PARSE_STATE_SEQ:
    case FASTMAVLINK_PARSE_STATE_SYSID:
    case FASTMAVLINK_PARSE_STATE_COMPID:
    case FASTMAVLINK_PARSE_STATE_TARGET_SYSID:
    case FASTMAVLINK_PARSE_STATE_TARGET_COMPID:
    case FASTMAVLINK_PARSE_STATE_MSGID_1:
    case FASTMAVLINK_PARSE_STATE_MSGID_2:
    case FASTMAVLINK_PARSE_STATE_MSGID_3:
    case FASTMAVLINK_PARSE_STATE_CRC_EXTRA:
        _fmavX_parse_headerX_to_frame_buf(buf, status, c);
        result->res = FASTMAVLINK_PARSE_RESULT_NONE;
        return FASTMAVLINK_PARSE_RESULT_NONE;

    case FASTMAVLINK_PARSE_STATE_CRC8: {
        uint8_t crc8 = fmavX_crc8_calculate(fmavx_status.header, fmavx_status.pos);

        if (c != crc8) { // error, try to reset properly
            fmav_parse_reset(status);

            // search for another 'O'
            uint8_t next_magic_pos = 0;
            for (uint16_t n = 2; n < fmavx_status.pos; n++) { // sufficient to start with flags field
CHECKRANGE(n,MAVLINKX_HEADER_LEN_MAX + 2);
                if (fmavx_status.header[n] == MAVLINKX_MAGIC_1) { next_magic_pos = n; break; }
            }

            // there is another 'o' in the header, so backtrack
            if (next_magic_pos) {
CHECKRANGE(fmavx_status.pos,MAVLINKX_HEADER_LEN_MAX + 2);
                fmavx_status.header[fmavx_status.pos++] = c; // memorize also crc8

                uint8_t len = fmavx_status.pos;
                uint8_t head[32];
CHECKRANGE(len,32);
                memcpy(head, fmavx_status.header, len);

                fmavX_status_reset(&fmavx_status);
CHECKRANGE(fmavx_status.pos,MAVLINKX_HEADER_LEN_MAX + 2);
                fmavx_status.header[fmavx_status.pos++] = MAVLINKX_MAGIC_1; // memorize
                status->rx_state = FASTMAVLINK_PARSE_STATE_MAGIC_2;

                for (uint16_t n = next_magic_pos + 1; n < len; n++) {
CHECKRANGE(n,MAVLINKX_HEADER_LEN_MAX + 2);
                    _fmavX_parse_headerX_to_frame_buf(buf, status, head[n]);
                }
            }

            result->res = FASTMAVLINK_PARSE_RESULT_NONE;
            return FASTMAVLINK_PARSE_RESULT_NONE;
        }

        status->rx_state = FASTMAVLINK_PARSE_STATE_PAYLOAD;
        result->res = FASTMAVLINK_PARSE_RESULT_HAS_HEADER;
        return FASTMAVLINK_PARSE_RESULT_HAS_HEADER; }

    case FASTMAVLINK_PARSE_STATE_PAYLOAD:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // payload
        if (status->rx_cnt >= status->rx_header_len + fmavx_status.rx_payload_len) {

#ifdef MAVLINKX_COMPRESSION
            if (fmavx_status.flags & MAVLINKX_FLAGS_IS_COMPRESSED) {
                uint16_t len;
                _fmavX_payload_decompress(&(buf[status->rx_header_len]), &len, fmavx_status.rx_payload_len);
                uint16_t delta_len = (len - fmavx_status.rx_payload_len);
                status->rx_cnt += delta_len;
                fmavx_status.rx_payload_len += delta_len;
                status->rx_frame_len += delta_len;
CHECKRANGEBUF(fmavx_status.pos_of_len);
                buf[fmavx_status.pos_of_len] = len;
            }
#endif

            status->rx_state = FASTMAVLINK_FASTPARSE_STATE_FRAME;
        }
        return FASTMAVLINK_PARSE_RESULT_HAS_HEADER;

    case FASTMAVLINK_FASTPARSE_STATE_FRAME:
CHECKRANGEBUF(status->rx_cnt);
        buf[status->rx_cnt++] = c; // crc16, signature
        if (status->rx_cnt >= status->rx_frame_len) {
            status->rx_cnt = 0;
            status->rx_state = FASTMAVLINK_PARSE_STATE_IDLE;
            result->res = FASTMAVLINK_PARSE_RESULT_OK;
            result->frame_len = status->rx_frame_len;
CHECKRANGEBUF(result->frame_len);
            return FASTMAVLINK_PARSE_RESULT_OK;
        }
        result->res = FASTMAVLINK_PARSE_RESULT_HAS_HEADER;
        return FASTMAVLINK_PARSE_RESULT_HAS_HEADER;
    }

    // should never get to here
    fmav_parse_reset(status);
    result->res = FASTMAVLINK_PARSE_RESULT_NONE;
    return FASTMAVLINK_PARSE_RESULT_NONE;
}


// convenience wrapper
// returns 0, or 1
FASTMAVLINK_FUNCTION_DECORATOR uint8_t fmavX_parse_and_checkX_to_frame_buf(fmav_result_t* const result, uint8_t* const buf, fmav_status_t* const status, uint8_t c)
{
uint8_t res;

    res = fmavX_parseX_to_frame_buf(result, buf, status, c);
    // result can be NONE, HAS_HEADER, or OK
    if (res != FASTMAVLINK_PARSE_RESULT_OK) return 0;

    res = fmav_check_frame_buf(result, buf);
    // result can be MSGID_UNKNOWN, LENGTH_ERROR, CRC_ERROR, SIGNATURE_ERROR, or OK
    if (res == FASTMAVLINK_PARSE_RESULT_MSGID_UNKNOWN || res == FASTMAVLINK_PARSE_RESULT_OK) {
        return 1;
    }

    return 0;
}


//-------------------------------------------------------
// Compression
//-------------------------------------------------------
/*
Compression scheme X4
Copyright (c) OlliW, OlliW42, www.olliw.eu
For terms of use/license see above permission notice.

The concept developed here is based on observations of the distribution of the bytes in the payload of
MAVLink messages. If the actual distribution is very different, the scheme becomes less effective, obviously.
The observations are:
- ca. 20% - 25% of the bytes in the payload are 0 (after trailing zero removal in v2)
- ca. 3% - 4% of the bytes in the payload are 255
- all other bytes are present "nearly" similarly with low probability, ranging from ca. 1% - 0.15%
- the bytes 1 - 16 are present with about 10% probability
This distribution means that beyond dealing with the many 0 and 255 there is actually not so much to compress,
since the entropy is already relatively high.

As a rough estimate for what can be achieved let's assume that all 0 and 255 can be compressed away, which
gives a payload compression of ca 25%. Taking into account the header, we can't get more than ca 15% overall
compression.

Plenty of schemes were tried, this was (so far by far) the "best" one:

000             -> 0
0010            -> 255
00110 + 8 bits  -> RLE for 0: the code is followed by 8 bits to encode 1-255 0 bytes
00111 + 8 bits  -> RLE for 255: the code is followed by 8 bits to encode 1-255 255 bytes
10    + 6 bits  -> 1 .. 64
11    + 6 bits  -> 191 .. 254
01    + 7 bits  -> codes for remaining bytes not covered by the other branches

In decompression, detection of the end in the last byte is a problem.
For the scheme however, it is easily possible by noting that the bit sequences
  1111111
   111111
    11111
     1111
      111
       11
        1
are all not possible. The end can thus be marked by simply setting the last bits in
the last byte all to 1.
*/
#ifdef MAVLINKX_COMPRESSION

//-------------------------------------------------------
//-- compression
// we can use payload_out buffer as working buffer

#ifndef MAVLINKX_ENCODE_BITBUFFER_ENABLE

// len_out & out_bit index the next bit position to write to
void _fmavX_encode_put_bits(uint8_t* const payload_out, uint16_t* const len_out, uint16_t code, uint8_t code_bit_len)
{
CHECKRANGE(code_bit_len,14);

    uint16_t cur_code_bit = (uint16_t)1 << (code_bit_len - 1);

    for (uint8_t i = 0; i < code_bit_len; i++) {
        if (!(code & cur_code_bit)) { // clear the bit

CHECKRANGE(*len_out,258);

            payload_out[*len_out] &=~ fmavx_status.out_bit;
        }
        cur_code_bit >>= 1; // next bit from code
        fmavx_status.out_bit >>= 1; // next bit pos in out bytes
        if (fmavx_status.out_bit == 0) { // out byte completely done, go to next out byte
            (*len_out)++;
            fmavx_status.out_bit = 0x80;

CHECKRANGE(*len_out,258);

            payload_out[*len_out] = 0xFF;
        }
    }
}


void _fmavX_encode_flush_bits(uint8_t* const payload_out, uint16_t* const len_out)
{
    if (fmavx_status.out_bit != 0x80) { // handle last out byte if not completed
        (*len_out)++; // count it
    }
}

#else

// append len bits of code to the stream
void _fmavX_encode_put_bits(uint8_t* payload_out, uint16_t* len_out, uint16_t code, uint8_t len)
{
    fmavx_status.bit_buf = (fmavx_status.bit_buf << len) | code; // shift to left, and add code
    fmavx_status.bit_cnt += len;

    while (fmavx_status.bit_cnt >= 8) { // flush whole bytes
        fmavx_status.bit_cnt -= 8;

CHECKRANGE(*len_out,258);

        payload_out[(*len_out)++] = fmavx_status.bit_buf >> fmavx_status.bit_cnt;
    }
}


// flush remaining bits (and pad with 1's)
void _fmavX_encode_flush_bits(uint8_t* payload_out, uint16_t* len_out)
{
    if (fmavx_status.bit_cnt > 0) {
        uint32_t pad = (1 << (8 - fmavx_status.bit_cnt)) - 1; // nice trick to generate e.g. 0b00000011 for count = 6
        payload_out[(*len_out)++] = (fmavx_status.bit_buf << (8 - fmavx_status.bit_cnt)) | pad;
    }
}

#endif // MAVLINKX_ENCODE_BITBUFFER_ENABLE


void _fmavX_encode_rle(uint8_t* const payload_out, uint16_t* const len_out, uint8_t c, uint8_t RLE_cnt)
{
uint16_t code;
uint8_t bits;

    if (c == 0x00) {
        code = 0; // each 000, 3 bits: up to 4 of them are shorter
        bits = 3 * RLE_cnt;
        if (RLE_cnt > 4) { code = ((uint16_t)0b00110 << 8) + RLE_cnt; bits = 13; } // 5 bit code + 8 bits
    } else { // 0xFF
        bits = 4 * RLE_cnt; // each 0010, 4 bits: up to 3 of them are shorter
        code = 0b001000100010 >> ((12 - bits) & 0x0F);
        if (RLE_cnt > 3) { code = ((uint16_t)0b00111 << 8) + RLE_cnt; bits = 13; } // 5 bit code + 8 bits
    }
    _fmavX_encode_put_bits(payload_out, len_out, code, bits);
}


uint8_t _fmavX_payload_compress(uint8_t* const payload_out, uint16_t* const len_out, const uint8_t* const payload, uint16_t len)
{
uint16_t code; // can be 2 - 13 bits
uint8_t is_in_RLE;
uint8_t RLE_char;
uint16_t RLE_cnt;

    code = 0;
    *len_out = 0;
    payload_out[0] = 0xFF; // we use 1's as stop marker in last byte, so it's easier to fill with 0xFF

    is_in_RLE = 0;
    RLE_char = 0; // to make gcc12 happy, avoid warning may be used uninitialized
    RLE_cnt = 0;

    fmavx_status.out_bit = 0x80;
    fmavx_status.bit_buf = 0;
    fmavx_status.bit_cnt = 0;

    for (uint16_t n = 0; n < len; n++) {
CHECKRANGE(n,256);
        uint8_t c = payload[n];

CHECKRANGE(*len_out,256);

        if (is_in_RLE) {
            if (c == RLE_char) {
                RLE_cnt++;
            } else {
                is_in_RLE = 0;
                _fmavX_encode_rle(payload_out, len_out, RLE_char, RLE_cnt);
            }
        }

        // handle c
        if (!is_in_RLE) {
            uint8_t bits = 8;
            if (c == 0x00 || c == 0xFF) {
                is_in_RLE = 1;
                RLE_char = c;
                RLE_cnt = 1;
            } else
            if (c >= 1 && c <= 64) {
                code = (uint16_t)0b10 << 6; // 10: 2 bit code + 6 bits = 8 bits length
                code += (c - 1); // 0 .. 63
            } else
            if (c >= 191 && c <= 254) {
                code = (uint16_t)0b11 << 6; // 11: 2 bit code + 6 bits = 8 bits length
                code += (c - 191); // 0 .. 63
            } else {
                // 65 .. 190
                code = (uint16_t)0b01 << 7; // 01: 2 bit code + 7 bits = 9 bits length
                code += (c - 65); // 0 .. 125
                bits = 9;
            }
            if (!is_in_RLE) _fmavX_encode_put_bits(payload_out, len_out, code, bits);
        }

        // compression doesn't reduce payload len
        // check it inside loop to prevent to write into memory outside of payload buffer
        if (*len_out >= len) return 0;
    }

    if (is_in_RLE) { // handle pending RLE
        _fmavX_encode_rle(payload_out, len_out, RLE_char, RLE_cnt);
    }

    _fmavX_encode_flush_bits(payload_out, len_out); // handle last out byte if not completed

    // compression didn't reduce payload len
    if (*len_out >= len) return 0;

CHECKRANGE(*len_out,256);

    return 1;
}


//-------------------------------------------------------
//-- decompression

typedef enum {
    MAVLINKX_CODE_0 = 0,      // 000
    MAVLINKX_CODE_255,        // 0010
    MAVLINKX_CODE_0_RLE,      // 00110  + 8 bits
    MAVLINKX_CODE_255_RLE,    // 00111  + 8 bits
    MAVLINKX_CODE_1_64,       // 10     + 6 bits
    MAVLINKX_CODE_191_254,    // 11     + 6 bits
    MAVLINKX_CODE_65_190,     // 01     + 7 bits
    MAVLINKX_CODE_UNDEFINED,  // ????  111, 1111, 11111  used as EOF
} fmavx_code_e;


// TODO: shouldn't be global
uint8_t fmavx_in_buf[300];


#ifndef MAVLINKX_DECODE_BITBUFFER_ENABLE

uint8_t _fmavX_decode_get_bits(uint8_t* const code, uint16_t len, uint8_t bits_len)
{
    *code = 0;
    for (uint8_t i = 0; i < bits_len; i++) {
        if (fmavx_status.in_pos >= len) { // reached end
            return 0;
        }
        *code <<= 1;

CHECKRANGE(fmavx_status.in_pos,258);

        if (fmavx_in_buf[fmavx_status.in_pos] & fmavx_status.in_bit) { // set the bit
            *code |= 0x01;
        }
        fmavx_status.in_bit >>= 1; // next bit in in byte
        if (fmavx_status.in_bit == 0) { // in byte completely done, go to next in byte
            fmavx_status.in_pos++;
            fmavx_status.in_bit = 0x80;
        }
    }
    return 1;
}

#else

// It terminates differently: it returns 0 if there is not enough bits to read WITHOUT having digested
// these bits into code. It thus only does the same as the previous version if code is not used when it
// terminates, but that's what we are doing.

uint8_t _fmavX_decode_get_bits(uint8_t* const code, uint16_t len, uint8_t bits_len)
{
    while (fmavx_status.bit_cnt < bits_len) { // not enough bits in buffer
        if (fmavx_status.in_pos >= len) { // reached end in fact
            return 0;
        }

CHECKRANGE(fmavx_status.in_pos,258);

        fmavx_status.bit_buf = (fmavx_status.bit_buf << 8) | fmavx_in_buf[fmavx_status.in_pos++]; // shift and fill in next byte
        fmavx_status.bit_cnt += 8;
    }

    uint32_t mask = ((uint32_t)1 << bits_len) - 1; // nice trick to get e.g. 0b00111111 for bits_len = 6
    *code = (fmavx_status.bit_buf >> (fmavx_status.bit_cnt - bits_len)) & mask;
    fmavx_status.bit_cnt -= bits_len;
    //fmavx_status.bit_buf &= (1 << fmavx_status.bit_cnt) - 1; // this not really needed since unused bits are never looked at

    return 1;
}

#endif // MAVLINKX_DECODE_BITBUFFER_ENABLE


void _fmavX_payload_decompress(uint8_t* const payload_out, uint16_t* const len_out, uint16_t len)
{
    memcpy(fmavx_in_buf, payload_out, len); // copy current payload into work buffer

    *len_out = 0;

    fmavx_status.in_pos = 0;
    fmavx_status.in_bit = 0x80;
    fmavx_status.bit_buf = 0;
    fmavx_status.bit_cnt = 0;

CHECKRANGE(len,258);

    while (*len_out < UINT8_MAX) { // more is damaged
        uint8_t c;

        // get next code
        uint8_t code = MAVLINKX_CODE_UNDEFINED;

        if (_fmavX_decode_get_bits(&c, len, 2)) {
            if (c == 0b10) { // 10
                code = MAVLINKX_CODE_1_64;
            } else
            if (c == 0b11) { // 11
                code = MAVLINKX_CODE_191_254;
            } else
            if (c == 0b01) { // 01
                code = MAVLINKX_CODE_65_190;
            } else // 00
            if (_fmavX_decode_get_bits(&c, len, 1)) {
                if (c == 0b0) { // 000
                    code = MAVLINKX_CODE_0;
                } else // 001
                if (_fmavX_decode_get_bits(&c, len, 1)) {
                    if (c == 0b0) { // 0010
                        code = MAVLINKX_CODE_255;
                    } else // 0011
                    if (_fmavX_decode_get_bits(&c, len, 1)) {
                        if (c == 0b0) { // 00110
                            code = MAVLINKX_CODE_0_RLE;
                        } else { // 00111
                            code = MAVLINKX_CODE_255_RLE;
                        }
                    }
                }
            }
        }

        if (code == MAVLINKX_CODE_UNDEFINED) return; // end

        switch (code) {
            case MAVLINKX_CODE_0:
CHECKRANGE(*len_out,256);
                payload_out[(*len_out)++] = 0x00;
                break;
            case MAVLINKX_CODE_255:
CHECKRANGE(*len_out,256);
                payload_out[(*len_out)++] = 0xFF;
                break;
            case MAVLINKX_CODE_0_RLE:
            case MAVLINKX_CODE_255_RLE:
                if (!_fmavX_decode_get_bits(&c, len, 8)) return; // end
CHECKRANGE(*len_out+c,256);
                if (*len_out + c > UINT8_MAX) return;
                memset(&payload_out[*len_out], (code == MAVLINKX_CODE_0_RLE) ? 0 : 0xFF, c);
                *len_out += c;
                break;
            case MAVLINKX_CODE_1_64:
                 if (!_fmavX_decode_get_bits(&c, len, 6)) return; // end
                 payload_out[(*len_out)++] = c + 1;
                break;
            case MAVLINKX_CODE_191_254:
                 if (!_fmavX_decode_get_bits(&c, len, 6)) return; // end
CHECKRANGE(*len_out,256);
                 payload_out[(*len_out)++] = c + 191;
                break;
            case MAVLINKX_CODE_65_190:
                if (!_fmavX_decode_get_bits(&c, len, 7)) return; // end
                if (c > 125) return; // invalid token, so just jump out
CHECKRANGE(*len_out,256);
                payload_out[(*len_out)++] = c + 65;
                break;
        }
    }
}


#endif // MAVLINKX_COMPRESSION


#ifdef MAVLINKX_O3
  #ifdef __GNUC__
    #pragma GCC pop_options
  #endif
#endif


#endif // MAVLINKX_H

