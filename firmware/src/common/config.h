//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Config: what is in use, worked out from the setup
//*******************************************************
// setup_configure_config() reads the setup at a start of the controller, and then calls setup_configure_link(), which
// is also what a restart of the link alone does (Mode = auto's steps, a worn transmit key): it leaves the setup in RAM
// as it is, so changes not stored yet and the sessions on the serial ports survive it.
#ifndef CONFIG_H
#define CONFIG_H
#pragma once


#include "setup.h"
#include "modes.h"
#include "airtime.h"
#include "fhss.h"
#include "thirdparty/monocypher/src/monocypher.h"


//-------------------------------------------------------
// Mode, antennas: also called by bind
//-------------------------------------------------------

// where the driver has the mode's LoRa setting in its table
uint8_t lora_config_index(const tModeRadio* const r)
{
#if defined DEVICE_HAS_SX127x
    return SX127x_LORA_CONFIG_BW500_SF6_CR4_5; // the only one
#else
    if (r->sf < 5) return 0; // not LoRa, or a mode this radio has not
    switch (r->bw_khz) {
#if defined DEVICE_HAS_SX128x || defined DEVICE_HAS_DUAL_SX126x_SX128x
    case 800: return SX128x_LORA_CONFIG_BW800_SF5_CRLI4_5 + (r->sf - 5);
#elif defined DEVICE_HAS_LR11xx
    case 800: return LR11xx_LORA_CONFIG_BW800_SF5_CR4_5 + (r->sf - 5);
#elif defined DEVICE_HAS_LR20xx
    case 800: return LR20xx_LORA_CONFIG_BW800_SF5_CR4_5 + (r->sf - 5);
#endif
#if defined DEVICE_HAS_SX126x || defined DEVICE_HAS_RADIO_PER_BAND
    case 500: return SX126x_LORA_CONFIG_BW500_SF5_CR4_5 + (r->sf - 5);
    case 250: return SX126x_LORA_CONFIG_BW250_SF5_CR4_5;
    case 125: return SX126x_LORA_CONFIG_BW125_SF5_CR4_5;
#elif defined DEVICE_HAS_LR11xx
    case 500: return LR11xx_LORA_CONFIG_BW500_SF5_CR4_5 + (r->sf - 5);
    case 250: return LR11xx_LORA_CONFIG_BW250_SF5_CR4_5;
    case 125: return LR11xx_LORA_CONFIG_BW125_SF5_CR4_5;
#elif defined DEVICE_HAS_LR20xx
    case 500: return LR20xx_LORA_CONFIG_BW500_SF5_CR4_5 + (r->sf - 5);
    case 250: return LR20xx_LORA_CONFIG_BW250_SF5_CR4_5;
    case 125: return LR20xx_LORA_CONFIG_BW125_SF5_CR4_5;
#endif
    }
    return 0;
#endif
}


void configure_radio_mode(tSxGlobalConfig* const sx, uint8_t mode, SETUP_FREQUENCY_BAND_ENUM band)
{
    const tModeRadio* r = mode_radio(mode, band == SETUP_FREQUENCY_BAND_2P4_GHZ);
    sx->FrequencyBand = band;
    sx->is_lora = (r->sf != 0 || r->bw_khz == 0); // zeros: the link does not use this radio, it waits in LoRa
    sx->LoraConfigIndex = lora_config_index(r);
}


// the band of the 1st radio: a dual band's is the one below 1 GHz
SETUP_FREQUENCY_BAND_ENUM first_band(uint8_t band)
{
    if (band == SETUP_FREQUENCY_DUAL_BAND_915_MHZ_2P4_GHZ) return SETUP_FREQUENCY_BAND_915_MHZ_FCC;
    if (band == SETUP_FREQUENCY_DUAL_BAND_868_MHZ_2P4_GHZ) return SETUP_FREQUENCY_BAND_868_MHZ;
    return (SETUP_FREQUENCY_BAND_ENUM)band;
}


void configure_mode(uint8_t mode, uint8_t band)
{
    Config.Mode = mode;
    Config.frame_rate_ms = mode_table[mode].period_ms;
    Config.frame_rate_hz = mode_rate_hz(mode);

    SETUP_FREQUENCY_BAND_ENUM band1 = first_band(band);
    SETUP_FREQUENCY_BAND_ENUM band2 = band1;
#if defined DEVICE_HAS_DUAL_SX126x_SX128x // the one the link does not use stays in its own band
    if (band1 == SETUP_FREQUENCY_BAND_2P4_GHZ) band1 = SETUP_FREQUENCY_BAND_868_MHZ;
    band2 = SETUP_FREQUENCY_BAND_2P4_GHZ;
#elif defined DEVICE_HAS_DUAL_SX126x_SX126x
    band2 = SETUP_FREQUENCY_BAND_433_MHZ;
#endif
    configure_radio_mode(&Config.Sx, mode, band1);
    configure_radio_mode(&Config.Sx2, mode, band2);
}


void configure_diversity(uint8_t diversity)
{
#ifndef USE_SX2
    diversity = DIVERSITY_ANTENNA1;
#endif
    Config.Diversity = diversity;
    Config.ReceiveUseAntenna1 = (diversity != DIVERSITY_ANTENNA2);
    Config.ReceiveUseAntenna2 = (diversity != DIVERSITY_ANTENNA1);
    Config.TransmitUseAntenna1 = (diversity != DIVERSITY_ANTENNA2 && diversity != DIVERSITY_R_ENABLED_T_ANTENNA2);
    Config.TransmitUseAntenna2 = (diversity != DIVERSITY_ANTENNA1 && diversity != DIVERSITY_R_ENABLED_T_ANTENNA1);
}


//-------------------------------------------------------
// Region
//-------------------------------------------------------

// highest power the region allows; if the list has nothing that low, its lowest entry
uint8_t region_power_idx_max(uint8_t region, uint8_t band, uint8_t mode, int8_t custom_max_dbm)
{
    int8_t limit_dbm = INT8_MAX;
    if (region == REGION_CUSTOM) {
        limit_dbm = custom_max_dbm; // the plan's own cap
    } else if (region == REGION_EU) {
        limit_dbm = (band == SETUP_FREQUENCY_BAND_2P4_GHZ) ? 18 : // 100 mW e.i.r.p. with a 2 dBi antenna
                    (mode == MODE_LR) ? 27 : // 869.4-869.65 MHz: 500 mW e.r.p.
                    14; // 863-868.6 MHz: 25 mW e.r.p., with a dipole
    }

    uint8_t idx = 0;
    for (uint8_t i = 0; i < RFPOWER_LIST_NUM; i++) {
        if (rfpower_list[i].dbm <= limit_dbm) idx = i;
    }
    return idx;
}


uint8_t region_fhss_plan(uint8_t region, uint8_t band, uint8_t mode)
{
    if (region == REGION_CUSTOM) return FHSS_PLAN_CUSTOM;
    if (band != SETUP_FREQUENCY_BAND_868_MHZ) return FHSS_PLAN_DEFAULT;
    if (mode == MODE_LR) return FHSS_PLAN_869_LR;
    if (region != REGION_EU) return FHSS_PLAN_DEFAULT;
    return (mode == MODE_FSK_50HZ) ? FHSS_PLAN_868_EU_FSK : FHSS_PLAN_868_EU_LORA;
}


//-------------------------------------------------------
// Mode = auto
//-------------------------------------------------------

//-- Mode = auto: the mode in use lives here, not in the setup, so a change never wears the EEPROM

uint8_t mode_auto_current = MODE_AUTO; // MODE_AUTO: not chosen yet, the base
uint8_t mode_auto_pending = MODE_AUTO; // the mode the link is about to restart with, MODE_AUTO = none

//-- RF Band 2: the band in use lives here as well

uint8_t band_auto_current = SETUP_FREQUENCY_BAND_NUM; // none chosen yet: the meeting band
uint8_t band_auto_pending = SETUP_FREQUENCY_BAND_NUM;

// where Mode = auto starts and meets again: the lower of the two bands, which reaches further, at its base mode
uint8_t band_auto_meeting(void)
{
    if (Config.Band2 >= SETUP_FREQUENCY_BAND_NUM) return Config.Band1;
    return (band_mhz(Config.Band2) < band_mhz(Config.Band1)) ? Config.Band2 : Config.Band1;
}

uint8_t mode_auto_meeting(void)
{
    return mode_auto_base(mode_mask_for_band(band_auto_meeting(), Config.Region));
}

bool mode_auto_at_meeting(void)
{
    return (Config.FrequencyBand == band_auto_meeting() && Config.Mode == mode_auto_meeting());
}

void mode_auto_to_meeting(void)
{
    band_auto_current = band_auto_meeting();
    mode_auto_current = mode_auto_meeting();
}

// without a link the meeting point and the mode the link went in take turns: ends left in different modes meet at
// the base, and a link lost at range comes back in the mode that reached there, which the base may not
uint8_t mode_auto_lost_mode = MODE_AUTO; // MODE_AUTO: linked, no turns
uint8_t mode_auto_lost_band;

// a turn's length: at least MODE_AUTO_REVERT_FRAMES frames
uint8_t mode_auto_revert_s(void)
{
    uint32_t s = ((uint32_t)MODE_AUTO_REVERT_FRAMES * Config.frame_rate_ms + 999) / 1000;
    return (s > MODE_AUTO_REVERT_S) ? s : MODE_AUTO_REVERT_S;
}

// the turn is over: true when the link restarts in the other place
bool mode_auto_lost_next(void)
{
    if (mode_auto_lost_mode >= MODE_AUTO) { mode_auto_lost_mode = Config.Mode; mode_auto_lost_band = Config.FrequencyBand; }
    if (!mode_auto_at_meeting()) {
        mode_auto_to_meeting();
        return true;
    }
    if (mode_auto_lost_mode == Config.Mode && mode_auto_lost_band == Config.FrequencyBand) return false; // went at the base
    // back only to a mode that reaches further than the base: after a fade at a fast one the base keeps the turns
    int16_t lost_dbm = mode_sensitivity_dbm(mode_auto_lost_mode, mode_auto_lost_band) + band_offset_db(mode_auto_lost_band, Config.FrequencyBand);
    if (lost_dbm >= mode_sensitivity_dbm(Config.Mode, Config.FrequencyBand)) return false;
    mode_auto_current = mode_auto_lost_mode;
    band_auto_current = mode_auto_lost_band;
    return true;
}


//-------------------------------------------------------
// Link
//-------------------------------------------------------

int8_t link_sensitivity_dbm(void) { return mode_sensitivity_dbm(Config.Mode, Config.FrequencyBand); } // in dual band below 1 GHz


// a frame's time in the air, out of one radio; and out of the slower one where a dual band link has two
uint32_t radio_toa_us(uint8_t antenna, uint8_t len)
{
    uint8_t band = (antenna == ANTENNA_1) ? Config.Sx.FrequencyBand : Config.Sx2.FrequencyBand;
    return mode_toa_us(Config.Mode, band == SETUP_FREQUENCY_BAND_2P4_GHZ, len);
}

uint32_t link_toa_us(uint8_t len)
{
    if (!Config.IsDualBand) return mode_toa_us(Config.Mode, Config.FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ, len);
    uint32_t toa1_us = radio_toa_us(ANTENNA_1, len);
    uint32_t toa2_us = radio_toa_us(ANTENNA_2, len);
    return (toa1_us > toa2_us) ? toa1_us : toa2_us;
}


// how long the frames can get, after the mode and band; also called by bind, whose frames are all equally long
void configure_frame_len(uint8_t half, uint8_t cap, bool fixed)
{
    Config.FrameLenHalf = half;
    Config.FrameLenCap = cap;
    Config.FrameLenFixed = fixed;
    Config.Sx.FrameLenMax = Config.Sx2.FrameLenMax = cap;
    Config.Sx.FrameLenFixed = Config.Sx2.FrameLenFixed = fixed;
    Config.send_frame_tmo_ms = link_toa_us(cap) / 1000 + 4; // for a chip that hangs, no frame needs it
}


void configure_band_and_mode(void)
{
    uint8_t mode = Config.Mode;
    Config.FrequencyBand = Config.Band1;

    if (Config.ModeAuto) { // the band and the mode in use: the meeting point, until the link has picked others
        bool restart = false;
        if (Config.Band2 < SETUP_FREQUENCY_BAND_NUM) {
            if (band_auto_current != Config.Band1 && band_auto_current != Config.Band2) {
                band_auto_current = band_auto_meeting();
                restart = true;
            }
            Config.FrequencyBand = band_auto_current;
        }
        uint16_t modes = mode_mask_for_band(Config.FrequencyBand, Config.Region);
        if (restart || mode_auto_current >= MODE_AUTO || !(modes & (1 << mode_auto_current))) mode_auto_current = mode_auto_base(modes);
        mode = mode_auto_current;
    }

    Config.IsDualBand = (Config.FrequencyBand >= FREQUENCY_BAND_NUM);
#ifdef DEVICE_HAS_DUAL_SX126x_SX126x
    Config.IsDualBand = true; // 433 MHz goes along with either band
#endif
    configure_mode(mode, Config.FrequencyBand);
}


void configure_fhss(void)
{
    tFhssGlobalConfig* const c = &Config.Fhss;
    c->FrequencyBand = first_band(Config.FrequencyBand);
    c->Except = Config.FhssExcept2p4;
    c->Offset = 0;
    c->Plan = region_fhss_plan(Config.Region, c->FrequencyBand, Config.Mode);
    if (c->Plan == FHSS_PLAN_CUSTOM) {
        fhss_custom_plan_set(Config.CustomFreqKHz, Config.CustomSpanKHz, mode_radio(Config.Mode, c->FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ)->bw_khz);
    }
    c->Num = fhss_num(c->FrequencyBand, c->Plan, Config.Mode);

    Config.Fhss2 = Config.Fhss; // on one band the two are equal
    if (Config.IsDualBand) {
        Config.Fhss2.FrequencyBand = Config.Sx2.FrequencyBand;
        Config.Fhss2.Plan = FHSS_PLAN_DEFAULT; // the others are of the 1st radio's band
        Config.Fhss2.Num = fhss_num(Config.Fhss2.FrequencyBand, Config.Fhss2.Plan, Config.Mode);
    }
}


// what two radios do: a band each, a frame each (bonded: twice the data while both channels are good, one frame on both
// when one is poor), the same frame on two channels (dual redundant), or one frame and the better antenna
void configure_radio_scheme(void)
{
    Config.RadioScheme = RADIO_SCHEME_SINGLE;
    // in the EU on 868 MHz the modes there fill the on-time limits with one radio sending (FSK 1.8 % per channel of
    // PSA's 2.7 %, LR 9.4 % of 10 %): a second one would have frames held back every cycle, so one sends
    bool eu_868 = (Config.Region == REGION_EU && Config.FrequencyBand == SETUP_FREQUENCY_BAND_868_MHZ);
    if (Config.IsDualBand) {
        Config.RadioScheme = RADIO_SCHEME_DUAL_BAND;
    } else if (Config.RadioSchemeSet != RADIO_SCHEME_SINGLE && Config.Fhss.Num >= 2 && !eu_868) {
        // auto is bonded; with one receiver only, the lanes and the reply slots both need the link header's bits
        bool bonded = (Config.RadioSchemeSet != RADIO_SCHEME_DUAL_REDUNDANT) && (Config.RxCount == 1);
        Config.RadioScheme = (bonded) ? RADIO_SCHEME_DUAL_BONDED : RADIO_SCHEME_DUAL_REDUNDANT;
        Config.Fhss2.Offset = 1; // trails by half the hops in use: never the same frequency in the same slot
        Config.ReceiveUseAntenna1 = Config.ReceiveUseAntenna2 = true; // both radios, whatever Diversity says
        Config.TransmitUseAntenna1 = Config.TransmitUseAntenna2 = true;
    }
    Config.Bonded = (Config.RadioScheme == RADIO_SCHEME_DUAL_BONDED);
    Config.TransmitBoth = (Config.RadioScheme != RADIO_SCHEME_SINGLE);
}


// frame lengths and slots: one receiver and one frame at a time share the cycle as they need it, see share.h
void configure_cycle(void)
{
    Config.LinkHeader = (Config.RxCount > 1) || Config.Bonded;
    Config.ReplyNominal = (Config.RxCount > 1) || Config.Bonded || Config.IsDualBand;
    // in the EU below 1 GHz the on-time limits are full with half frames
    bool eu_sub_ghz = (Config.Region == REGION_EU && Config.FrequencyBand != SETUP_FREQUENCY_BAND_2P4_GHZ);
    bool fixed = (Config.Mode == MODE_19HZ_7X); // LoRa SF6 as the SX127x has it
    bool flrc = (Config.Mode == MODE_FLRC_111HZ);
    uint8_t half = (flrc) ? FRAME_TX_RX_LEN_FLRC : FRAME_TX_RX_LEN;
    uint8_t cap = (flrc) ? FRAME_LEN_MAX_FLRC : FRAME_LEN_MAX;
    if (Config.ReplyNominal || eu_sub_ghz || fixed) cap = half;
    configure_frame_len(half, cap, fixed);

    // the cycle grows by one slot for each receiver beyond the first
    uint32_t toa_half_us = link_toa_us(half);
    Config.SlotPeriod_ms = (toa_half_us + RX_SLOT_GUARD_US + 999) / 1000;
    Config.FirstReplyEnd_ms = (1000 + toa_half_us + 1000 + toa_half_us + 999) / 1000; // the Tx sends 0.75 ms after its tick, the Rx answers 1 ms after the frame
    if (Config.RxCount > 1) {
        Config.frame_rate_ms += (Config.RxCount - 1) * Config.SlotPeriod_ms;
        Config.frame_rate_hz = (1000 + Config.frame_rate_ms / 2) / Config.frame_rate_ms;
        if (Config.frame_rate_hz < 1) Config.frame_rate_hz = 1;
    }
}


void configure_connect(void)
{
    uint16_t tmo_ms = CONNECT_TMO_MS;
    if (tmo_ms < 5 * Config.frame_rate_ms) tmo_ms = 5 * Config.frame_rate_ms; // LR needs a few frames
    Config.connect_tmo_systicks = SYSTICK_DELAY_MS(tmo_ms);

    // a listening receiver stays on a channel for one and a half rounds of the Tx
    uint8_t num = (Config.Fhss.Num > Config.Fhss2.Num) ? Config.Fhss.Num : Config.Fhss2.Num;
    Config.connect_listen_hop_cnt = (num * 3) / 2;
    Config.connect_sync_cnt_max = (num / 2 > CONNECT_SYNC_CNT) ? num / 2 : CONNECT_SYNC_CNT;
}


void setup_configure_link(void)
{
    configure_diversity(Config.Diversity);
    configure_band_and_mode();

    // the region's cap is the band's and the mode's
    Config.PowerIdxMax = region_power_idx_max(Config.Region, Config.FrequencyBand, Config.Mode, Config.CustomPowerMaxDbm);
    uint8_t power_idx = (Config.PowerIdx < Config.PowerIdxMax) ? Config.PowerIdx : Config.PowerIdxMax;
    Config.Sx.Power_dbm = Config.Sx2.Power_dbm = rfpower_list[power_idx].dbm;

    configure_fhss();
    configure_radio_scheme();
    configure_cycle();
    configure_connect();
}


//-------------------------------------------------------
// From the setup
//-------------------------------------------------------

uint32_t baudrate_of(uint8_t setting) { return 57600UL << setting; } // SERIAL_BAUDRATE_ENUM: 57600, 115200, 230400


// links which cannot work together must not hear each other: their frames start differently
void configure_sync_words(const tCommonSetup* const common)
{
    uint32_t bind_dblword = u32_from_bindphrase((char*)common->BindPhrase);
    uint16_t sync_word = fmav_crc_calculate((uint8_t*)&bind_dblword, 4); // condensed into 16 bits
    sync_word += 0x1111 * common->Ortho;
    sync_word += 0x1212 * common->Privacy;
    if (common->FrequencyBand == SETUP_FREQUENCY_DUAL_BAND_915_MHZ_2P4_GHZ) sync_word += 0x5AA5;
    if (common->FrequencyBand == SETUP_FREQUENCY_DUAL_BAND_868_MHZ_2P4_GHZ) sync_word += 0xA55A;
    if (common->Region == REGION_EU) sync_word += 0x3C3C;

    Config.FrameSyncWord = sync_word;
    Config.Sx.FskSyncWord = Config.Sx2.FskSyncWord = sync_word;
    Config.Sx.FlrcSyncWord = Config.Sx2.FlrcSyncWord = bind_dblword + 0x11111111 * common->Ortho;
}


void setup_configure_config(uint8_t config_id)
{
    const tCommonSetup* const common = &Setup.Common[config_id];

    configure_sync_words(common);

    //-- what the link starts from: the bands and the mode set, setup_configure_link() tells the ones in use

    Config.Band1 = common->FrequencyBand;
    Config.Band2 = (common->Band2) ? common->Band2 - 1 : SETUP_FREQUENCY_BAND_NUM;
    Config.Region = common->Region;
    Config.Mode = common->Mode;
    Config.ModeAuto = (common->Mode == MODE_AUTO);
    Config.RxCount = common->RxCount + 1;
    Config.CustomLbt = common->CustomLbt;
    Config.CustomPowerMaxDbm = common->CustomPowerMaxDbm;
    Config.CustomFreqKHz = common->CustomFreqKHz;
    Config.CustomSpanKHz = common->CustomSpanKHz;

    // from what both ends have; the peer's radios came with the bind
    bool pair_two_radios = (HW_RADIO_COUNT == 2 && common->PeerRadioCount == 2);
    Config.RadioSchemeSet = (pair_two_radios) ? common->RadioScheme : RADIO_SCHEME_SINGLE;

    Config.Fhss.Seed = Config.FrameSyncWord; // spreads better over the narrow bands than the phrase itself
    Config.Fhss.Ortho = common->Ortho;
    Config.Fhss.BindScan_mask = SetupMetaData.FrequencyBand_allowed_mask & ((1 << FREQUENCY_BAND_NUM) - 1);
    Config.FhssExcept2p4 = except_from_bindphrase((char*)common->BindPhrase);

    //-- this end's own

#ifdef DEVICE_IS_TRANSMITTER
    const tTxSetup* const own = &Setup.Tx[config_id];
    Config.RxSlot = 0;
#else
    const tRxSetup* const own = &Setup.Rx;
    Config.RxSlot = own->Slot;
#endif
    Config.Diversity = own->Diversity;
    Config.PowerIdx = own->Power;
    Config.SerialBaudrate = baudrate_of(own->SerialBaudrate);
    Config.SerialBaudrate2 = baudrate_of(own->SerialBaudrate2);

    setup_configure_link();
}


//-------------------------------------------------------
// Crypto
//-------------------------------------------------------

// a fresh 64-bit random, UINT64_MAX when the Tx has no true random source: with Privacy > 0 it then must not connect
uint64_t setup_new_random(void)
{
uint64_t random = UINT64_MAX;

#if defined DEVICE_IS_TRANSMITTER && \
    (defined STM32G4 || defined STM32WL || defined ESP32) // trng is available, note, must match Privacy_allowed_mask
    // the TRNG gives a seed once and BLAKE2b(seed, counter) the randoms: the ESP32 harvests only a small pool at
    // power up, and every connect of a receiver slot draws one. No seed (no TRNG): UINT64_MAX, as before
    static uint8_t drbg[32 + 8]; // seed, counter
    static bool seeded = false;
    if (!seeded) {
        seeded = true;
        for (uint8_t i = 0; i < 8; i++) {
            uint32_t r = UINT32_MAX;
            for (uint8_t k = 0; k < 4 && r == UINT32_MAX; k++) r = trng_get32(); // it can return UINT32_MAX
            if (r == UINT32_MAX) seeded = false;
            memcpy(&drbg[4 * i], &r, 4);
        }
        if (!seeded) memset(drbg, 0, sizeof(drbg)); // and it is tried again at the next draw
    }
    for (uint8_t i = 0; seeded && i < 4 && random == UINT64_MAX; i++) {
        uint64_t counter;
        memcpy(&counter, &drbg[32], 8);
        counter++;
        memcpy(&drbg[32], &counter, 8);
        crypto_blake2b((uint8_t*)&random, 8, drbg, sizeof(drbg));
    }
#endif
    return random;
}


void setup_configure_config_crypto(void)
{
    memset(Config.Uid, 0xFF, 12);
    mcu_uid(Config.Uid);

    Config.BindRandom = setup_new_random();
    Config.SessionRandom = setup_new_random();
    Config.StartupRandom = setup_new_random();
}


//-------------------------------------------------------
// Init
//-------------------------------------------------------

void setup_init(void)
{
    if (setup_load()) setup_store();
    Config.ConfigId = Setup._ConfigId;

    if (safe_start_active()) setup_default_serial_side(Config.ConfigId);

    setup_configure_metadata();
    setup_sanitize_config(Config.ConfigId);
    setup_configure_config(Config.ConfigId);
    setup_configure_config_crypto();
}


#endif // CONFIG_H
