//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Bind
//*******************************************************
#ifndef BIND_H
#define BIND_H
#pragma once


#include <stdint.h>
#include "common_conf.h"
#include "hal/device_conf.h"
#include "setup_types.h"
#include "bind_key.h"


extern volatile uint32_t millis32(void);
extern bool connected(void);
#ifdef DEVICE_IS_RECEIVER
extern void clock_reset(uint8_t antenna);
extern uint32_t device_random(void);
#endif

uint8_t radio_read_frame(uint8_t antenna, void* const data, uint8_t len_max);
void radio_send_frame(uint8_t antenna, void* const data, uint8_t len);
void radio_read_signal(uint8_t antenna);

extern tSetup Setup;
extern tGlobalConfig Config;
extern tStats stats;


//-------------------------------------------------------
// Bind Class
//-------------------------------------------------------

#define BIND_SIGNATURE_TX_STR     "TLRS\x01\x02\x03\x04"
#define BIND_SIGNATURE_RX_STR     "TLRS\x04\x03\x02\x01"
#define BIND_BUTTON_DEBOUNCE_MS   50
#define BIND_BUTTON_TMO_MS        4000


typedef enum {
    BIND_TASK_NONE = 0,
    BIND_TASK_CHANGED_TO_BIND,
    BIND_TASK_RX_STORE_PARAMS,
    BIND_TASK_TX_RESTART_CONTROLLER,
} BIND_TASK_ENUM;


class tBindBase
{
  public:
    void Init(void);
    bool IsInBind(void) { return is_in_binding; }
    void StartBind(uint8_t slot = BIND_SLOT_KEEP) { if (!is_in_binding) { binding_requested = true; bind_slot = (slot < Config.RxCount) ? slot : BIND_SLOT_KEEP; } }
    uint8_t bind_slot; // Tx: the slot the receiver binding now gets
    void StopBind(void) { if (is_in_binding) binding_stop_requested = true; }
    void ConfigForBind(void);
    void HopToNextBind(uint8_t band); // SETUP_FREQUENCY_BAND_ENUM
    void Tick_ms(void);
    void Do(void);
    uint8_t Task(void);

    void AutoBind(void); // only for receiver, call every ms
    uint32_t auto_bind_tmo_ms;

    bool is_in_binding; // is in sync with link loop
    bool binding_requested;
    bool binding_stop_requested;
    uint32_t button_tlast_ms;
    uint8_t task;
    bool is_connected;

    uint64_t TxSignature; // 8 bytes, signature of Tx module
    uint64_t RxSignature; // 8 bytes, signature of Rx module
#ifdef DEVICE_IS_TRANSMITTER
    const uint64_t* PeerSignature(void) { return &RxSignature; }
#else
    const uint64_t* PeerSignature(void) { return &TxSignature; }
#endif

    void handle_receive(uint8_t antenna, uint8_t rx_status);
    void do_transmit(uint8_t antenna);
    uint8_t do_receive(uint8_t antenna, bool do_clock_reset);
    void config_rf(void);

    bool is_pressed;
    int8_t pressed_cnt;

  private:
    void key_start(void);

    tBindKey key;
    bool key_done; // Rx: the link's key is here, or there is none
    bool key_turn; // Tx: the public half and the sealed key go by turns
#ifdef DEVICE_IS_RECEIVER
    #define BIND_KEY_STIR_FRAMES  8
    void key_stir(void);
    uint8_t stir_pool[32];
    uint8_t stirred;
#endif
    uint16_t next_7x_mask; // bit per band: its next turn is the 7x form of 19 Hz
};


void tBindBase::Init(void)
{
    is_in_binding = false;
    binding_requested = false;
    binding_stop_requested = false;
    bind_slot = BIND_SLOT_KEEP;
    task = BIND_TASK_NONE;
    is_connected = false;

    button_tlast_ms = millis32();
    is_pressed = false;
    pressed_cnt = 0;
    next_7x_mask = 0;

    memcpy(&TxSignature, BIND_SIGNATURE_TX_STR, 8);
    memcpy(&RxSignature, BIND_SIGNATURE_RX_STR, 8);

    // after the power up only: a restart of the controller (Mode = auto, a store) is none, and a link disarms it
    static bool powered_up = true;
    auto_bind_tmo_ms = (powered_up) ? 1000 * RX_BIND_MODE_AFTER_POWERUP_TIME_SEC : 0;
    powered_up = false;
}


// both ends: 19 Hz, which every chip has in one of its two forms, at 1 mW or the lowest power above it: the least of
// some boards goes no further than the table
void tBindBase::ConfigForBind(void)
{
    bool is_7x = (Config.Mode == MODE_19HZ_7X);
    configure_mode((is_7x) ? MODE_19HZ_7X : MODE_19HZ, Config.FrequencyBand);
    next_7x_mask = (is_7x) ? ~(1 << Config.FrequencyBand) : (1 << Config.FrequencyBand);
    Config.TransmitBoth = Config.IsDualBand; // one band: one radio sends, both are on the bind channel
    Config.RxCount = 1; // one receiver at a time, no link header, no reply slots, no lanes
    Config.RxSlot = 0;
    Config.LinkHeader = false;
    Config.Bonded = false;
    Config.ReplyNominal = false;
    Config.PowerIdxMax = 0;
    while (Config.PowerIdxMax + 1u < RFPOWER_LIST_NUM && rfpower_list[Config.PowerIdxMax].dbm < POWER_0_DBM) Config.PowerIdxMax++;
    Config.Sx.Power_dbm = Config.Sx2.Power_dbm = rfpower_list[Config.PowerIdxMax].dbm;

    // the bands may need them both, also one the link does not use
    sx.StartUp(&Config.Sx);
    sx2.StartUp(&Config.Sx2);

    key_start();
    config_rf();
}


void tBindBase::key_start(void)
{
    key_done = false;
    key_turn = false;
#ifdef DEVICE_IS_TRANSMITTER
    uint8_t random[32] = {};
    if (!HW_PRIVACY) return;
    for (uint8_t i = 0; i < 4; i++) {
        uint64_t r = setup_new_random();
        memcpy(random + 8 * i, &r, 8);
    }
    // several receivers have one key: that of the first bind stays for the others
    uint8_t* bind_key = Setup.bind_key[Config.ConfigId];
    if (Setup.Common[Config.ConfigId].RxCount == 0 || !crypto_key_there(bind_key, CRYPTO_BIND_KEY_LEN)) {
        for (uint8_t i = 0; i < CRYPTO_BIND_KEY_LEN; i += 8) {
            uint64_t r = setup_new_random();
            memcpy(bind_key + i, &r, 8);
        }
    }
    key.Start(random);
#else
    // not every receiver has true random numbers: the first frames of the bind stir what it has
    key.Forget();
    stirred = 0;
    memset(stir_pool, 0, sizeof(stir_pool));
    memcpy(stir_pool, Config.Uid, 12);
    key_stir();
#endif
}


#ifdef DEVICE_IS_RECEIVER
// nobody else knows to the clock's tick when a frame came in here
void tBindBase::key_stir(void)
{
    struct { uint8_t pool[32]; uint32_t noise[4]; } source;
    memcpy(source.pool, stir_pool, 32);
    source.noise[0] = device_random();
    source.noise[1] = micros16() | ((uint32_t)(uint8_t)stats.GetLastRssi() << 16) | ((uint32_t)(uint8_t)stats.GetLastSnr() << 24);
    source.noise[2] = millis32();
    source.noise[3] = device_random();
    crypto_blake2b(stir_pool, 32, (uint8_t*)&source, sizeof(source));
}
#endif


// receiver, on to the next of its bands. Where it runs both forms of 19 Hz they take turns on each: a Tx with an SX127x
// has only the 7x one
void tBindBase::HopToNextBind(uint8_t band)
{
    uint16_t modes = mode_mask_for_band(band, REGION_FREE);
    uint8_t mode = (modes & MODE_BIT(19HZ)) ? MODE_19HZ : MODE_19HZ_7X;
    if ((modes & MODE_BIT(19HZ)) && (modes & MODE_BIT(19HZ_7X))) {
        if (next_7x_mask & (1 << band)) mode = MODE_19HZ_7X;
        next_7x_mask ^= (1 << band);
    }
    configure_mode(mode, band);

#ifdef DEVICE_HAS_DUAL_SX126x_SX128x // a radio per band: the one of this band
    configure_diversity((band == SETUP_FREQUENCY_BAND_2P4_GHZ) ? DIVERSITY_ANTENNA2 : DIVERSITY_ANTENNA1);
#endif

    config_rf();
}


// the whole radio, not only its modulation: a chip for both sides of 1 GHz has an amplifier and a receiver path for each
void tBindBase::config_rf(void)
{
    configure_frame_len(FRAME_TX_RX_LEN, FRAME_TX_RX_LEN, true); // without a header, as every chip can: an SX127x binds with the others
    IF_SX(sx.Configure(&Config.Sx));
    IF_SX2(sx2.Configure(&Config.Sx2));
    sx.SetToIdle();
    sx2.SetToIdle();
}


// called each ms
void tBindBase::Tick_ms(void)
{
    // a not so efficient but simple debounce
    if (!is_pressed) {
        if (button_pressed()) { pressed_cnt++; } else { pressed_cnt = 0; }
        if (pressed_cnt >= BIND_BUTTON_DEBOUNCE_MS) is_pressed = true;
    } else {
        if (!button_pressed()) { pressed_cnt--; } else { pressed_cnt = BIND_BUTTON_DEBOUNCE_MS; }
        if (pressed_cnt <= 0) is_pressed = false;
    }
}


// called in each doPreTransmit or doPostReceive cycle
void tBindBase::Do(void)
{
    uint32_t tnow = millis32();

    if (is_pressed) {
        if (tnow - button_tlast_ms > BIND_BUTTON_TMO_MS) {
            binding_requested = true;
            bind_slot = BIND_SLOT_KEEP;
        }
    } else {
        button_tlast_ms = tnow;
    }

#ifdef DEVICE_IS_TRANSMITTER
    if (is_in_binding) {
        if (is_connected && !connected()) { // we just lost connection
            task = BIND_TASK_TX_RESTART_CONTROLLER;
        }
        is_connected = connected();

        if (binding_stop_requested) {
            task = BIND_TASK_TX_RESTART_CONTROLLER;
        }
    }
#endif

    if (!is_in_binding && binding_requested) {
        is_in_binding = true;
        task = BIND_TASK_CHANGED_TO_BIND;
    }
}


// called directly after bind.Do()
uint8_t tBindBase::Task(void)
{
    switch (task) {
    case BIND_TASK_TX_RESTART_CONTROLLER:
    case BIND_TASK_RX_STORE_PARAMS:
        // postpone until button is released, prevents jumping to RESTART while button is still pressed by user
        if (is_pressed) return BIND_TASK_NONE;
        break;
    }

    uint8_t ret = task;
    task = BIND_TASK_NONE;
    return ret;
}


void tBindBase::AutoBind(void) // only for receiver, call every ms
{
#if defined DEVICE_IS_RECEIVER && defined RX_BIND_MODE_AFTER_POWERUP
    if (!auto_bind_tmo_ms) return;

    auto_bind_tmo_ms--;

    if (auto_bind_tmo_ms == 0) {
        binding_requested = true;
    }
#endif
}


tTxBindFrame txBindFrame;
tRxBindFrame rxBindFrame;


#ifdef DEVICE_IS_TRANSMITTER

void tBindBase::handle_receive(uint8_t antenna, uint8_t rx_status)
{
    if (rx_status == RX_STATUS_INVALID) return;

    // do stuff

    if (HW_PRIVACY && rxBindFrame.key_kind == BIND_KEY_PUBLIC) key.Peer(rxBindFrame.key, true);
    Setup.Common[Config.ConfigId].PeerRadioCount = rxBindFrame.radio_count;
    Setup.Common[Config.ConfigId].PeerRadioBands = rxBindFrame.radio_bands;
    if (rxBindFrame.only_7x) Setup.Common[Config.ConfigId].Mode = MODE_19HZ_7X; // the one mode it has, where this Tx has it
}


void tBindBase::do_transmit(uint8_t antenna)
{
    memset((uint8_t*)&txBindFrame, 0, sizeof(txBindFrame));
    txBindFrame.bind_signature = TxSignature;

    txBindFrame.connected = connected();

    strbufstrcpy(txBindFrame.BindPhrase_6, Setup.Common[Config.ConfigId].BindPhrase, 6);
    txBindFrame.FrequencyBand = Setup.Common[Config.ConfigId].FrequencyBand;
    txBindFrame.Mode = Setup.Common[Config.ConfigId].Mode;
    txBindFrame.Ortho = Setup.Common[Config.ConfigId].Ortho;
    txBindFrame.Privacy = Setup.Common[Config.ConfigId].Privacy;
    txBindFrame.Region = Setup.Common[Config.ConfigId].Region;
    txBindFrame.DynPower = Setup.Common[Config.ConfigId].DynPower;

    txBindFrame.RadioScheme = Setup.Common[Config.ConfigId].RadioScheme;
    txBindFrame.RxCount = Setup.Common[Config.ConfigId].RxCount;
    txBindFrame.Band2 = Setup.Common[Config.ConfigId].Band2;
    txBindFrame.bind_slot = bind_slot;
    txBindFrame.CustomFreqKHz = Setup.Common[Config.ConfigId].CustomFreqKHz;
    txBindFrame.CustomSpanKHz = Setup.Common[Config.ConfigId].CustomSpanKHz;
    txBindFrame.CustomLbt = Setup.Common[Config.ConfigId].CustomLbt;
    txBindFrame.CustomPowerMaxDbm = Setup.Common[Config.ConfigId].CustomPowerMaxDbm;
    txBindFrame.radio_count = HW_RADIO_COUNT;
    txBindFrame.radio_bands = HW_RADIO_BANDS;
    if (HW_PRIVACY) {
        key_turn = !key_turn; // the public half goes on, the receiver may have started again
        if (key.Agreed() && key_turn) {
            txBindFrame.key_kind = BIND_KEY_SEALED;
            key.Seal(txBindFrame.key, Setup.bind_key[Config.ConfigId]);
        } else {
            txBindFrame.key_kind = BIND_KEY_PUBLIC;
            memcpy(txBindFrame.key, key.Public(), 32);
        }
    }

    txBindFrame.crc = fmav_crc_calculate((uint8_t*)&txBindFrame, FRAME_TX_RX_LEN - 2);
}


uint8_t tBindBase::do_receive(uint8_t antenna, bool do_clock_reset)
{
    radio_read_frame(antenna, &rxBindFrame, FRAME_TX_RX_LEN);

    bool ok = (rxBindFrame.bind_signature == RxSignature);
    if (ok) {
        uint16_t crc = fmav_crc_calculate((uint8_t*)&rxBindFrame, FRAME_TX_RX_LEN - 2);
        ok = (crc == rxBindFrame.crc);
    }

    radio_read_signal(antenna);

    if (ok) return RX_STATUS_VALID;

    return RX_STATUS_INVALID;
}

#endif
#ifdef DEVICE_IS_RECEIVER

void tBindBase::handle_receive(uint8_t antenna, uint8_t rx_status)
{
    if (rx_status == RX_STATUS_INVALID) return;

    strstrbufcpy(Setup.Common[0].BindPhrase, txBindFrame.BindPhrase_6, 6);
    Setup.Common[0].FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)txBindFrame.FrequencyBand;
    Setup.Common[0].Mode = txBindFrame.Mode;
    Setup.Common[0].Ortho = txBindFrame.Ortho;
    Setup.Common[0].Privacy = txBindFrame.Privacy;
    Setup.Common[0].Region = txBindFrame.Region;
    Setup.Common[0].DynPower = txBindFrame.DynPower;
    Setup.Common[0].RadioScheme = txBindFrame.RadioScheme;
    Setup.Common[0].RxCount = txBindFrame.RxCount;
    Setup.Common[0].Band2 = txBindFrame.Band2;
    if (txBindFrame.bind_slot < RX_SLOT_NUM) {
        Setup.Rx.Slot = txBindFrame.bind_slot;
    } else if (Setup.Rx.Slot > txBindFrame.RxCount) { // kept, but the Tx has no such slot: it would never answer
        Setup.Rx.Slot = 0;
    }
    Setup.Common[0].CustomFreqKHz = txBindFrame.CustomFreqKHz;
    Setup.Common[0].CustomSpanKHz = txBindFrame.CustomSpanKHz;
    Setup.Common[0].CustomLbt = txBindFrame.CustomLbt;
    Setup.Common[0].CustomPowerMaxDbm = txBindFrame.CustomPowerMaxDbm;
    Config.Region = txBindFrame.Region; // the replies already follow the Tx's region

    Setup.Common[0].PeerRadioCount = txBindFrame.radio_count;
    Setup.Common[0].PeerRadioBands = txBindFrame.radio_bands;

    switch (txBindFrame.key_kind) {
    case BIND_KEY_NONE:
        memset(Setup.bind_key[0], 0, CRYPTO_BIND_KEY_LEN);
        key_done = true;
        break;
    case BIND_KEY_PUBLIC:
        if (stirred < BIND_KEY_STIR_FRAMES) {
            key_stir();
            if (++stirred == BIND_KEY_STIR_FRAMES) key.Start(stir_pool);
            break;
        }
        key.Peer(txBindFrame.key, false);
        break;
    case BIND_KEY_SEALED: // for another receiver, or for the half this one had before it started again: it does not open
        if (key.Open(Setup.bind_key[0], txBindFrame.key)) key_done = true;
        break;
    }

    if (txBindFrame.connected && key_done) {
        task = BIND_TASK_RX_STORE_PARAMS;
    }
}


void tBindBase::do_transmit(uint8_t antenna)
{
    memset((uint8_t*)&rxBindFrame, 0, sizeof(rxBindFrame));
    rxBindFrame.bind_signature = RxSignature;

    rxBindFrame.connected = connected();

    rxBindFrame.firmware_version = VERSION;
    strbufstrcpy(rxBindFrame.device_name_20, DEVICE_NAME, 20);

    rxBindFrame.radio_count = HW_RADIO_COUNT;
    rxBindFrame.radio_bands = HW_RADIO_BANDS;
    rxBindFrame.only_7x = HW_ONLY_7X;
    if (key.Agreed()) {
        rxBindFrame.key_kind = BIND_KEY_PUBLIC;
        memcpy(rxBindFrame.key, key.Public(), 32);
    }

    rxBindFrame.crc = fmav_crc_calculate((uint8_t*)&rxBindFrame, FRAME_TX_RX_LEN - 2);
    radio_send_frame(antenna, &rxBindFrame, FRAME_TX_RX_LEN);
}


uint8_t tBindBase::do_receive(uint8_t antenna, bool do_clock_reset)
{
    radio_read_frame(antenna, &txBindFrame, FRAME_TX_RX_LEN);

    bool ok = (txBindFrame.bind_signature == TxSignature);
    if (ok) {
        uint16_t crc = fmav_crc_calculate((uint8_t*)&txBindFrame, FRAME_TX_RX_LEN - 2);
        ok = (crc == txBindFrame.crc);
    }

    if (ok && do_clock_reset) clock_reset(antenna);

    radio_read_signal(antenna);

    if (ok) return RX_STATUS_VALID;

    return RX_STATUS_INVALID;
}

#endif


#endif // BIND_H
