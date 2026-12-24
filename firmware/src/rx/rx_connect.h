//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The receiver's cycle: what the Tx's frame, or its absence, does to the link
//*******************************************************
// LISTEN     until a frame of the Tx comes: on one channel for some cycles, then on the next one. After a loss of the
//            link it goes along with the Tx by turns: there every cycle is a chance, as long as the Tx did not start again
// SYNC       in step with the Tx: hops and answers, and counts its frames; with enough of them and the session's keys
// CONNECTED  the data flows, until nothing came for CONNECT_TMO_MS
#ifndef RX_CONNECT_H
#define RX_CONNECT_H
#pragma once


uint8_t connect_state;
uint16_t connect_tmo_cnt; // counts down in sys ticks
uint8_t connect_sync_cnt;
uint16_t connect_listen_cnt;
uint8_t connect_along_turns; // so many times more it goes along with the Tx it lost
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
    crypto.Restart();
    fhss.Init(&Config.Fhss, &Config.Fhss2, crypto.HopKey());
    fhss.Wait();
    rfpower.Init();
    regulatory.Init();
    radios_tune();
    radios_forget_events();

    link_state = LINK_STATE_RECEIVE;
    link_sent = 0;
    connect_state = CONNECT_STATE_LISTEN;
    connect_tmo_cnt = 0;
    connect_sync_cnt = 0;
    connect_listen_cnt = 0;
    connect_along_turns = 0;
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
    cycle_clear();
    cycles_unheard = 0;
    cycle_taken = false;
    answer_ready = false;
    hopped = false;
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

// the cycle is over: what it brought was taken as it came. True: something of the Tx did
bool cycle_receive(void)
{
    for (uint8_t lane = 0; lane < ((rx_lanes()) ? LINK_LANE_NUM : 1); lane++) {
        if (!(lanes_heard & (1 << lane)) && !bind.IsInBind()) receive_none(lane);
    }

    radios_missed = 0;
    if (!fhss.TwoChannels()) {
        if (!lanes_heard) radios_missed = 0x03;
    } else {
        if (link_rx_status[ANTENNA_1] != RX_STATUS_VALID) radios_missed |= 0x01;
        if (link_rx_status[ANTENNA_2] != RX_STATUS_VALID) radios_missed |= 0x02;
    }

    if (link_rx_status[ANTENNA_1] > RX_STATUS_NONE || link_rx_status[ANTENNA_2] > RX_STATUS_NONE) stats.last_antenna = receive_antenna();
    if (heard_len) share.Heard(heard_len); else share.Missed();
    return lanes_heard;
}


// a loop that stood still, or could not get its answer out, did not hop; the Tx did. True: it stood still
bool hops_catch_up(void)
{
    uint16_t missed = cycles_missed;
    uint16_t cycles = missed + ((hopped) ? 0 : 1);
    cycles_missed = 0;
    hopped = false;
    while (cycles--) fhss.HopToNext();
    return (missed > 0);
}


void connect_heard(void)
{
    connect_tmo_cnt = CONNECT_TMO_SYSTICKS;

    if (connect_state == CONNECT_STATE_LISTEN) {
        connect_state = CONNECT_STATE_SYNC;
        connect_sync_cnt = 0;
        return;
    }
    if (connect_state != CONNECT_STATE_SYNC) return;

    uint8_t sync_cnt_max = (connected_once) ? CONNECT_SYNC_CNT : Config.connect_sync_cnt_max;
    if (connect_sync_cnt < sync_cnt_max) connect_sync_cnt++;
    if (connect_sync_cnt < sync_cnt_max) return;
    if (!bind.IsInBind()) { // a bind has one channel and no keys
        if (!crypto.ValidKeys() || rx_keys != RX_KEYS_GOOD) return; // the keys come with a STARTUP
    }
    connect_state = CONNECT_STATE_CONNECTED;
    connected_once = true;
    if (!bind.IsInBind()) event_log.LinkUp(Config.Mode, Config.FrequencyBand);
    bind.auto_bind_tmo_ms = 0; // the bind after power up is for a receiver that never linked
}


#define CONNECT_ALONG_TURNS  30 // about a minute at Normal

// LISTEN: where to listen now
void listen_update(void)
{
    if (!fhss.Waiting()) link_state = LINK_STATE_RECEIVE; // with the Tx, wherever it is
    // after a loss the turns are short, so that a Tx that started again is found soon too
    uint16_t turn = (!fhss.Waiting()) ? CONNECT_LISTEN_HOP_CNT / 2 : (connect_along_turns) ? CONNECT_LISTEN_HOP_CNT * 3 / 4 : CONNECT_LISTEN_HOP_CNT;
    if (++connect_listen_cnt >= turn) {
        connect_listen_cnt = 0;
        link_state = LINK_STATE_RECEIVE;
        if (fhss.Waiting() && connect_along_turns) {
            connect_along_turns--;
            fhss.GoAlong();
        } else {
            fhss.Wait();
        }
    }
    if (fhss.HopToNextBind()) {
        bind.HopToNextBind(fhss.BindBand());
        link_state = LINK_STATE_RECEIVE;
    }
}


void connect_update(bool received)
{
    if (received) {
        cycles_unheard = 0;
        connect_heard();
        link_restart_silent = 0;
    } else if (link_restart_after_ack && ++link_restart_silent >= LINK_RESTART_SILENT_CYCLES) { // its last frame was lost
        doLinkRestart = true;
    }

    if (!received && cycles_unheard < UINT8_MAX) cycles_unheard++;

    if (connect_state != CONNECT_STATE_LISTEN && connect_tmo_cnt) {
        link_state = LINK_STATE_TRANSMIT; // also when nothing came: the Tx may still hear this end
        return;
    }

    if (connect_state != CONNECT_STATE_LISTEN) { // the link is gone
        if (connected() && !bind.IsInBind()) event_log.LinkLost(stats.GetLastRssi());
        connect_listen_cnt = 0;
        if (connected()) connect_along_turns = CONNECT_ALONG_TURNS;
        if (connect_along_turns) fhss.GoAlong(); else fhss.Wait();
        connect_state = CONNECT_STATE_LISTEN;
        rx_keys = RX_KEYS_UNPROVEN;
        link_state = LINK_STATE_RECEIVE;
    } else {
        listen_update();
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


// once every cycle: as soon as all of it is here, or when none came in time
void link_cycle(void)
{
    cycle_taken = true;
    bool received = cycle_receive();
    antennas_update(received);
    // without a key a strong frame heard on the channel beside its own may be another link's: until there is a link only
    // those in step count
    if (connect_state == CONNECT_STATE_SYNC && !in_step && !crypto.PrivacyLevel()) received = false;
    cycle_clear(); // a frame counts once, also when the next cycle comes before the radio listens again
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
