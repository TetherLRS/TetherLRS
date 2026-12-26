//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The receivers a Tx talks to: up to four, each with its answer slot in the cycle, its connection and its stats
//*******************************************************
// With one receiver only slot 0 is used. Bonded radios are one receiver with two lanes: lane B's answers land in slot 1,
// its connection is slot 0's.
#ifndef TX_SLOTS_H
#define TX_SLOTS_H
#pragma once


typedef struct {
    // this cycle
    uint8_t rx_status; // RX_STATUS_ENUM
    bool heard; // and it was this receiver's: its ack counts
    uint8_t antenna; // the antenna its frame was taken from
    int8_t rssi;
    int8_t snr;
    // what its last frame said
    uint8_t ack;
    uint8_t ack_b; // bonded radios, one frame on both: the ack for lane B
    bool single;
    bool blocked; // it has a payload that did not fit
    bool data; // it brought some
    bool hold; // its serial port is full
    uint8_t queued; // what it has to send, bytes
    uint8_t missed; // a bit per radio of its: nothing came on that channel this cycle
    int8_t received_rssi; // what it reports of the Tx's frames: Dyn Power serves the weakest
    uint8_t received_LQ_serial;
    uint64_t hello; // the random it wants to see in the next STARTUP
    bool asks; // for that STARTUP, which has not gone out yet
    // its connection
    uint8_t connect_state;
    uint16_t connect_tmo_cnt;
    uint8_t connect_sync_cnt;
    bool connected_once;
    bool key_fresh; // its receive key was drawn since it last asked for one
    bool setup_known; // it answered a setup request since it connected
    uint8_t key_tag; // it told there, crypto_key_tag()
    uint16_t bands; // and what it can take
    uint16_t modes;
    uint8_t regions;
    uint8_t radios; // 1 or 2
    char device_name[20+1];
    uint32_t firmware_version;
    tStatsLQ lq; // its valid frames
    tStatsLQ lq_serial; // its frames with fresh data: the downlink LQ it is told
} tRxSlot;

tRxSlot rxslot[RX_SLOT_NUM];
uint8_t rx_selected; // the slot the parameters, the setup data and the stats are of
uint8_t rx_wanted; // the one asked for: selected once what the last one is still to get has arrived


void slot_init(uint8_t slot)
{
    tRxSlot* rs = &rxslot[slot];
    memset((void*)rs, 0, sizeof(tRxSlot)); // RX_STATUS_NONE, ANTENNA_1, CONNECT_STATE_LISTEN
    rs->rssi = RSSI_INVALID;
    rs->snr = SNR_INVALID;
    rs->received_rssi = RSSI_INVALID;
    rs->received_LQ_serial = 100; // nothing reported yet
    rs->lq.Init(Config.frame_rate_hz);
    rs->lq_serial.Init(Config.frame_rate_hz);
}


bool slot_connected(uint8_t slot)
{
    if (Config.Bonded) slot = 0; // the lanes share the one receiver's connection
    return (slot < Config.RxCount && rxslot[slot].connect_state == CONNECT_STATE_CONNECTED);
}


bool connected(void) // to at least one receiver
{
    for (uint8_t s = 0; s < Config.RxCount; s++) if (slot_connected(s)) return true;
    return false;
}


uint8_t slots_connected(void) // a bit each
{
    uint8_t bits = 0;
    for (uint8_t s = 0; s < Config.RxCount; s++) if (slot_connected(s)) bits |= 1 << s;
    return bits;
}


// whether the receivers that are connected have the key this radio has: the same phrase is enough to link, but not with Privacy
bool key_shared(void)
{
    uint8_t tag = crypto_key_tag(Setup.bind_key[Config.ConfigId], Setup.LinkKey);
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (slot_connected(s) && rxslot[s].setup_known && (!tag || rxslot[s].key_tag != tag)) return false;
    }
    return true;
}


// what all of them can take
void receivers_can(uint16_t* const bands, uint16_t* const modes, uint16_t* const regions)
{
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (!slot_connected(s) || !rxslot[s].setup_known) continue;
        *bands &= rxslot[s].bands;
        *modes &= rxslot[s].modes;
        *regions &= rxslot[s].regions;
    }
}


// before the setup is stored: a smaller Rx Count can leave only receivers with one radio, and these hear one channel. Never
// up: radios that were flashed as a pair, without a bind, both work with one, and the receiver would not hear of it
void peer_radios_update(void)
{
    tCommonSetup* const common = &Setup.Common[Config.ConfigId];
    for (uint8_t s = 0; s <= common->RxCount; s++) {
        if (!slot_connected(s) || !rxslot[s].setup_known || rxslot[s].radios > 1) return;
    }
    common->PeerRadioCount = 1;
}


bool connected_and_rx_setup_available(void)
{
    return (rx_wanted == rx_selected && slot_connected(rx_selected) && SetupMetaData.rx_available);
}


// Data flows between the serial ports and the link. A silent receiver (Downlink off) is never heard: the data goes one
// way, with the serial setup of the receiver that was read and stored last. With several receivers it flows to whoever
// is there, the setup is for the parameters.
bool serial_link_up(void)
{
    if (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF) return true;
    if (Config.RxCount > 1) return connected();
    return connected_and_rx_setup_available();
}


// What comes in on the serial port without a link gets old and is dropped, so that nobody gets it once the link is back.
// When this end alone starts the link again it is away for a moment only, and it is kept
uint16_t link_change_ms;

bool serial_data_old(void) { return !serial_link_up() && !link_change_ms; }


// answers a cycle brings: one per receiver, or one per lane
uint8_t link_frames(void) { return (Config.Bonded) ? LINK_LANE_NUM : Config.RxCount; }


// for the CLI: what is known of a receiver
uint8_t tx_rx_selected(void) { return rx_selected; }

bool tx_rx_slot_info(uint8_t slot, char* const name_21, uint32_t* const version, uint8_t* const lq, int8_t* const rssi)
{
    if (slot >= Config.RxCount) return false;
    tRxSlot* rs = &rxslot[slot];
    strbufstrcpy(name_21, rs->device_name, 21);
    *version = rs->firmware_version;
    *lq = rs->lq.GetLQ();
    *rssi = rs->rssi;
    return slot_connected(slot);
}


#endif // TX_SLOTS_H
