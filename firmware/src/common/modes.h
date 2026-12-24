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
#include "setup_types.h"


#define LORA_PREAMBLE  12 // symbols, in every LoRa mode


typedef struct
{
    uint8_t sf; // LoRa's spreading factor, 0: FLRC, FSK
    uint16_t bw_khz; // 800 is LoRa's 812.5
    int8_t sensitivity_dbm; // the data sheets'
} tModeRadio;


typedef struct
{
    uint16_t period_ms; // of a cycle: a frame of the Tx and the answer
    tModeRadio on_2p4;
    tModeRadio sub_ghz;
} tMode;


// in the order of MODE_ENUM; zeros where the mode is not for that band
const tMode mode_table[] = {
    // cycle      2.4 GHz           below 1 GHz
    {  20, { 5,  800, -105 }, { 0,   0,    0 } }, // MODE_50HZ
    {  32, { 6,  800, -108 }, { 5, 500, -111 } }, // MODE_31HZ
    {  53, { 7,  800, -112 }, { 6, 500, -112 } }, // MODE_19HZ
    {   9, { 0, 1000, -104 }, { 0,   0,    0 } }, // MODE_FLRC_111HZ
    {  20, { 5,  800, -105 }, { 0, 250, -106 } }, // MODE_FSK_50HZ, in dual band with LoRa beside it on 2.4 GHz
    {  53, { 0,    0,    0 }, { 6, 500, -112 } }, // MODE_19HZ_7X
    {  55, { 0,    0,    0 }, { 5, 500, -111 } }, // MODE_18HZ
    { 560, { 0,    0,    0 }, { 5, 125, -117 } }, // MODE_LR, 52.8 ms in the air each side are 9.4 %
    {  60, { 0,    0,    0 }, { 5, 250, -114 } }, // MODE_17HZ
    { 120, { 0,    0,    0 }, { 5, 125, -117 } }, // MODE_8HZ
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
    case MODE_50HZ: return MODE_FSK_50HZ;
    case MODE_FSK_50HZ: return MODE_50HZ;
    case MODE_19HZ: return MODE_18HZ;
    case MODE_18HZ: return MODE_19HZ;
    case MODE_LR: return MODE_8HZ;
    case MODE_8HZ: return MODE_LR;
    }
    return mode;
}


bool mode_is_slow(uint8_t mode) { return mode_table[mode].period_ms > 50; } // MAVLink X compresses then


int8_t mode_sensitivity_dbm(uint8_t mode, uint8_t band) // the receiver's
{
    return mode_radio(mode, band == SETUP_FREQUENCY_BAND_2P4_GHZ)->sensitivity_dbm;
}


#endif // MODES_H
