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
#include "modes.h"


// LoRa with the explicit header, without the chip's CRC, coding rate 4/5; long interleaving (LI) is the 2.4 GHz modes'
static uint32_t lora_toa_us(const tModeRadio* const r, bool li, uint8_t len)
{
    uint16_t bits = 8 * len;
    uint8_t sym_bits = 4 * r->rate;
    uint16_t sym;
    if (li) {
        sym = (5 * bits + sym_bits - 1) / sym_bits;
    } else {
        sym = 5 * ((bits + 20 + ((r->rate >= 7) ? 8 : 0) - 1) / sym_bits); // rounded up, four times SF bits are in the header's symbols
    }
    uint32_t sym_quarters = 4 * (LORA_PREAMBLE + 8 + sym) + ((r->rate <= 6) ? 25 : 17); // 6.25 or 4.25 more: sync word, SFD
    uint32_t bw_100hz = (r->bw_khz == 800) ? 8125 : r->bw_khz * 10;
    uint32_t sym_ns = (10000000UL << r->rate) / bw_100hz;
    return (sym_quarters * sym_ns) / 4000;
}


// 32 bits of preamble, 21 more and the sync word; coded are the header, the data and 6 bits to end with
static uint32_t flrc_toa_us(uint16_t kbps, uint8_t len)
{
    uint32_t coded = 16 + 8UL * len + 6;
    uint32_t bits = 32 + 21 + 32 + ((kbps > 650) ? (4 * coded + 2) / 3 : 2 * coded);
    return (1000 * bits) / kbps;
}


uint8_t fsk_preamble_bits(uint16_t kbps) { return (kbps > 100) ? 32 : 16; } // the receiver gets as long to settle


static uint32_t fsk_toa_us(uint16_t kbps, uint8_t len) // with 16 bits of sync word and the length
{
    return (1000 * (fsk_preamble_bits(kbps) + 16 + 8 + 8UL * len)) / kbps;
}


// both ends count with it, so where the chips of a band differ it is one number all the same
uint32_t mode_toa_us(uint8_t mode, bool is_2p4, uint8_t len)
{
    const tModeRadio* r = mode_radio(mode, is_2p4);
    if (mode == MODE_LONG_7X) return 22560; // no header, the length is fixed
    if (r->modem == MODEM_FLRC) return flrc_toa_us(r->rate, len);
    if (r->modem == MODEM_FSK) return fsk_toa_us(r->rate, len);
    return lora_toa_us(r, is_2p4, len);
}


#endif // AIRTIME_H
