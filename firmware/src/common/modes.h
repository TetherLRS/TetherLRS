//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The modes: how long a cycle is, and what the radio is set to on 2.4 GHz and below 1 GHz
//*******************************************************
#ifndef MODES_H
#define MODES_H
#pragma once


#include <inttypes.h>
#include "common_conf.h"
#include "setup_types.h"


#define LORA_PREAMBLE  12 // symbols, in every LoRa mode


typedef enum {
    MODEM_LORA = 0, // coding rate 4/5
    MODEM_FLRC, // coding rate 1/2 at 650 kb/s, 3/4 at 1300
    MODEM_FSK, // 100 and 250 kb/s
} MODEM_ENUM;


typedef struct
{
    uint8_t modem; // MODEM_ENUM
    uint16_t rate; // LoRa's spreading factor, or kb/s
    uint16_t bw_khz; // what a channel takes, 0: the mode is not for this band; LoRa's 812.5 is 800
    int8_t sensitivity_dbm; // the data sheets'
} tModeRadio;


typedef struct
{
    uint16_t period_ms; // of a cycle: a frame of the Tx and the answer
    uint8_t half; // the longest frame while both ends have data; the cycle has room for two of them
    uint8_t cap; // the longest at all, see share.h; FLRC's chips take no more than 127
    tModeRadio on_2p4;
    tModeRadio sub_ghz;
} tMode;


// In the order of MODE_ENUM. The faster the modem, the more of a cycle the turnarounds take: longer frames make up for it
const tMode mode_table[] = {
    //      frames              2.4 GHz                            below 1 GHz
    {   6, 127, 127,           { MODEM_FLRC, 1300, 1500, -100 }, {} }, // MODE_TURBO_PLUS
    {   9, 110, 127,           { MODEM_FLRC,  650, 1000, -104 }, {} }, // MODE_TURBO
    {  11, 110, FRAME_LEN_MAX, { MODEM_FSK,   250,  500,  -97 }, { MODEM_FSK,  250, 500, -105 } }, // MODE_FAST_PLUS
    {  20,  91, FRAME_LEN_MAX, { MODEM_LORA,    5,  800, -105 }, {} }, // MODE_FAST
    {  20,  91, FRAME_LEN_MAX, { MODEM_LORA,    5,  800, -105 }, { MODEM_FSK,  100, 250, -106 } }, // MODE_FAST_FSK, in dual band with LoRa beside it on 2.4 GHz
    {  32,  91, FRAME_LEN_MAX, { MODEM_LORA,    6,  800, -108 }, { MODEM_LORA,   5, 500, -111 } }, // MODE_MEDIUM
    {  53,  91, FRAME_LEN_MAX, { MODEM_LORA,    7,  800, -112 }, { MODEM_LORA,   6, 500, -112 } }, // MODE_LONG
    {  53,  91, FRAME_LEN_MAX, {},                               { MODEM_LORA,   6, 500, -112 } }, // MODE_LONG_7X
    {  55,  91, FRAME_LEN_MAX, {},                               { MODEM_LORA,   5, 500, -111 } }, // MODE_LONG_EU
    {  60,  91, FRAME_LEN_MAX, {},                               { MODEM_LORA,   5, 250, -114 } }, // MODE_LONG_PLUS
    { 120,  91, FRAME_LEN_MAX, {},                               { MODEM_LORA,   5, 125, -117 } }, // MODE_XLONG
    { 560,  91, FRAME_LEN_MAX, {},                               { MODEM_LORA,   5, 125, -117 } }, // MODE_XLONG_EU, 52.8 ms in the air each side are 9.4 %
};
static_assert(sizeof(mode_table) / sizeof(tMode) == MODE_AUTO, "mode_table");


const tModeRadio* mode_radio(uint8_t mode, bool is_2p4)
{
    return (is_2p4) ? &mode_table[mode].on_2p4 : &mode_table[mode].sub_ghz;
}


uint8_t mode_rate_hz(uint8_t mode) // cycles a second
{
    return (1000 + mode_table[mode].period_ms / 2) / mode_table[mode].period_ms;
}


// another band's or region's mode with the same name for the user, see SETUP_OPT_MODE
uint8_t mode_same_name(uint8_t mode)
{
    switch (mode) {
    case MODE_FAST: return MODE_FAST_FSK;
    case MODE_FAST_FSK: return MODE_FAST;
    case MODE_LONG: return MODE_LONG_EU;
    case MODE_LONG_EU: return MODE_LONG;
    case MODE_XLONG_EU: return MODE_XLONG;
    case MODE_XLONG: return MODE_XLONG_EU;
    }
    return mode;
}


bool mode_is_slow(uint8_t mode) { return mode_table[mode].period_ms > 50; } // MAVLink X compresses then
bool mode_is_quick(uint8_t mode) { return mode_table[mode].period_ms < 15; } // time for a payload to be sent again more often


int8_t mode_sensitivity_dbm(uint8_t mode, uint8_t band) // the receiver's
{
    return mode_radio(mode, band == SETUP_FREQUENCY_BAND_2P4_GHZ)->sensitivity_dbm;
}


#endif // MODES_H
