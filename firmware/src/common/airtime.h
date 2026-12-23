//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// How long a frame is in the air, and how many bytes a cycle has room for
//*******************************************************
// The radios' own formulas, with the preamble and headers all modes use. The 2.4 GHz ones agree with an SX1280 timed
// from SetTx to TX_DONE at 9, 91, 127 and 173 bytes, see test_airtime.cpp.
#ifndef AIRTIME_H
#define AIRTIME_H
#pragma once


#include <inttypes.h>
#include "setup_types.h"


#define AIRTIME_LORA_PREAMBLE  12 // symbols, in every LoRa mode


// LoRa with the explicit header, without the chip's CRC, coding rate 4/5; long interleaving (LI) is the 2.4 GHz modes'
static uint32_t lora_toa_us(uint8_t sf, uint32_t bw_100hz, bool li, uint8_t len)
{
    uint16_t bits = 8 * len;
    uint8_t sym_bits = 4 * sf;
    uint16_t sym;
    if (li) {
        sym = (5 * bits + sym_bits - 1) / sym_bits;
    } else {
        sym = 5 * ((bits + 20 + ((sf >= 7) ? 8 : 0) - 1) / sym_bits); // rounded up, four times SF bits are in the header's symbols
    }
    uint32_t sym_quarters = 4 * (AIRTIME_LORA_PREAMBLE + 8 + sym) + ((sf <= 6) ? 25 : 17); // 6.25 or 4.25 more: sync word, SFD
    uint32_t sym_ns = (10000000UL << sf) / bw_100hz;
    return (sym_quarters * sym_ns) / 4000;
}


// both ends count with it, so where the chips of a band differ it is one number all the same
uint32_t mode_toa_us(uint8_t mode, bool is_2p4, uint8_t len)
{
    switch (mode) {
    case MODE_FLRC_111HZ: return 192 + (1600UL * len) / 65; // 650 kb/s, coded 1/2
    case MODE_FSK_50HZ: if (!is_2p4) return 400 + 80UL * len; break; // 100 kb/s; dual band: 2.4 GHz has LoRa beside it
    case MODE_19HZ_7X: return 22560; // no header, the length is fixed
    }
    if (is_2p4) {
        return lora_toa_us((mode == MODE_19HZ) ? 7 : (mode == MODE_31HZ) ? 6 : 5, 8125, true, len);
    }
    switch (mode) {
    case MODE_19HZ: return lora_toa_us(6, 5000, false, len);
    case MODE_17HZ: return lora_toa_us(5, 2500, false, len);
    case MODE_8HZ:
    case MODE_LR: return lora_toa_us(5, 1250, false, len);
    }
    return lora_toa_us(5, 5000, false, len); // MODE_31HZ, MODE_18HZ
}


#endif // AIRTIME_H
