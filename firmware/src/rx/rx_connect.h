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
uint8_t connect_vain_cnt; // cycles in step with a Tx whose keys do not come
bool own_clock_due;


bool connected(void) { return (connect_state == CONNECT_STATE_CONNECTED); }

// What comes in on the serial port without a link gets old and is dropped, so that nobody gets it once the link is back
bool serial_data_old(void) { return !connected(); }


//-------------------------------------------------------
// The link starts
//-------------------------------------------------------

// when the receiver answers a frame: later by its slot when there are several (up to about 200 ms)
uint32_t rxclock_shift_us(void)
{
    if (net_on()) return net.ShiftUs();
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


// with the controller
void link_init(void)
{
    crypto.Restart();
    fhss.Init(&Config.Fhss, &Config.Fhss2, crypto.HopKey(), Config.frame_rate_ms);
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
    connect_vain_cnt = 0;
    own_clock.kept = own_clock_due = false;
    along_cycles = 0;
    along_vain = false;
    listen_alone = false;
    vain_times = 0;
    vain_cycles = 0;
    connected_once = false;
    link_time_known = false;
    tick_1hz_cycles = 0;
    link_move.Init();
    link_task_init();

    stats.Init(Config.frame_rate_hz, Config.frame_rate_ms);
    antennas_init();
    frame_layout_init();
    net.Init();
    share.Init(frame_share_conf());
    sender.Init();
    sender.SetCut(!net_on()); // the whole of it may be on its way over another receiver
    for (uint8_t lane = 0; lane < LINK_LANE_NUM; lane++) {
        rarq[lane].Init();
        rx_silent_missed[lane] = 0;
    }
    link_data_up_x8 = 8 * rx_link_data_max();
    bond_single_rx = true;
    rx_silent = false;
    tx_hold = rx_hold = false;
    port_hold.Init();
    stream.Init(rx_port_read, rx_port_unpacked, rx_port_room);
    rx_keys = RX_KEYS_UNPROVEN;
    bond.Init(rx_output);
    cycle_clear();
    cycles_unheard = 0;
    cycle_taken = false;
    answer_ready = false;
    hopped = false;
    hops_ahead = 0;
}


void cycles_go_on(void) // the loop stood still, the clock did not
{
    uint16_t missed = rxclock.TakeMissed() + ((doPostReceive) ? 1 : 0);
    doPostReceive = false;
    while (missed--) fhss.HopToNext();
}


// The Tx whose STARTUP this end went along with did not answer. Once this cycle's time is over the clock is again where
// it would be without it
void own_clock_back(void)
{
    cycles_go_on();
    int32_t period_us = 1000 * Config.frame_rate_ms;
    uint32_t next_ms = fhss.Next_ms() + own_clock.ahead_ms;
    uint32_t cycle = fhss.CycleAt(next_ms);
    int32_t later_us = 1000 * (int32_t)(fhss.TimeOf(cycle) - next_ms) + own_clock.back_us;
    while (later_us >= period_us) { cycle--; later_us -= period_us; }
    while (later_us < -(int32_t)rxclock_shift_us()) { cycle++; later_us += period_us; }
    rxclock.Change(Config.frame_rate_ms, rxclock_shift_us(), later_us);
    fhss.SetCycle(cycle - 1);
    own_clock.kept = own_clock_due = false;
}


// Mode = auto: the link goes on in another mode, once this cycle's time is over; its first cycle comes when the clock has it
void link_change(void)
{
    cycles_go_on();

    uint32_t toa_us = link_toa_us(Config.FrameLenHalf);
    uint32_t wait_ms = link_move_go();
    rxclock.Change(Config.frame_rate_ms, rxclock_shift_us(), 1000 * wait_ms + link_toa_us(Config.FrameLenHalf) - toa_us);
    link_move_radios();
    if (connect_state == CONNECT_STATE_LISTEN && !connect_along_turns) fhss.Wait(); // it does not know the clock

    if (connect_tmo_cnt) connect_tmo_cnt = CONNECT_TMO_SYSTICKS;
    connect_listen_cnt = 0;
    link_data_up_x8 = 8 * rx_link_data_max();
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
    uint16_t missed = rxclock.TakeMissed();
    uint16_t cycles = missed + ((hopped) ? 0 : 1);
    if (hops_ahead <= missed + 1u) cycles -= (hops_ahead < cycles) ? hops_ahead : cycles; // the frame came in the middle of it
    hopped = false;
    hops_ahead = 0;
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
    if (crypto.PrivacyLevel()) link_time_known = true;
    if (!bind.IsInBind()) event_log.LinkUp(Config.Mode, Config.FrequencyBand);
#ifdef RX_BIND_MODE_AFTER_POWERUP
    bind.auto_ms = 0; // that is for a receiver that never linked
#endif
}


// an old STARTUP sent again and again must not keep this end from the Tx: sooner where it had a link, as it goes back there
bool connect_in_vain(void)
{
    if (connect_state != CONNECT_STATE_SYNC || rx_keys == RX_KEYS_GOOD || bind.IsInBind()) {
        connect_vain_cnt = 0;
        return false;
    }
    uint8_t cycles = (own_clock.kept) ? 12 : 40;
    if (frame_layout.has_cycle) cycles *= 4; // the STARTUPs go round
    if (rx_silent) cycles = UINT8_MAX - 1; // and are rare
    if (++connect_vain_cnt <= cycles) return false;
    if (rx_keys == RX_KEYS_ASKED) { // once may be bad luck
        if (asked_session != vain_session) vain_times = 0;
        vain_session = asked_session;
        if (++vain_times >= 2) { vain_times = 0; vain_cycles = 4 * CONNECT_LISTEN_HOP_CNT; }
    }
    return true;
}


#define CONNECT_ALONG_TURNS  30 // about a minute at Normal
#define ALONG_CYCLES_MAX     60 // Relay: a hidden one needs up to about 25, see go_along_with()

// LISTEN: where to listen now
void listen_update(void)
{
    if (!fhss.Waiting()) link_state = LINK_STATE_RECEIVE; // with the Tx, wherever it is
    // after a loss the turns are short, so that a Tx that started again is found soon too
    uint16_t turn = (!fhss.Waiting()) ? CONNECT_LISTEN_HOP_CNT / 2 : (connect_along_turns) ? CONNECT_LISTEN_HOP_CNT * 3 / 4 : CONNECT_LISTEN_HOP_CNT;
    bool in_vain = along_cycles && ++along_cycles > ALONG_CYCLES_MAX;
    if (++connect_listen_cnt >= turn || in_vain) {
        connect_listen_cnt = 0;
        along_cycles = 0;
        along_vain = in_vain;
        listen_alone = false;
        link_state = LINK_STATE_RECEIVE;
        if (own_clock.kept) {
            own_clock_due = true;
            fhss.GoAlong();
        } else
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
    }

    if (!received && cycles_unheard < UINT8_MAX) cycles_unheard++;
    if (!received && net_on()) net.Missed();
    if (vain_cycles) vain_cycles--;

    if (connect_state != CONNECT_STATE_LISTEN && connect_tmo_cnt && !connect_in_vain()) {
        link_state = LINK_STATE_TRANSMIT; // also when nothing came: the Tx may still hear this end
        return;
    }

    if (connect_state != CONNECT_STATE_LISTEN) { // the link is gone
        if (connected() && !bind.IsInBind()) event_log.LinkLost(stats.GetLastRssi());
        connect_listen_cnt = 0;
        connect_vain_cnt = 0;
        along_cycles = 0;
        along_vain = own_clock.kept;
        if (connected()) connect_along_turns = CONNECT_ALONG_TURNS;
        own_clock_due = listen_alone = own_clock.kept;
        if (connect_along_turns || own_clock.kept) fhss.GoAlong(); else fhss.Wait();
        connect_state = CONNECT_STATE_LISTEN;
        rx_keys = RX_KEYS_UNPROVEN;
        link_state = LINK_STATE_RECEIVE;
    } else {
        listen_update();
    }

    link_task = LINK_TASK_RX_SEND_RX_SETUPDATA; // the first thing the Tx is told
}


void link_update_1hz(void)
{
    stats.Update1Hz();
}


void bind_update(void)
{
    powerup.Do();
    if (powerup.StartsBind()) bind.Start();
    if (!bind.IsInBind() && store_cycles) return; // first what is to be stored

    switch (bind.Do()) {
    case BIND_TASK_START:
        mode_auto_current = MODE_AUTO; // after the bind both ends start at the meeting point
        band_auto_current = SETUP_FREQUENCY_BAND_NUM;
        bind.ConfigForBind();
        rxclock_restart();
        fhss.SetToBind(Config.frame_rate_ms);
        leds.SetToBind();
        connect_state = CONNECT_STATE_LISTEN;
        link_state = LINK_STATE_RECEIVE;
        event_log.Add(EVENT_BIND);
        break;
    case BIND_TASK_END:
        doParamsStore = true;
        break;
    }
}


// once every cycle: as soon as all of it is here, or when none came in time
void link_cycle(void)
{
    cycle_taken = true;
    bool unsent = (link_state == LINK_STATE_TRANSMIT_WAIT); // the last answer never got out
    bool received = cycle_receive();
    antennas_update(received);
    // without a key a strong frame heard on the channel beside its own may be another link's: until there is a link only
    // those in step count
    if (connect_state == CONNECT_STATE_SYNC && !in_step && !crypto.PrivacyLevel()) received = false;
    cycle_clear(); // a frame counts once, also when the next cycle comes before the radio listens again
    bool late = hops_catch_up();
    connect_update(received);
    // the moment for an answer is gone, or the radio does not send any more: it would never listen again
    if ((late || unsent) && link_state == LINK_STATE_TRANSMIT) link_state = LINK_STATE_RECEIVE;
    if (link_state == LINK_STATE_RECEIVE || link_state == LINK_STATE_TRANSMIT) radios_idle();

    if (!connected()) {
        sender.Drop();
        rarq[LINK_LANE_A].Drop();
        rarq[LINK_LANE_B] = rarq[LINK_LANE_A];
        bond.Drop();
        if (Config.Bonded) stream.Break();
    }
    stream.may_round = Setup.Rx.MavRound;
    stream.Cycle(connected() && !bind.IsInBind(), rx_stream_wanted(), rx_link_data_max(), Config.frame_rate_ms);
    stats.bytes_transmitted.Add(stream.Sent());
    stats.bytes_received.Add(stream.Received());

    DECc(tick_1hz_cycles, Config.frame_rate_hz);
    if (!tick_1hz_cycles) link_update_1hz();
    if (!connected()) stats.Clear();

    bind_update();
    if (store_cycles && !--store_cycles) doParamsStore = true;

    link_move.Cycle(received, connected() && (rx_silent || stats.received_LQ_serial), link_time_known && !rx_silent);
    if (link_move.go && link_state == LINK_STATE_RECEIVE_WAIT) link_state = LINK_STATE_RECEIVE; // nothing goes out before
}


#endif // RX_CONNECT_H
