//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Bind: a receiver gets the ground radio's settings and the key of their link
//*******************************************************
// Both go to the bind channel in Long at the lowest power, and send each other the same frame again and again: the Tx
// its settings and what is needed for the key (bind_key.h), the receiver what it is. Once the receiver has all of it,
// it says so in its next answers, stores and starts over; the Tx does when it hears that.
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
void radio_read_signal(uint8_t antenna);

extern tSetup Setup;
extern tGlobalConfig Config;
extern tStats stats;


#define BIND_BUTTON_MS           4000 // it is held that long
#define BIND_BUTTON_DEBOUNCE_MS  50
#define BIND_DONE_CYCLES         6 // the receiver says so often that it has everything
#define BIND_KEY_STIR_FRAMES     8
#define BIND_UNANSWERED          8 // frames in a row: the receiver is gone. In the EU below 1 GHz one goes out every 0.85 s, and the link ends before

#ifdef DEVICE_IS_TRANSMITTER
typedef tTxBindFrame tBindFrame;
typedef tRxBindFrame tBindPeerFrame;
#define BIND_SIGNATURE           BIND_SIGNATURE_TX
#define BIND_PEER_SIGNATURE      BIND_SIGNATURE_RX
#else
typedef tRxBindFrame tBindFrame;
typedef tTxBindFrame tBindPeerFrame;
#define BIND_SIGNATURE           BIND_SIGNATURE_RX
#define BIND_PEER_SIGNATURE      BIND_SIGNATURE_TX
#endif


typedef enum : uint8_t {
    BIND_TASK_NONE = 0,
    BIND_TASK_START, // the loop goes to the bind channel, with ConfigForBind()
    BIND_TASK_END, // the settings are to be stored, and the radio starts over
} BIND_TASK_ENUM;


class tBind
{
  public:
    void Init(void);

    void Start(uint8_t slot = BIND_SLOT_KEEP); // Tx: the slot this receiver gets
    void Stop(void) { wanted = false; ended = in_bind; }
    bool IsInBind(void) const { return in_bind; } // the loop is on the bind channel

    void Tick_ms(void); // the button
    uint8_t Do(void); // each cycle; what the loop has to do: BIND_TASK_ENUM

    void ConfigForBind(void);
    void HopToNextBind(uint8_t band); // receiver, SETUP_FREQUENCY_BAND_ENUM

    static bool IsPeerFrame(const uint8_t* const head) { return !memcmp(head, BIND_PEER_SIGNATURE, BIND_SIGNATURE_LEN); }
    void MakeFrame(void);
    tBindFrame* Frame(void) { return &frame; }
#ifdef DEVICE_IS_TRANSMITTER
    void Sent(void); // it went out: not each one may
    void Linked(void); // a receiver did
#endif
    uint8_t ReadFrame(uint8_t antenna, bool sets_clock); // RX_STATUS_ENUM

#if defined DEVICE_IS_RECEIVER && defined RX_BIND_MODE_AFTER_POWERUP
    uint32_t auto_ms; // left until it binds by itself; 0: it does not, a link ends it
#endif

  private:
    void key_start(void);
    void config_radios(void);
    void frame_taken(void);
    void take_band(tCommonSetup* const common, uint8_t rx_bands);

    bool in_bind;
    bool wanted;
    bool ended;
    uint16_t pressed_ms;
    uint8_t released_ms;

    tBindFrame frame; // goes out
    tBindPeerFrame peer;

    tBindKey key;
#ifdef DEVICE_IS_TRANSMITTER
    void take_modes(uint16_t modes);
    uint8_t slot;
    uint8_t linked_config; // that a receiver linked with since the power came, plus one: a store starts the rest over
    bool others; // receivers were there, which stay in the mode they have
    bool modes_known; // the receiver told its
    bool key_turn; // the public half and the sealed key go by turns
    bool all_sent; // the receiver may have it all: when it answers no more, that is the end of the bind
    uint8_t unanswered; // frames since its last one
    uint8_t link_key[CRYPTO_BIND_KEY_LEN]; // the settings get it at the end: until then the receiver they know keeps its link
#else
    void key_stir(void);
    uint16_t modes; // it can run with the Tx's settings
    uint8_t stir_pool[32];
    uint8_t stirred;
    bool key_done; // the link's key is here, or there is none
    uint8_t done_cycles; // 0: something is missing
    uint16_t next_7x_mask; // bit per band: its next turn is Long 7x
#endif
};


void tBind::Init(void)
{
    in_bind = ended = false; // wanted: also after the start that a store makes
    pressed_ms = 0;
    released_ms = 0;
#if defined DEVICE_IS_RECEIVER && defined RX_BIND_MODE_AFTER_POWERUP
    static bool powered_up = true; // no other start: Mode = auto and a store make some
    auto_ms = (powered_up) ? 1000 * RX_BIND_MODE_AFTER_POWERUP_TIME_SEC : 0;
    powered_up = false;
#endif
}


void tBind::Start(uint8_t _slot)
{
    if (in_bind) return;
    wanted = true;
#ifdef DEVICE_IS_TRANSMITTER
    slot = (_slot < Config.RxCount) ? _slot : BIND_SLOT_KEEP;
#endif
}


void tBind::Tick_ms(void)
{
    if (button_pressed()) {
        released_ms = 0;
        if (pressed_ms < UINT16_MAX) pressed_ms++;
        if (pressed_ms == BIND_BUTTON_MS) Start();
    } else if (released_ms < BIND_BUTTON_DEBOUNCE_MS) {
        released_ms++;
    } else {
        pressed_ms = 0;
    }
#if defined DEVICE_IS_RECEIVER && defined RX_BIND_MODE_AFTER_POWERUP
    if (auto_ms && --auto_ms == 0) Start();
#endif
}


uint8_t tBind::Do(void)
{
    if (!in_bind) {
        if (!wanted) return BIND_TASK_NONE;
        wanted = false;
        in_bind = true;
#ifdef DEVICE_IS_TRANSMITTER
        others = (Config.RxCount > 1 && linked_config == Config.ConfigId + 1); // also when they are not heard just now
        if (others) setup_reload(); // what is not stored would not get to them
#endif
        return BIND_TASK_START;
    }

#ifdef DEVICE_IS_TRANSMITTER
    if (all_sent && !connected() && unanswered >= BIND_UNANSWERED) ended = true; // its last answers got lost
#else
    if (done_cycles && ++done_cycles > BIND_DONE_CYCLES) ended = true;
#endif
    if (!ended || pressed_ms > BIND_BUTTON_DEBOUNCE_MS) return BIND_TASK_NONE; // a button held at the start means something else
    ended = false;
#ifdef DEVICE_IS_TRANSMITTER
    if (HW_PRIVACY && all_sent) memcpy(Setup.bind_key[Config.ConfigId], link_key, CRYPTO_BIND_KEY_LEN);
#endif
    return BIND_TASK_END;
}


//-------------------------------------------------------
// The radios
//-------------------------------------------------------

// both ends: Long, which every chip has in one of its two forms, at 1 mW or the lowest power above it: the least of
// some boards goes no further than the table
void tBind::ConfigForBind(void)
{
    bool is_7x = (Config.Mode == MODE_LONG_7X);
    configure_mode((is_7x) ? MODE_LONG_7X : MODE_LONG, Config.FrequencyBand);
    Config.TransmitBoth = Config.IsDualBand; // one band: one radio sends, both are on the bind channel
    Config.RxCount = 1; // one receiver at a time, no link header, no reply slots, no lanes
    Config.RxSlot = 0;
    Config.LinkHeader = false;
    Config.Net = false;
    Config.Bonded = Config.Lanes = false;
    Config.ReplyNominal = false;
    Config.PowerIdxMax = 0;
    while (Config.PowerIdxMax + 1u < RFPOWER_LIST_NUM && rfpower_list[Config.PowerIdxMax].dbm < POWER_0_DBM) Config.PowerIdxMax++;
    Config.Sx.Power_dbm = Config.Sx2.Power_dbm = rfpower_list[Config.PowerIdxMax].dbm;

    // the bands may need them both, also one the link does not use
    sx.StartUp(&Config.Sx);
    sx2.StartUp(&Config.Sx2);

#ifdef DEVICE_IS_TRANSMITTER
    key_turn = false;
    all_sent = false;
    unanswered = 0;
    modes_known = false;
#else
    done_cycles = 0;
    modes = 0;
    next_7x_mask = (is_7x) ? ~(1 << Config.FrequencyBand) : (1 << Config.FrequencyBand);
#endif
    key_start();
    config_radios();
}


#ifdef DEVICE_IS_RECEIVER
// on to the next of its bands. Where it runs both forms of Long they take turns on each: a Tx with an SX127x has only
// the 7x one
void tBind::HopToNextBind(uint8_t band)
{
    uint16_t modes = mode_mask_for_band(band, REGION_FREE);
    uint8_t mode = (modes & MODE_BIT(LONG)) ? MODE_LONG : MODE_LONG_7X;
    if ((modes & MODE_BIT(LONG)) && (modes & MODE_BIT(LONG_7X))) {
        if (next_7x_mask & (1 << band)) mode = MODE_LONG_7X;
        next_7x_mask ^= (1 << band);
    }
    configure_mode(mode, band);
#ifndef DEVICE_HAS_DUAL_SX126x_SX126x
    Config.TransmitBoth = false; // both are on this one now
#endif

#ifdef DEVICE_HAS_DUAL_SX126x_SX128x // a radio per band: the one of this band
    configure_diversity((band == SETUP_FREQUENCY_BAND_2P4_GHZ) ? DIVERSITY_ANTENNA2 : DIVERSITY_ANTENNA1);
#endif

    config_radios();
}
#endif


// the whole radio, not only its modulation: a chip for both sides of 1 GHz has an amplifier and a receiver path for each
void tBind::config_radios(void)
{
    configure_frame_len(FRAME_TX_RX_LEN, FRAME_TX_RX_LEN, true); // without a header, as every chip can: an SX127x binds with the others
    IF_SX(sx.Configure(&Config.Sx));
    IF_SX2(sx2.Configure(&Config.Sx2));
    sx.SetToIdle();
    sx2.SetToIdle();
}


//-------------------------------------------------------
// Frames
//-------------------------------------------------------

uint8_t tBind::ReadFrame(uint8_t antenna, bool sets_clock)
{
    radio_read_frame(antenna, &peer, FRAME_TX_RX_LEN);
    bool valid = IsPeerFrame(peer.signature) && fmav_crc_calculate((uint8_t*)&peer, FRAME_TX_RX_LEN - 2) == peer.crc;
#ifdef DEVICE_IS_RECEIVER
    if (valid && sets_clock) clock_reset(antenna);
#endif
    radio_read_signal(antenna);
    if (!valid) return RX_STATUS_INVALID;
    frame_taken();
    return RX_STATUS_VALID;
}


// a dual band Tx and a receiver with one of its bands: both ends go to that one
void tBind::take_band(tCommonSetup* const common, uint8_t rx_bands)
{
    uint8_t band = band_with(common->FrequencyBand, rx_bands);
    if (band == common->FrequencyBand) return;
    common->FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)band;
    if (common->Mode < MODE_AUTO && !(mode_mask_for_setup(common) & (1 << common->Mode))) common->Mode = mode_same_name(common->Mode);
}


#ifdef DEVICE_IS_TRANSMITTER

void tBind::key_start(void)
{
    if (!HW_PRIVACY) return;
    uint8_t random[32];
    for (uint8_t i = 0; i < 32; i += 8) {
        uint64_t r = setup_new_random();
        memcpy(random + i, &r, 8);
    }
    // several receivers have one key: that of the first bind stays for the others
    memcpy(link_key, Setup.bind_key[Config.ConfigId], CRYPTO_BIND_KEY_LEN);
    if (Setup.Common[Config.ConfigId].RxCount == 0 || !crypto_key_there(link_key, CRYPTO_BIND_KEY_LEN)) {
        for (uint8_t i = 0; i < CRYPTO_BIND_KEY_LEN; i += 8) {
            uint64_t r = setup_new_random();
            memcpy(link_key + i, &r, 8);
        }
    }
    key.Start(random);
}


void tBind::MakeFrame(void)
{
    frame = {};
    memcpy(frame.signature, BIND_SIGNATURE, BIND_SIGNATURE_LEN);
    frame.connected = modes_known; // not connected(): in the EU below 1 GHz that comes and goes with every frame
    frame.common = Setup.Common[Config.ConfigId];
    frame.common.PeerRadioCount = HW_RADIO_COUNT; // of this end: the receiver's peer
    frame.common.PeerRadioBands = HW_RADIO_BANDS | HW_BANDS;
    frame.slot = slot;
    frame.one_way_count = Setup.OneWayCount;
    if (HW_PRIVACY) {
        if (key.Agreed() && key_turn) { // the public half goes on, the receiver may have started again
            frame.key_kind = BIND_KEY_SEALED;
            key.Seal(frame.key, link_key);
        } else {
            frame.key_kind = BIND_KEY_PUBLIC;
            memcpy(frame.key, key.Public(), 32);
        }
    }
    frame.crc = fmav_crc_calculate((uint8_t*)&frame, FRAME_TX_RX_LEN - 2);
}


void tBind::Linked(void)
{
    if (!in_bind) linked_config = Config.ConfigId + 1;
}


void tBind::Sent(void)
{
    if (frame.connected && frame.key_kind != BIND_KEY_PUBLIC) all_sent = true;
    if (unanswered < UINT8_MAX) unanswered++;
    key_turn = !key_turn;
}


// a receiver that does not have the mode: the next slower one that both have, or there would be no link after the bind
void tBind::take_modes(uint16_t modes)
{
    if (!modes) return;
    modes_known = true;
    tCommonSetup* const common = &Setup.Common[Config.ConfigId];
    modes &= mode_mask_for_setup(common);
    if (modes && !others) common->Mode = mode_nearest(common->Mode, modes);
}


void tBind::frame_taken(void)
{
    tCommonSetup* const common = &Setup.Common[Config.ConfigId];
    unanswered = 0;
    if (HW_PRIVACY && peer.key_kind == BIND_KEY_PUBLIC) key.Peer(peer.key, true);
    // one receiver with two radios among them listens on two channels: then this end sends on both
    if (!others || peer.radio_count > common->PeerRadioCount) common->PeerRadioCount = peer.radio_count;
    common->PeerRadioBands = peer.radio_bands;
    if (!others) take_band(common, peer.radio_bands);
    take_modes(peer.modes);
    all_sent = peer.done; // else it has not got all of it yet
    if (peer.done) ended = true;
}

#endif
#ifdef DEVICE_IS_RECEIVER

// not every receiver has true random numbers: the first frames of the bind stir what it has
void tBind::key_start(void)
{
    key.Forget();
    key_done = false;
    stirred = 0;
    memset(stir_pool, 0, sizeof(stir_pool));
    memcpy(stir_pool, Config.Uid, 12);
    key_stir();
}


// nobody else knows to the clock's tick when a frame came in here
void tBind::key_stir(void)
{
    struct { uint8_t pool[32]; uint32_t noise[4]; } source;
    memcpy(source.pool, stir_pool, 32);
    source.noise[0] = device_random();
    source.noise[1] = micros16() | ((uint32_t)(uint8_t)stats.GetLastRssi() << 16) | ((uint32_t)(uint8_t)stats.GetLastSnr() << 24);
    source.noise[2] = millis32();
    source.noise[3] = device_random();
    crypto_blake2b(stir_pool, 32, (uint8_t*)&source, sizeof(source));
}


void tBind::MakeFrame(void)
{
    frame = {};
    memcpy(frame.signature, BIND_SIGNATURE, BIND_SIGNATURE_LEN);
    frame.connected = connected();
    frame.done = (done_cycles > 0);
    frame.radio_count = HW_RADIO_COUNT;
    frame.radio_bands = HW_RADIO_BANDS | HW_BANDS;
    frame.modes = modes;
    if (key.Agreed()) {
        frame.key_kind = BIND_KEY_PUBLIC;
        memcpy(frame.key, key.Public(), 32);
    }
    frame.crc = fmav_crc_calculate((uint8_t*)&frame, FRAME_TX_RX_LEN - 2);
}


void tBind::frame_taken(void)
{
    Setup.Common[0] = peer.common;
    Setup.Common[0].BindPhrase[6] = '\0';
    take_band(&Setup.Common[0], HW_BANDS);
    modes = mode_mask_for_setup(&Setup.Common[0]);
    if (peer.slot < RX_SLOT_NUM) {
        Setup.Rx.Slot = peer.slot;
    } else if (Setup.Rx.Slot > peer.common.RxCount) { // kept, but the Tx has no such slot: it would never answer
        Setup.Rx.Slot = 0;
    }
    Setup.OneWayCount = peer.one_way_count; // it may be another Tx's
    Config.Region = peer.common.Region; // the replies already follow the Tx's region

    switch (peer.key_kind) {
    case BIND_KEY_NONE:
        memset(Setup.bind_key[0], 0, CRYPTO_BIND_KEY_LEN);
        key_done = true;
        break;
    case BIND_KEY_PUBLIC:
        if (stirred < BIND_KEY_STIR_FRAMES) {
            key_stir();
            if (++stirred == BIND_KEY_STIR_FRAMES) key.Start(stir_pool);
        } else {
            key.Peer(peer.key, false);
        }
        break;
    case BIND_KEY_SEALED: // for another receiver, or for the half this one had before it started again: it does not open
        if (key.Open(Setup.bind_key[0], peer.key)) key_done = true;
        break;
    }

    if (peer.connected && key_done && !done_cycles) done_cycles = 1;
}

#endif


#endif // BIND_H
