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
bool link_changing; // the next cycle is the first one in another mode


//-------------------------------------------------------
// The link starts
//-------------------------------------------------------

// what is known of the channels holds as long as their numbers mean the same
void channels_start(void)
{
    uint8_t id = 1 + Config.Fhss.FrequencyBand + (Config.Fhss2.FrequencyBand << 3) + (Config.Fhss.Plan << 6);
    channel_watch.Init(&fhss, (Config.Fhss.Plan == FHSS_PLAN_CUSTOM) ? 0 : id);
}


// with the controller, and when the link alone starts again
void link_init(void)
{
    crypto.Restart();
    crypto.SetTransmitKey(Config.SessionRandom);
    fhss.Init(&Config.Fhss, &Config.Fhss2, crypto.HopKey(), Config.frame_rate_ms);
    // from anywhere: the last session does not tell this one's channels
    if (crypto.PrivacyLevel()) fhss.SetCycle(((uint32_t)setup_new_random() / 2) / Config.frame_rate_ms);
    channels_start();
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
    link_changing = false;
    connected_once = false;
    tick_1hz_cycles = 0;
    status_slot = 0;
    acked_slots = 0;
    port_hold.Init();
    stream.Init(tx_port_read, tx_port_write, tx_port_room);

    for (uint8_t s = 0; s < RX_SLOT_NUM; s++) {
        slot_init(s);
        rarq[s].Init();
    }
    net.Init();

    stats.Init(Config.frame_rate_hz, Config.frame_rate_ms);
    antennas_init();
    frame_layout_init();
    share.Init(frame_share_conf());
    sender.Init();
    sender.SetCut(Config.RxCount <= 1);
    bond_init();

    cycle_times.Clear();

    mode_auto_init();
    link_task_init();
    link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, 0); // the receiver's setup is wanted first; it draws a key
}


#define LINK_TIME_MAX_MS  0xF0000000 // its clock must not go round: a key may seal only one frame with each time

// The clock at its end, a scan: the link alone starts again, with fresh session randoms, where the receiver looks for it;
// the sessions on the serial ports and the setup in RAM, stored or not, stay as they are
void link_restart(void)
{
    if (connected()) link_change_ms = CONNECT_TMO_MS;
    radios_idle();
    mode_auto_current = MODE_AUTO;
    band_auto_current = SETUP_FREQUENCY_BAND_NUM;
    setup_configure_link();
    Config.SessionRandom = setup_new_random();
    Config.StartupRandom = setup_new_random();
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

// Mode = auto: the link goes on in another mode, its first cycle comes when the clock has it
void link_change(void)
{
    uint8_t band = Config.FrequencyBand;
    uint8_t plan = Config.Fhss.Plan;
    bool lanes = Config.Lanes;
    uint8_t half = Config.FrameLenHalf;

    cycle_tick = link_move_go();
    link_move_radios();
    link_state = LINK_STATE_IDLE;
    link_changing = true;
    cycle_sent_us = 0;

    if (Config.FrequencyBand != band || Config.Fhss.Plan != plan || plan == FHSS_PLAN_CUSTOM) channels_start(); // new ones, without swaps
    channel_watch.Tell();
    if (Config.Bonded && (Config.Lanes != lanes || Config.FrameLenHalf < half)) {
        bond_soon = true;
        bond_well_cycles = 0;
        bond_to_single();
    }

    for (uint8_t s = 0; s < RX_SLOT_NUM; s++) {
        rxslot[s].lq.SetRate(Config.frame_rate_hz);
        rxslot[s].lq_serial.SetRate(Config.frame_rate_hz);
        if (rxslot[s].connect_tmo_cnt) rxslot[s].connect_tmo_cnt = CONNECT_TMO_SYSTICKS;
    }
    for (uint8_t l = 0; l < 2; l++) { ant_lq[l].SetRate(Config.frame_rate_hz); lane_ack_lq[l].SetRate(Config.frame_rate_hz); }

    cycle_times.Clear();
}


// The frames have to leave at even times, better than the receivers' answers. So the last tick before a cycle is kept
// free of long work, and what takes a varying time is done in the first CYCLE_PREPARE_US.
void cycle_tick_do(void)
{
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (rxslot[s].connect_tmo_cnt) rxslot[s].connect_tmo_cnt--;
    }

    DECc(cycle_tick, Config.frame_rate_ms);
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
    bind.Linked();
    if (!bind.IsInBind()) event_log.LinkUp(Config.Mode, Config.FrequencyBand, slot);
    // its setup, when not known, is asked for by link_task_pick()
}


void slot_connect_update(uint8_t slot, bool heard)
{
    tRxSlot* rs = &rxslot[slot];

    if (Config.Bonded && slot == BOND_LANE_B) { // the lanes share lane A's connection, which either of them keeps
        if (heard && slot_connected(0)) rxslot[0].connect_tmo_cnt = CONNECT_TMO_SYSTICKS;
        if (!slot_connected(0)) { rarq[BOND_LANE_B] = rarq[BOND_LANE_A]; bond.Drop(); stream.Break(); }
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

    if (net_on()) {
        uint8_t heard = 0;
        for (uint8_t s = 0; s < Config.RxCount; s++) if (rxslot[s].heard || rxslot[s].asks) heard |= 1 << s;
        uint8_t none_due = net.Over(heard);
        for (uint8_t s = 0; s < Config.RxCount; s++) {
            if (!(none_due & (1 << s))) continue;
            rxslot[s].lq.NoneDue();
            rxslot[s].lq_serial.NoneDue();
            if (s == rx_selected) { stats.valid_frames_received.NoneDue(); stats.serial_data_received.NoneDue(); }
        }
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
    f.up = history_rate_code(stats.bytes_transmitted.GetBytesPerSec());
    f.down = history_rate_code(stats.bytes_received.GetBytesPerSec());
    f.fresh = stats.FreshFrames() / 10;
    link_history.Second(&f);
}


void link_update_1hz(void)
{
    stats.Update1Hz();
    for (uint8_t s = 0; s < link_frames(); s++) { rxslot[s].lq.Update1Hz(); rxslot[s].lq_serial.Update1Hz(); }
    if (HISTORY_THERE && !bind.IsInBind()) history_update_1hz();
    bond_update_1hz();
    channel_watch_due = true;

    if (Setup.Tx[Config.ConfigId].Buzzer == BUZZER_RX_LQ && connected_once) buzzer.BeepLQ(stats.GetReceivedLQ_link());
}


void bind_update(void)
{
    if (!bind.IsInBind() && setup_on_its_way()) return;

    switch (bind.Do()) {
    case BIND_TASK_START:
        mode_auto_current = MODE_AUTO; // after the bind both ends start at the meeting point
        band_auto_current = SETUP_FREQUENCY_BAND_NUM;
        bind.ConfigForBind();
        fhss.SetToBind(Config.frame_rate_ms);
        leds.SetToBind();
        for (uint8_t s = 0; s < RX_SLOT_NUM; s++) rxslot[s].connect_state = CONNECT_STATE_LISTEN;
        event_log.Add(EVENT_BIND);
        break;
    case BIND_TASK_END:
        doParamsStore = true;
        break;
    }
}


// once every cycle, before the next frame is made
void link_cycle(void)
{
    if (link_changing) { // there was none before it
        link_changing = false;
        link_state = LINK_STATE_TRANSMIT;
        return;
    }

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
    stream.Cycle((bind.IsInBind()) ? 0 : slots_connected(), tx_stream_wanted(), tx_link_data_max(), Config.frame_rate_ms);
    stats.bytes_transmitted.Add(stream.Sent());
    stats.bytes_received.Add(stream.Received());

    link_task_update();
    power_update();

    DECc(tick_1hz_cycles, Config.frame_rate_hz);
    if (!tick_1hz_cycles) link_update_1hz();
    if (!connected()) stats.Clear();

    if (Setup.Tx[Config.ConfigId].Buzzer == BUZZER_LOST_PACKETS && connected_once && !bind.IsInBind() && !any_heard) buzzer.BeepLP();

    bind_update();

    mode_auto_cycle(any_heard, connected_once && !link_one_way());
    if (link_move.go) link_change();
    if (fhss.Time_ms() >= LINK_TIME_MAX_MS) link_restart();
}


#endif // TX_CONNECT_H
