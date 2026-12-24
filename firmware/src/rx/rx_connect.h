//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The receiver's cycle: what the Tx's frame, or its absence, does to the link
//*******************************************************
// LISTEN     on a frequency for some cycles, then on the next one, until a frame of the Tx comes
// SYNC       in step with the Tx: hops and answers, and counts its frames; with enough of them and the session's keys
// CONNECTED  the data flows, until nothing came for CONNECT_TMO_MS
#ifndef RX_CONNECT_H
#define RX_CONNECT_H
#pragma once


uint8_t connect_state;
uint16_t connect_tmo_cnt; // counts down in sys ticks
uint8_t connect_sync_cnt;
uint8_t connect_bands_seen; // dual band: a bit for each band whose hop index is known to be right
uint8_t connect_listen_cnt;
bool connected_once;

uint16_t tick_1hz_cycles;
uint8_t mode_auto_lost_s; // Mode = auto: seconds without a link

// Mode = auto: silent since the answer naming the new mode went out, so the Tx has it and restarted (its last frame, the
// ack, can be lost or not sent); a Tx that gave the change up sends data frames
#define LINK_RESTART_SILENT_CYCLES  5
uint8_t link_restart_silent;


// What comes in on the serial port without a link gets old and is dropped, so that nobody gets it once the link is back.
// After a change of the mode the link is away for a moment only, and it is kept
uint16_t link_change_ms;


bool connected(void) { return (connect_state == CONNECT_STATE_CONNECTED); }

bool serial_data_old(void) { return !connected() && !link_change_ms; }


//-------------------------------------------------------
// The link starts
//-------------------------------------------------------

// when the receiver answers a frame: later by its slot when there are several (up to about 200 ms)
uint32_t rxclock_shift_us(void)
{
    uint32_t shift_us = RX_ANSWER_US;
    if (Config.RxSlot < Config.RxCount) shift_us += Config.RxSlot * Config.SlotPeriod_ms * 1000;
    return shift_us;
}


void rxclock_restart(void)
{
    rxclock.SetPeriod(Config.frame_rate_ms);
    rxclock.SetShift(rxclock_shift_us());
    rxclock.Reset();
}


// with the controller, and when the link alone starts again
void link_init(void)
{
    fhss.Init(&Config.Fhss, &Config.Fhss2);
    fhss.Start();
    rfpower.Init();
    regulatory.Init();
    radios_tune();
    radios_forget_events();

    link_state = LINK_STATE_RECEIVE;
    link_sent = 0;
    connect_state = CONNECT_STATE_LISTEN;
    connect_tmo_cnt = 0;
    connect_sync_cnt = 0;
    connect_bands_seen = 0;
    connect_listen_cnt = 0;
    connected_once = false;
    tick_1hz_cycles = 0;
    mode_auto_lost_s = 0;
    link_restart_silent = 0;
    link_task_init();

    stats.Init(Config.frame_rate_hz, Config.frame_rate_ms);
    antennas_init();
    frame_layout_init();
    share.Init(frame_share_conf());
    sender.Init();
    for (uint8_t lane = 0; lane < LINK_LANE_NUM; lane++) {
        rarq[lane].Init();
        rx_silent_missed[lane] = 0;
    }
    link_data_up_x8 = 8 * rx_link_data_max();
    bond_single_rx = true;
    rx_silent = false;
    rx_keys = RX_KEYS_UNPROVEN;
    bond.Init(rx_output);
    crypto.Restart();
}


// Mode = auto's steps: the link alone starts again, in mode_auto_current; the sessions on the serial ports and the
// setup in RAM, stored or not, stay as they are
void link_restart(void)
{
    if (connected()) link_change_ms = CONNECT_TMO_MS;
    radios_idle();
    setup_configure_link();
    rxclock_restart();
    radios_start(); // one the link needs now and not before
    IF_SX(sx.Configure(&Config.Sx)); // from standby, as Configure begins
    IF_SX2(sx2.Configure(&Config.Sx2));
    link_init();

    mavlink.LinkRestarted();
    msp.FrameLost();
    fan.SetPower(radios_power_dbm());
}


//-------------------------------------------------------
// The cycle
//-------------------------------------------------------

typedef struct {
    bool any; // something came
    bool valid; // and it was from the Tx
} tReceived;


// what the radios brought this cycle, to the ARQ of its lane and on to where it goes
tReceived cycle_receive(void)
{
    tReceived received;
    received.any = (link_rx_status[ANTENNA_1] > RX_STATUS_NONE || link_rx_status[ANTENNA_2] > RX_STATUS_NONE);
    received.valid = false;

    lq_valid_counted = lq_serial_counted = false;
    heard_len = 0;

    // bonded radios: each antenna is a lane, unless the Tx's frames say one went out on both: the better copy then
    bool lanes = false;
    if (Config.Bonded) {
        bool single = bond_single_rx;
        for (uint8_t antenna = ANTENNA_1; antenna <= ANTENNA_2; antenna++) {
            if (link_rx_status[antenna] != RX_STATUS_VALID) continue;
            tFrame* frame = in_frame(antenna);
            single = (frame->status.kind == FRAME_KIND_PLAIN) || (frame_link_header(frame) & LINK_HDR_BOND_SINGLE);
            break;
        }
        lanes = !single;
    }

    if (lanes) {
        for (uint8_t lane = 0; lane < LINK_LANE_NUM; lane++) {
            uint8_t antenna = (lane == LINK_LANE_A) ? ANTENNA_1 : ANTENNA_2;
            if (link_rx_status[antenna] == RX_STATUS_NONE) {
                handle_receive_none(lane);
            } else if (handle_receive(antenna, lane)) {
                received.valid = true;
            }
        }
    } else if (received.any) {
        received.valid = handle_receive(receive_antenna(), LINK_LANE_A);
    } else {
        handle_receive_none(LINK_LANE_A);
    }

    if (heard_len) share.Heard(heard_len); else share.Missed();
    return received;
}


// The frame tells the hop index the Tx sent it on, of one band at a time. A strong frame is heard on the channel beside
// it too, and in dual band the other band's sequence may be out of step: such a frame does not count, its index does.
// While listening it is taken as it comes: with two radios the frame heard next is always of the other half of the hops
bool hop_index_right(void)
{
    uint8_t antenna = (stats.received_fhss_index_band == 0) ? ANTENNA_1 : ANTENNA_2;
    if (fhss.CurrI(antenna) != stats.received_fhss_index) {
        fhss.SetCurrI(antenna, stats.received_fhss_index);
        return (connect_state == CONNECT_STATE_LISTEN);
    }
    connect_bands_seen |= (1 << antenna);
    return true;
}


bool hopped; // since the last cycle


// a loop that stood still, or could not get its answer out, did not hop; the Tx did. True: it stood still
bool hops_catch_up(void)
{
    uint16_t missed = cycles_missed;
    uint16_t cycles = missed + ((hopped) ? 0 : 1);
    cycles_missed = 0;
    hopped = false;
    if (connect_state == CONNECT_STATE_LISTEN) return false; // it does not hop with the Tx yet
    while (cycles--) fhss.HopToNext();
    return (missed > 0);
}


void connect_heard(void)
{
    connect_tmo_cnt = CONNECT_TMO_SYSTICKS;

    if (connect_state == CONNECT_STATE_LISTEN) {
        connect_state = CONNECT_STATE_SYNC;
        connect_sync_cnt = 0;
        connect_bands_seen = 0;
        return;
    }
    if (connect_state != CONNECT_STATE_SYNC) return;

    uint8_t sync_cnt_max = (connected_once) ? CONNECT_SYNC_CNT : Config.connect_sync_cnt_max;
    if (connect_sync_cnt < sync_cnt_max) connect_sync_cnt++;
    if (connect_sync_cnt < sync_cnt_max) return;
    if (!bind.IsInBind()) { // a bind has one channel and no keys
        uint8_t bands_needed = (Config.IsDualBand) ? 0x03 : 0x01; // on one band the Tx always tells band 0
        if ((connect_bands_seen & bands_needed) != bands_needed) return;
        if (!crypto.ValidKeys() || rx_keys != RX_KEYS_GOOD) return; // the keys come with a STARTUP
    }
    connect_state = CONNECT_STATE_CONNECTED;
    connected_once = true;
    if (!bind.IsInBind()) event_log.LinkUp(Config.Mode, Config.FrequencyBand);
    bind.auto_bind_tmo_ms = 0; // the bind after power up is for a receiver that never linked
}


void connect_update(tReceived received)
{
    if (received.valid) {
        connect_heard();
        link_restart_silent = 0;
    } else if (link_restart_after_ack && ++link_restart_silent >= LINK_RESTART_SILENT_CYCLES) { // its last frame was lost
        doLinkRestart = true;
    }

    if (connect_state != CONNECT_STATE_LISTEN && connect_tmo_cnt) {
        link_state = LINK_STATE_TRANSMIT; // also when nothing came: the Tx may still hear this end
        return;
    }

    if (connect_state != CONNECT_STATE_LISTEN) { // the link is gone
        if (connected() && !bind.IsInBind()) event_log.LinkLost(stats.GetLastRssi());
        connect_state = CONNECT_STATE_LISTEN;
        connect_listen_cnt = 0;
        rx_keys = RX_KEYS_UNPROVEN;
        link_state = LINK_STATE_RECEIVE;
    } else {
        if (received.any) link_state = LINK_STATE_RECEIVE; // the radio stands by after a frame
        if (++connect_listen_cnt >= CONNECT_LISTEN_HOP_CNT) {
            connect_listen_cnt = 0;
            fhss.HopToNext();
            link_state = LINK_STATE_RECEIVE;
        }
        if (fhss.HopToNextBind()) {
            bind.HopToNextBind(fhss.BindBand());
            link_state = LINK_STATE_RECEIVE;
        }
    }

    // the first thing the Tx is told is the setup; any other link change is given up with the link, as the Tx gives it up
    link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
    if (!doLinkRestart) {
        mode_auto_pending = MODE_AUTO;
        link_restart_after_ack = false;
    }
}


void link_update_1hz(void)
{
    stats.Update1Hz();

    // a key resumed after a replay counts on from where it was: before its 3 byte nonce wraps the keys go, the Tx deals
    // new ones at the reconnect
    if (crypto.NonceRunsOut()) crypto.Restart();

    // Mode = auto: without a link both ends take turns at the meeting point and where the link went
    if (!Config.ModeAuto || bind.IsInBind()) return;
    if (connected()) {
        mode_auto_lost_s = 0;
        mode_auto_lost_mode = MODE_AUTO;
    } else if (++mode_auto_lost_s >= mode_auto_revert_s()) {
        mode_auto_lost_s = 0;
        mode_auto_pending = MODE_AUTO;
        if (mode_auto_lost_next()) doLinkRestart = true;
    }
}


void bind_update(void)
{
    powerup.Do();
    if (powerup.Task() == POWERUPCNT_TASK_BIND) bind.StartBind();

    bind.Do();
    switch (bind.Task()) {
    case BIND_TASK_CHANGED_TO_BIND:
        mode_auto_current = MODE_AUTO; // after the bind both ends start at the meeting point
        mode_auto_lost_mode = MODE_AUTO;
        band_auto_current = SETUP_FREQUENCY_BAND_NUM;
        bind.ConfigForBind();
        rxclock_restart();
        fhss.SetToBind(Config.frame_rate_ms);
        leds.SetToBind();
        connect_state = CONNECT_STATE_LISTEN;
        link_state = LINK_STATE_RECEIVE;
        event_log.Add(EVENT_BIND);
        break;
    case BIND_TASK_RX_STORE_PARAMS: // bind.handle_receive() has set them
        doParamsStore = true;
        break;
    }
}


// RX_ANSWER_US after a frame's end, or RX_LATE_US later when none came
void link_cycle(void)
{
#ifdef TLRS_TEST_LOSS // bench builds only: so many of 100 cycles count as not received
    if (rand() % 100 < TLRS_TEST_LOSS) rx_status_clear();
#endif

    tReceived received = cycle_receive();
    antennas_update(received.valid);
    if (received.valid && !bind.IsInBind() && !hop_index_right() && connect_state != CONNECT_STATE_CONNECTED) received.valid = false;
    rx_status_clear(); // a frame counts once, also when the next cycle comes before the radio listens again
    bool late = hops_catch_up();
    connect_update(received);
    if (late && link_state == LINK_STATE_TRANSMIT) link_state = LINK_STATE_RECEIVE; // the moment for an answer is gone
    if (link_state == LINK_STATE_RECEIVE || link_state == LINK_STATE_TRANSMIT) radios_idle();

    if (!connected()) {
        sender.Drop();
        rarq[LINK_LANE_A].Drop();
        rarq[LINK_LANE_B] = rarq[LINK_LANE_A];
    }

    DECc(tick_1hz_cycles, Config.frame_rate_hz);
    if (!tick_1hz_cycles) link_update_1hz();
    if (!connected()) stats.Clear();

    bind_update();
}


#endif // RX_CONNECT_H
