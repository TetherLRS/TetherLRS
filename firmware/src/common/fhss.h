//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Frequency hopping: the channels of the bands, and the sequence each radio goes through
// Frequencies are in kHz, a radio's register value is worked out where it is tuned (radio_freq_reg()).
// The cycles of a link are numbered, and a cycle's number tells its channel. A round goes once through the sequence's
// channels. Without a privacy level every round is the same and its place is told in each frame. With one the link's key
// picks the channels and shuffles them anew for every round: who does not have the key cannot tell the next channel.
//*******************************************************
#ifndef FHSS_H
#define FHSS_H
#pragma once


#include <stdint.h>
#include "common_conf.h"
#include "hal/device_conf.h"
#include "setup_types.h"
#include "thirdparty/monocypher/src/monocypher.h"


#define FHSS_MAX_NUM            32 // in a sequence
#define FHSS_CHANNELS_MAX       80 // in a band


//-------------------------------------------------------
// Channels
//-------------------------------------------------------

struct tFhssChannels
{
    uint32_t first_khz;
    uint16_t step_khz;
    uint8_t num;
    const uint16_t* offset_khz; // of each channel from first_khz, where they are not evenly spaced

    uint32_t khz(uint8_t ch) const { return first_khz + ((offset_khz) ? offset_khz[ch] : (uint32_t)step_khz * ch); }
};


// in the order of SETUP_FREQUENCY_BAND_ENUM; a bind has a channel of its own, no sequence uses it
const struct { tFhssChannels channels; uint8_t bind_channel; } fhss_band[] = {
    { { 2401000, 1000, 80, nullptr }, 46 }, // 2.4 GHz, to 2480
    { {  902400,  600, 43, nullptr }, 19 }, // 915 MHz FCC, 902-928
    { {  863275,  525, 10, nullptr },  0 }, // 868 MHz, to 868.0: above it are the alarm systems
    { {  433360,  560,  3, nullptr },  0 }, // 433.05-434.79
    { {  430400,  600, 33, nullptr }, 10 }, // 70 cm, US amateurs, 430-450
    { {  865375,  525,  4, nullptr },  0 }, // 866 MHz India, 865-867
};
static_assert(sizeof(fhss_band) / sizeof(fhss_band[0]) == FREQUENCY_BAND_NUM, "fhss_band");


// EU plans (EN 300 220-2 bands K 863-865, L 865-868, M 868-868.6, N 868.7-869.2, all 25 mW e.r.p.)
// polite spectrum access allows 100 s per hour on each channel, so all channels are used evenly
// no channel crosses a band edge, and none touches the alarm bands
const uint16_t fhss_868_eu_lora[] = { // 500 kHz wide
    375, 1000, 1625,                    // K
    2333, 2917, 3500, 4083, 4667,       // L
    5300,                               // M
};
const uint16_t fhss_868_eu_fsk[] = { // 250 kHz apart
    250, 500, 750, 1000, 1250, 1500, 1750,                              // K
    2250, 2500, 2750, 3000, 3250, 3500, 3750, 4000, 4250, 4500, 4750,   // L
    5175, 5425,                                                         // M
    5950,                                                               // N
};

// in the order of FHSS_PLAN_ENUM
const tFhssChannels fhss_plan[] = {
    { 0, 0, 0, nullptr }, // FHSS_PLAN_DEFAULT, the band's channels
    { 863000, 0, sizeof(fhss_868_eu_lora) / sizeof(uint16_t), fhss_868_eu_lora },
    { 863000, 0, sizeof(fhss_868_eu_fsk) / sizeof(uint16_t), fhss_868_eu_fsk },
    { 869525, 0, 1, nullptr }, // band O 869.4-869.65 MHz, 500 mW e.r.p. at 10 % duty
};
static_assert(sizeof(fhss_plan) / sizeof(fhss_plan[0]) == FHSS_PLAN_CUSTOM, "fhss_plan");


// the custom plan (Region = custom): channels of the mode's bandwidth across the span, around the centre
tFhssChannels fhss_custom = {};

uint8_t fhss_custom_plan_set(uint32_t centre_khz, uint16_t span_khz, uint16_t bw_khz)
{
    uint16_t n = (bw_khz) ? span_khz / bw_khz : 1;
    if (n < 1) n = 1;
    if (n > FHSS_MAX_NUM) n = FHSS_MAX_NUM;
    fhss_custom.first_khz = centre_khz - ((uint32_t)(n - 1) * bw_khz) / 2;
    fhss_custom.step_khz = bw_khz;
    fhss_custom.num = n;
    return n;
}


// how many channels a sequence has: a plan's are all in use. The slow modes have fewer, as a listening receiver waits on
// one channel until the Tx has gone through all of its own
uint8_t fhss_num(uint8_t band, uint8_t plan, uint8_t mode)
{
    if (plan == FHSS_PLAN_CUSTOM) return fhss_custom.num;
    if (plan != FHSS_PLAN_DEFAULT) return fhss_plan[plan].num;
    switch (band) {
    case SETUP_FREQUENCY_BAND_2P4_GHZ: return (mode == MODE_19HZ) ? 12 : (mode == MODE_31HZ) ? 18 : 24;
    case SETUP_FREQUENCY_BAND_915_MHZ_FCC: return 25; // FCC 15.247(a)(1)(i)
    case SETUP_FREQUENCY_BAND_868_MHZ: return 6; // a narrow band
    case SETUP_FREQUENCY_BAND_70_CM_HAM: return (mode == MODE_19HZ || mode == MODE_19HZ_7X) ? 12 : 18;
    default: return fhss_band[band].channels.num - 1;
    }
}


//-------------------------------------------------------
// Sequence of one radio
//-------------------------------------------------------

class tFhssSequence
{
  public:
    // key: 32 bytes, or nullptr; which: of the link's sequences, two bands do not go alike
    void Init(const tFhssGlobalConfig* const c, const uint8_t* const _key = nullptr, uint8_t _which = 0)
    {
        key = _key;
        which = _which;
        // the EU wants a pause between two frames on one channel: there a channel stays in its third of the round
        parts = (c->Plan == FHSS_PLAN_868_EU_LORA || c->Plan == FHSS_PLAN_868_EU_FSK) ? 3 : 1;

        channels = (c->Plan == FHSS_PLAN_DEFAULT) ? &fhss_band[c->FrequencyBand].channels :
                   (c->Plan == FHSS_PLAN_CUSTOM) ? &fhss_custom : &fhss_plan[c->Plan];

        uint8_t pool[FHSS_CHANNELS_MAX]; // the channels not picked yet
        uint8_t left = 0;
        for (uint8_t ch = 0; ch < channels->num; ch++) {
            if (may_use(c, ch)) pool[left++] = ch;
        }

        cnt = (c->Num < left) ? c->Num : left;
        uint32_t seed = c->Seed;
        if (key) seed = key_stream(UINT32_MAX)[0] | ((uint32_t)stream[1] << 8) | ((uint32_t)stream[2] << 16);
        for (uint8_t k = 0; k < cnt; k++) {
            uint8_t i = prng(&seed) % left;
            // not beside the one before, as long as there are others: what disturbs one is on the other too
            for (uint8_t n = 1; n < left && k > 0 && beside(pool[i], ch_list[k - 1]); n++) i = (i + 1) % left;
            ch_list[k] = pool[i];
            pool[i] = pool[--left];
        }
        for (uint8_t k = 0; k < cnt; k++) order[k] = k;
        round = 0;
        shuffled = false;
    }

    // what the i-th cycle of a round uses
    uint8_t At(uint32_t _round, uint8_t i)
    {
        if (key && (!shuffled || _round != round)) shuffle(_round);
        return order[i];
    }

    uint8_t Cnt(void) const { return cnt; }
    uint8_t Channel(uint8_t i) const { return ch_list[i]; }
    uint32_t KHz(uint8_t i) const { return channels->khz(ch_list[i]); }

  private:
    const uint8_t* key_stream(uint32_t n)
    {
        uint8_t nonce[12] = { (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24), which };
        crypto_chacha20_ietf(stream, nullptr, sizeof(stream), key, nonce, 0);
        return stream;
    }

    void shuffle(uint32_t _round)
    {
        key_stream(_round);
        for (uint8_t k = 0; k < cnt; k++) order[k] = k;
        for (uint8_t p = 0; p < parts; p++) {
            uint8_t from = (p * cnt) / parts;
            for (uint8_t left = ((p + 1) * cnt) / parts - from; left > 1; left--) {
                uint8_t a = from + left - 1;
                uint8_t b = from + (((uint16_t)stream[2 * a] << 8) | stream[2 * a + 1]) % left;
                uint8_t swap = order[a]; order[a] = order[b]; order[b] = swap;
            }
        }
        round = _round;
        shuffled = true;
    }

    static bool beside(uint8_t a, uint8_t b) { return (a <= b + 1 && b <= a + 1); }

    bool may_use(const tFhssGlobalConfig* const c, uint8_t ch)
    {
        if (c->Plan != FHSS_PLAN_DEFAULT) return true;
        if (ch == fhss_band[c->FrequencyBand].bind_channel) return false;
        // Ortho: a third of the channels each, for links side by side, in the bands with enough of them
        if (c->Ortho >= ORTHO_1_3 && c->Ortho <= ORTHO_3_3 && channels->num >= 30 && (ch % 3) != c->Ortho - ORTHO_1_3) return false;
        if (c->FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ && c->Except != EXCEPT_NONE) { // a WiFi channel, 22 MHz wide
            uint32_t wifi_khz = (c->Except == EXCEPT_2P4_GHZ_WIFIBAND_1) ? 2412000 : (c->Except == EXCEPT_2P4_GHZ_WIFIBAND_6) ? 2437000 :
                                (c->Except == EXCEPT_2P4_GHZ_WIFIBAND_11) ? 2462000 : 2472000;
            uint32_t khz = channels->khz(ch);
            if (khz + 11000 >= wifi_khz && khz <= wifi_khz + 11000) return false;
        }
        return true;
    }

    // linear congruential generator, Microsoft Visual C's: 0 ... 0x7FFF
    static uint16_t prng(uint32_t* const seed)
    {
        *seed = (214013 * *seed + 2531011) & 0x7FFFFFFF;
        return *seed >> 16;
    }

    const tFhssChannels* channels;
    uint8_t ch_list[FHSS_MAX_NUM];
    uint8_t cnt;
    const uint8_t* key;
    uint8_t which;
    uint8_t parts;
    uint8_t order[FHSS_MAX_NUM]; // of the round
    uint32_t round;
    bool shuffled;
    uint8_t stream[2 * FHSS_MAX_NUM];
};


//-------------------------------------------------------
// FHSS: the sequences of the one or two radios, and the bind
//-------------------------------------------------------
// Two radios on one band: the 2nd trails by Offset (dual redundant, bonded), or is in step (diversity). In dual band
// each has its own band's.
// A receiver that does not know the cycle waits on one channel after the other until it hears the Tx.

class tFhss
{
  public:
    void Init(const tFhssGlobalConfig* const c, const tFhssGlobalConfig* const c2, const uint8_t* const key = nullptr)
    {
        sequence[ANTENNA_1].Init(c, key);
        round_len = Cnt(ANTENNA_1);
        keyed = (key != nullptr);
#ifdef USE_SX2
        one_band = (c2->FrequencyBand == c->FrequencyBand);
        sequence[ANTENNA_2].Init(c2, key, (one_band) ? 0 : 1);
        offset = (c2->Offset) ? Cnt(ANTENNA_1) / 2 : 0; // of the hops in use, which can be fewer than Num
        while (round_len < Cnt(ANTENNA_2)) round_len += Cnt(ANTENNA_1); // one number tells both places
#endif
        bind_scan_mask = c->BindScan_mask;
        bind_band = c->FrequencyBand;
        is_in_binding = false;
        waiting = false;
        wait_i = 0;
        SetCycle(0);
    }

    //-- the link's cycles

    void HopToNext(void) { SetCycle(cycle + 1); }
    uint32_t Cycle(void) const { return cycle; }

    void SetCycle(uint32_t _cycle)
    {
        cycle = _cycle;
        update();
    }

    // what a frame says of its cycle: with a key the number's low byte, else the place in the round
    uint8_t Told(void) const { return (keyed) ? cycle : cycle % round_len; }

    // the cycle nearest to this end's that a frame can mean
    uint32_t Near(uint8_t told) const
    {
        if (keyed) return cycle + (int8_t)(told - (uint8_t)cycle);
        return cycle - cycle % round_len + told % round_len;
    }

    // the receiver follows the Tx; true: it was in step
    bool Follow(uint32_t _cycle)
    {
        bool right = (_cycle == cycle);
        waiting = false;
        SetCycle(_cycle);
        return right;
    }

    // whether a radio would hear a frame of that cycle where it listens now
    bool Fits(uint8_t antenna, uint32_t _cycle)
    {
        uint8_t a = (SEQUENCES > 1) ? antenna : ANTENNA_1;
        return at(a, _cycle) == ((waiting) ? trail(a, wait_i) : curr_i[a]);
    }

    //-- the receiver waits for the Tx, the cycles go on

    void Wait(void) { waiting = true; wait_i = (wait_i + 1) % round_len; }
    void GoAlong(void) { waiting = false; }
    bool Waiting(void) const { return waiting; }

    //-- channels

    uint32_t CurrKHz(uint8_t antenna)
    {
        if (is_in_binding) {
            uint8_t band = radio_bind_band(antenna);
            return fhss_band[band].channels.khz(fhss_band[band].bind_channel);
        }
        if (waiting) return KHz(antenna, trail(antenna, wait_i));
        return KHz(antenna, CurrI(antenna));
    }

    uint8_t CurrI(uint8_t antenna) const { return curr_i[(SEQUENCES > 1) ? antenna : ANTENNA_1]; }
    uint8_t Cnt(uint8_t antenna) { return of(antenna).Cnt(); }
    uint8_t Channel(uint8_t antenna, uint8_t i) { return of(antenna).Channel(i); }
    uint32_t KHz(uint8_t antenna, uint8_t i) { return of(antenna).KHz(i); }

    //-- bind: on the bind channel of a band; the receiver goes through all of its bands, 5 s on each

    void SetToBind(uint16_t frame_rate_ms)
    {
        is_in_binding = true;
        bind_listen_cnt = 5000 / frame_rate_ms;
        bind_listen_i = 0;
    }

    bool HopToNextBind(void) // true: another band now, BindBand()
    {
        if (!is_in_binding) return false;
        if (++bind_listen_i < bind_listen_cnt) return false;
        bind_listen_i = 0;
        for (uint8_t n = 0; n < FREQUENCY_BAND_NUM; n++) {
            bind_band = (bind_band + 1) % FREQUENCY_BAND_NUM;
            if (bind_scan_mask & (1 << bind_band)) return true;
        }
        return false;
    }

    uint8_t BindBand(void) { return bind_band; }

  private:
#ifdef USE_SX2
    static const uint8_t SEQUENCES = 2;
    tFhssSequence& of(uint8_t antenna) { return sequence[antenna]; }
    // where that radio is when the 1st is at place i
    uint8_t trail(uint8_t antenna, uint8_t i) { return ((antenna == ANTENNA_2) ? i + offset : i) % Cnt(antenna); }
    uint8_t offset;
    bool one_band;
#else
    static const uint8_t SEQUENCES = 1;
    tFhssSequence& of(uint8_t antenna) { return sequence[ANTENNA_1]; }
    uint8_t trail(uint8_t antenna, uint8_t i) { return i % Cnt(ANTENNA_1); }
#endif

    // the channel of a cycle, its place in the list
    uint8_t at(uint8_t a, uint32_t _cycle)
    {
        uint8_t place = _cycle % round_len;
        uint8_t cnt = Cnt(a);
        uint32_t round = (_cycle / round_len) * ((round_len + cnt - 1) / cnt) + place / cnt;
        return sequence[a].At(round, trail(a, place));
    }

    void update(void)
    {
        for (uint8_t a = 0; a < SEQUENCES; a++) curr_i[a] = at(a, cycle);
    }

    // with a radio per band each binds in its own
    uint8_t radio_bind_band(uint8_t antenna)
    {
#if defined DEVICE_HAS_DUAL_SX126x_SX128x
        if (antenna == ANTENNA_2) return SETUP_FREQUENCY_BAND_2P4_GHZ;
        if (bind_band == SETUP_FREQUENCY_BAND_2P4_GHZ) return SETUP_FREQUENCY_BAND_868_MHZ; // that radio is off then
#elif defined DEVICE_HAS_DUAL_SX126x_SX126x
        if (antenna == ANTENNA_2) return SETUP_FREQUENCY_BAND_433_MHZ;
#endif
        return bind_band;
    }

    tFhssSequence sequence[SEQUENCES];
    bool keyed;
    uint32_t cycle;
    uint8_t round_len; // cycles after which the places come again
    uint8_t curr_i[SEQUENCES];
    bool waiting;
    uint8_t wait_i;
    bool is_in_binding;
    uint8_t bind_band;
    uint8_t bind_scan_mask; // bit per band
    uint16_t bind_listen_cnt;
    uint16_t bind_listen_i;
};


//-------------------------------------------------------
// Registers
//-------------------------------------------------------
// kHz times 2^25 / 32 MHz and the like, exact in 32 bits: the ESP8266 and the M3 divide 64 in software

uint32_t sx126x_freq_reg(uint32_t khz) { return khz * 1048 + (khz * 72) / 125; } // 2^25 / 32 MHz
uint32_t sx127x_freq_reg(uint32_t khz) { return khz * 16 + (khz * 48) / 125; } // 2^19 / 32 MHz
uint32_t sx128x_freq_reg(uint32_t khz) { return khz * 5 + (khz * 67) / 1625; } // 2^18 / 52 MHz
uint32_t lr_freq_reg(uint32_t khz) { return khz * 1000; } // Hz

uint32_t radio_freq_reg(uint8_t antenna, uint32_t khz)
{
#if defined DEVICE_HAS_DUAL_SX126x_SX128x
    return (antenna == ANTENNA_2) ? sx128x_freq_reg(khz) : sx126x_freq_reg(khz);
#elif defined DEVICE_HAS_SX126x || defined DEVICE_HAS_DUAL_SX126x_SX126x
    return sx126x_freq_reg(khz);
#elif defined DEVICE_HAS_SX127x
    return sx127x_freq_reg(khz);
#elif defined DEVICE_HAS_SX128x
    return sx128x_freq_reg(khz);
#else // LR11xx, LR20xx
    return lr_freq_reg(khz);
#endif
}


#endif // FHSS_H
