//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The Tx's cycle: the answers of the last frame, the receivers' connections, and what the next frame needs
//*******************************************************
// The Tx sends in every cycle, whoever hears it. A receiver is
// LISTEN     not there
// SYNC       answering: enough answers, sealed with the session's keys, and it is
// CONNECTED  until none came for CONNECT_TMO_MS
#ifndef TX_CONNECT_H
#define TX_CONNECT_H
#pragma once


bool cycle_due; // the last cycle is over
bool cycle_guard; // the tick is near: no work that could take long

bool connected_once; // any receiver, ever
uint16_t tick_1hz_cycles;


//-------------------------------------------------------
// The link starts
//-------------------------------------------------------

// with the controller, and when the link alone starts again
void link_init(void)
{
    crypto.Restart();
    crypto.SetTransmitKey(Config.SessionRandom);
    fhss.Init(&Config.Fhss, &Config.Fhss2, crypto.HopKey());
    if (crypto.PrivacyLevel()) fhss.SetCycle(setup_new_random()); // from anywhere: the last session does not tell this one's channels
    channel_watch.Init(&fhss, 1 + Config.Fhss.FrequencyBand + (Config.Fhss2.FrequencyBand << 4));
    rfpower.Init();
    regulatory.Init();
    radios_tune();
    radios_forget_events();

    link_state = LINK_STATE_IDLE;
    link_sent = 0;
    cycle_tick = 0;
    cycle_due = false;
    cycle_guard = false;
    cycle_late = false;
    connected_once = false;
    tick_1hz_cycles = 0;
    status_slot = 0;
    acked_slots = 0;

    for (uint8_t s = 0; s < RX_SLOT_NUM; s++) {
        slot_init(s);
        rarq[s].Init();
    }

    stats.Init(Config.frame_rate_hz, Config.frame_rate_ms);
    antennas_init();
    frame_layout_init();
    share.Init(frame_share_conf());
    sender.Init();
    bond_init();

    cycle_times.Clear();

    link_task_init();
    link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, 0); // the receiver's setup is wanted first; it draws a key
}


// Mode = auto's steps, a transmit key worn out: the link alone starts again, in mode_auto_current and with fresh
// session randoms; the sessions on the serial ports and the setup in RAM, stored or not, stay as they are
void link_restart(void)
{
    if (connected()) link_change_ms = CONNECT_TMO_MS;
    radios_idle();
    setup_configure_link();
    Config.SessionRandom = setup_new_random();
    Config.StartupRandom = setup_new_random();
    radios_start(); // one the link needs now and not before
    IF_SX(sx.Configure(&Config.Sx)); // from standby, as Configure begins
    IF_SX2(sx2.Configure(&Config.Sx2));
    link_init();

    cli.LinkRestarted();
    mavlink.LinkRestarted();
    msp.FrameLost();
    fan.SetPower(radios_power_dbm());
}


//-------------------------------------------------------
// The cycle
//-------------------------------------------------------

// The frames have to leave at even times, better than the receivers' answers. So the last tick before a cycle is kept
// free of long work, and what takes a varying time is done in the first CYCLE_PREPARE_US.
void cycle_tick_do(void)
{
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (rxslot[s].connect_tmo_cnt) rxslot[s].connect_tmo_cnt--;
    }

    DECc(cycle_tick, SYSTICK_DELAY_MS(Config.frame_rate_ms));
    if (cycle_tick == 1) cycle_guard = true;
    if (cycle_tick == 0) {
        cycle_due = true;
        uint32_t behind_ms = sysTasksWaiting();
        cycle_late = (behind_ms > 1);
        cycle_tstamp_us = micros16() - ((cycle_late) ? 0 : 1000 * behind_ms);
    }
}


void slot_connect_heard(uint8_t slot)
{
    tRxSlot* rs = &rxslot[slot];
    rs->connect_tmo_cnt = CONNECT_TMO_SYSTICKS;

    if (rs->connect_state == CONNECT_STATE_LISTEN) {
        rs->connect_state = CONNECT_STATE_SYNC;
        rs->connect_sync_cnt = 0;
        return;
    }
    if (rs->connect_state != CONNECT_STATE_SYNC) return;

    uint8_t sync_cnt_max = (rs->connected_once) ? CONNECT_SYNC_CNT : Config.connect_sync_cnt_max;
    if (rs->connect_sync_cnt < sync_cnt_max) rs->connect_sync_cnt++;
    if (rs->connect_sync_cnt < sync_cnt_max) return;
    if (!bind.IsInBind() && !crypto.ValidKeys(slot)) return;

    if (!rs->connected_once && slot == rx_selected) stats.JustConnected();
    rs->connect_state = CONNECT_STATE_CONNECTED;
    rs->connected_once = true;
    connected_once = true;
    channel_watch.Tell();
    if (!bind.IsInBind()) event_log.LinkUp(Config.Mode, Config.FrequencyBand, slot);
    // its setup, when not known, is asked for by link_task_pick()
}


void slot_connect_update(uint8_t slot, bool heard)
{
    tRxSlot* rs = &rxslot[slot];

    if (Config.Bonded && slot == BOND_LANE_B) { // the lanes share lane A's connection, which either of them keeps
        if (heard && slot_connected(0)) rxslot[0].connect_tmo_cnt = CONNECT_TMO_SYSTICKS;
        if (!slot_connected(0)) rarq[BOND_LANE_B] = rarq[BOND_LANE_A];
        return;
    }

    if (heard) slot_connect_heard(slot);

    if (rs->connect_state == CONNECT_STATE_CONNECTED && !rs->connect_tmo_cnt) {
        rs->connect_state = CONNECT_STATE_LISTEN;
        if (!bind.IsInBind()) event_log.LinkLost(rs->rssi, slot);
        rs->setup_known = false; // its key stays: when it comes back without it, it asks for another
    }

    if (rs->connect_state != CONNECT_STATE_CONNECTED) rarq[slot].Drop();
}


// what the slots brought this cycle, which was taken as it came: true when any receiver was heard
bool cycle_receive(void)
{
    bool any_heard = false;

    for (uint8_t s = 0; s < link_frames(); s++) {
        if (rxslot[s].rx_status != RX_STATUS_NONE && !bind.IsInBind() && s == rx_selected) slot_stats_signal(s);
        if (rxslot[s].heard) any_heard = true;
        slot_connect_update(s, rxslot[s].heard);
    }

    answers_update();
    return any_heard;
}


// the configured power, or less with Dyn Power: it has to reach the weakest of the receivers
void power_update(void)
{
    if (bind.IsInBind()) return; // binding keeps its lowest power

    int8_t rssi = stats.received_rssi;
    uint8_t lq = stats.received_LQ_serial;
    if (Config.RxCount > 1) {
        rssi = RSSI_INVALID;
        lq = 100;
        for (uint8_t s = 0; s < Config.RxCount; s++) {
            if (!slot_connected(s)) continue;
            if (rxslot[s].received_rssi < rssi) rssi = rxslot[s].received_rssi;
            if (rxslot[s].received_LQ_serial < lq) lq = rxslot[s].received_LQ_serial;
        }
    }
    rfpower.Set(Setup.Tx[Config.ConfigId].Power);
    rfpower.Dynamic(Setup.Common[Config.ConfigId].DynPower, connected(), rssi, lq, link_sensitivity_dbm());
}


// the second that went, for the link history; with several receivers the worst of them
void history_update_1hz(void)
{
    tHistorySecond f = {};
    f.lq = f.lq_rx = 100;
    int8_t rssi = 0, rssi_rx = 0;
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (!slot_connected(s)) continue;
        f.receivers |= 1 << s;
        if (Config.RxCount == 1) {
            rssi = stats.GetLastRssi();
            rssi_rx = stats.received_rssi;
            f.lq = stats.GetLQ_serial();
            f.lq_rx = stats.received_LQ_serial;
            break;
        }
        tRxSlot* rs = &rxslot[s];
        if (rs->rssi < rssi) rssi = rs->rssi;
        if (rs->received_rssi < rssi_rx) rssi_rx = rs->received_rssi;
        if (rs->lq_serial.GetLQ() < f.lq) f.lq = rs->lq_serial.GetLQ();
        if (rs->received_LQ_serial < f.lq_rx) f.lq_rx = rs->received_LQ_serial;
    }
    f.rssi = (rssi < 0) ? -(int16_t)rssi : 0;
    f.rssi_rx = (rssi_rx < 0) ? -(int16_t)rssi_rx : 0;
    f.snr = stats.GetLastSnr();
    f.power_dbm = rfpower.Current_dbm();
    f.mode_band = Config.Mode | (Config.FrequencyBand << 4);
    uint32_t up = (stats.bytes_transmitted.GetBytesPerSec() + 31) / 32;
    uint32_t down = (stats.bytes_received.GetBytesPerSec() + 31) / 32;
    f.up = (up < 255) ? up : 255;
    f.down = (down < 255) ? down : 255;
    f.fresh = stats.FreshFrames() / 10;
    link_history.Second(&f);
}


void link_update_1hz(void)
{
    stats.Update1Hz();
    for (uint8_t s = 0; s < link_frames(); s++) { rxslot[s].lq.Update1Hz(); rxslot[s].lq_serial.Update1Hz(); }
    if (!bind.IsInBind()) history_update_1hz();
    bond_update_1hz();
    channel_watch_due = true;
    mode_auto_update_1hz();

    if (Setup.Tx[Config.ConfigId].Buzzer == BUZZER_RX_LQ && connected_once) buzzer.BeepLQ(stats.GetReceivedLQ_link());
}


void bind_update(void)
{
    bind.Do();
    switch (bind.Task()) {
    case BIND_TASK_CHANGED_TO_BIND:
        mode_auto_current = MODE_AUTO; // after the bind both ends start at the meeting point
        mode_auto_lost_mode = MODE_AUTO;
        band_auto_current = SETUP_FREQUENCY_BAND_NUM;
        bind.ConfigForBind();
        fhss.SetToBind(Config.frame_rate_ms);
        leds.SetToBind();
        for (uint8_t s = 0; s < RX_SLOT_NUM; s++) rxslot[s].connect_state = CONNECT_STATE_LISTEN;
        event_log.Add(EVENT_BIND);
        break;
    case BIND_TASK_TX_RESTART_CONTROLLER:
        doParamsStore = true;
        break;
    }
}


// a link change whose answer was acked, or a new key: whether the link restarts now
bool link_restart_due(void)
{
    if (link_restart_cnt) {
        link_restart_cnt--;
        if (!link_restart_cnt) { doLinkRestart = true; link_restart_acked = true; }
    }
    if (!doLinkRestart || bind.IsInBind()) return false;

    // a command to a receiver takes its course first, dropped or answered within cycles; a change of the link too until
    // its answer is acked (a new key must not take a mode the receiver never took). Not the STARTUP, which goes out all
    // the time without a link: the restart deals it anew
    return (link_task == LINK_TASK_NONE || link_task == LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP ||
            (link_task == LINK_TASK_TX_SET_LINK && link_restart_acked));
}


// once every cycle, before the next frame is made
void link_cycle(void)
{
    radios_idle();

    bool any_heard = cycle_receive();
    channels_update();
    antennas_update(any_heard);
    link_history.Cycle(any_heard, Config.frame_rate_ms);

    link_state = LINK_STATE_TRANSMIT;
    rx_status_clear();
    for (uint8_t s = 0; s < link_frames(); s++) { rxslot[s].rx_status = RX_STATUS_NONE; rxslot[s].heard = false; }
    lq_valid_counted = false;
    lq_serial_counted = 0;

    if (serial_data_old()) sx_serial.discard();

    link_task_update();
    power_update();

    DECc(tick_1hz_cycles, Config.frame_rate_hz);
    if (!tick_1hz_cycles) link_update_1hz();
    if (!connected()) stats.Clear();

    if (Setup.Tx[Config.ConfigId].Buzzer == BUZZER_LOST_PACKETS && connected_once && !bind.IsInBind() && !any_heard) buzzer.BeepLP();

    bind_update();
}


#endif // TX_CONNECT_H
