//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The Tx's end of the link: its frames, and the receivers' answers
//*******************************************************
// A frame goes:
//   transmit_prepare()       LINK_STATE_TRANSMIT: makes it, a STARTUP, a payload or an empty frame, one per lane, and
//                            loads it into the radio
//   transmit()               LINK_STATE_TRANSMIT_SEND, at the exact time: the radio only has to be told
// An answer comes:
//   radio_event()            reads it from the radio, checks it, and puts it in its receiver's slot
//   -> slot_receive()        opens it, right away: the first whole copy of it
//   -> receive_frame()       what it carries: data, a command's answer, an ack; or receive_hello(), the key exchange
//   cycle_receive()          tx_connect.h, before the next frame: the connections, then answers_update()
#ifndef TX_LINK_H
#define TX_LINK_H
#pragma once


uint8_t link_state;
uint8_t link_sent; // a bit per radio: its frame is out
uint16_t cycle_tick; // counts the cycle down, in sys ticks
uint16_t cycle_tstamp_us; // when it began
bool cycle_late; // the loop stood still, and the time of the cycle's frame has passed
uint8_t status_slot; // the receiver this cycle's frame is about: its reception, its command
tPortHold port_hold;
uint8_t acked_slots; // the receivers that have the payload in flight, a bit each

// what the cycle counted: bonded lanes are one receiver's, and the stats are the selected one's
bool lq_valid_counted;
uint8_t lq_serial_counted; // a bit per receiver


bool frame_ready; // the cycle's frame is made
bool frame_loaded; // and in the radio

bool sent_marked; // this cycle's frame is out
uint16_t sent_mark_us; // since then


//-------------------------------------------------------
// The Tx's frame
//-------------------------------------------------------

uint16_t tx_port_read(uint8_t* const data, uint16_t len_max) { return sx_serial.getbuf(data, len_max); }
void tx_port_write(uint8_t slot, uint8_t* const data, uint16_t len) { sx_serial.put_unpacked(slot, data, len); }
uint16_t tx_port_room(void) { return sx_serial.unpacked_room(); }

uint8_t tx_answer_data_max(void) { return share.Conf().cap - share.Conf().empty; }

// the most a cycle carries to one end
uint16_t tx_link_data_max(void) { return tx_answer_data_max() * link_frames(); }

uint8_t tx_read_payload(uint8_t* const payload, uint8_t len_max)
{
    return (stream.On()) ? stream.Read(payload, len_max) : sx_serial.getbuf(payload, len_max);
}


bool tx_stream_wanted(void) { return Config.RxCount <= 1 && !link_one_way(); }
bool link_packs(void) { return stream.On(); }


// the next payload once the last one is through: a command, or data from the serial port
void load_payload(bool lanes, bool one_way)
{
    if (link_task_stores()) return;
    uint8_t len_max = (one_way) ? share.Conf().cap : share.Limit();
    if (len_max > link_move.FrameLenMax()) len_max = link_move.FrameLenMax();
    if (sender.HasRest()) { // of the payload before
        sender.Load(lanes, len_max - frame_layout.empty, tx_read_payload);
        return;
    }

    bool cmd = (link_task != LINK_TASK_NONE);
    if (!sender.Free(lanes, cmd || move_wanted)) return;

    if (move_wanted) { // the link may not last without it
        sender.LoadCmd(lanes, move_load(sender.Data(LINK_LANE_A)));
        acked_slots = 0;
        return;
    }

    if (cmd) {
        // the changes of a multipoint link go to every receiver
        bool to_all = (Config.RxCount > 1 && (link_task == LINK_TASK_TX_SET_RX_PARAMS || link_task == LINK_TASK_TX_STORE_RX_PARAMS ||
                       link_task == LINK_TASK_TX_GET_RX_SETUPDATA_WRELOAD));
        sender.LoadCmd(lanes, pack_txcmd(sender.Data(LINK_LANE_A)), link_task_slot | ((to_all) ? LINK_HDR_TX_ALL : 0));
        link_task_sent = true;
        acked_slots = 0;
        return;
    }

    if (connected() && !one_way && channel_watch.Due()) {
        tTxCmdFrameSetChannels* f = (tTxCmdFrameSetChannels*)sender.Data(LINK_LANE_A);
        f->cmd = FRAME_CMD_SET_CHANNELS;
        sender.LoadCmd(lanes, sizeof(tTxCmdFrameSetChannels) + channel_watch.Pack(f->swap), status_slot | LINK_HDR_TX_ALL);
        acked_slots = 0;
        return;
    }

    for (uint8_t s = 0; Config.RxCount > 1 && s < Config.RxCount; s++) {
        if (!slot_connected(s) || !stream.StartDue(s)) continue;
        sender.Data(LINK_LANE_A)[0] = FRAME_CMD_START_STREAM;
        sender.LoadCmd(lanes, 1, s);
        stream.Ask(s);
        acked_slots = 0;
        return;
    }

    if (rx_update.On() && slot_connected(rx_selected)) { // before the data: it comes from the CLI, which waits for it
        uint8_t* data = sender.Data(LINK_LANE_A);
        uint8_t len = rx_update.Read(data + 1, len_max - frame_layout.empty - 1);
        if (len) {
            data[0] = FRAME_CMD_UPDATE_RX;
            sender.LoadCmd(lanes, 1 + len, rx_selected);
            acked_slots = 0;
            return;
        }
    }

    if (!connected() && !one_way) return;
    if (Config.RxCount <= 1 && rxslot[0].hold && !one_way) return; // of several receivers a slow one does not hold up the others

    if (sender.Load(lanes, len_max - frame_layout.empty, tx_read_payload, stream.On())) {
        if (!stream.On()) stats.bytes_transmitted.Add(sender.Len(LINK_LANE_A) + ((lanes) ? sender.Len(LINK_LANE_B) : 0));
        acked_slots = 0;
    }
}


// whom the frame is about: the receiver its command is for, else the connected ones in turn; and what of it goes in the
// link header
uint8_t choose_status_slot(bool startup)
{
    uint8_t header = 0;
    if (startup) {
        status_slot = link_task_slot;
    } else
    if (sender.Pending(LINK_LANE_A) && sender.Kind(LINK_LANE_A) == FRAME_KIND_CMD) {
        header = sender.Tag(LINK_LANE_A) & LINK_HDR_TX_ALL;
        status_slot = sender.Tag(LINK_LANE_A) & LINK_HDR_SLOT_MASK;
    } else
    if (Config.RxCount > 1) {
        for (uint8_t n = 0; n < Config.RxCount; n++) {
            uint8_t s = (status_slot + 1 + n) % Config.RxCount;
            if (slot_connected(s)) { status_slot = s; break; }
        }
    } else {
        status_slot = 0;
    }

    header |= status_slot << LINK_HDR_TX_SLOT_SHIFT;
    if (bond_single) header |= LINK_HDR_BOND_SINGLE;
    if (Config.RxCount > 3) header |= rarq[3].seq & LINK_HDR_TX_ACK_3_MASK;
    return header;
}


// a STARTUP with the session's keys, the same on both radios
bool prepare_startup(tFrame* const frame, bool one_way)
{
    uint8_t* data = frame_data(frame);
    frame->tx.kind = FRAME_KIND_PLAIN;
    data[0] = FRAME_CMD_GET_RX_SETUPDATA_STARTUP;
    uint64_t hello = (one_way) ? crypto.OneWayHello(Setup.OneWayCount) : rxslot[link_task_slot].hello;
    crypto.SealStartup(data + 1, link_task_slot, hello, fhss.Time_ms(), Config.StartupRandom);
    link_task_sent = true;
    rxslot[link_task_slot].asks = false;
    return frame_close(frame, LINK_LANE_A, 1 + CRYPTO_STARTUP_LEN + CRYPTO_PLAIN_MAC_LEN);
}


// false: there was one in this cycle already
bool prepare_frame(uint8_t antenna)
{
    bool lanes = tx_lanes(); // a frame per lane, or one on both radios while a channel is poor
    bool one_way = link_one_way(); // nobody acks: every frame a new payload
    bool startup = link_task_is_startup();

    stats.last_transmit_antenna = antenna;

    bool to_the_end = (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT || stream.On() || rx_update.On());
    sender.SetTries((one_way) ? 1 : link_tries(Config.Mode, to_the_end, Config.RxCount > 1, stats.FreshFrames()));
    if (!startup) load_payload(lanes, one_way);
    clock_cmds_update();

    stats.FrameSent(!sender.Pending(LINK_LANE_A) || !sender.arq[LINK_LANE_A].tries);

    uint8_t link_header = choose_status_slot(startup);
    if (net_on()) {
        net.Plan(startup, link_task_slot);
        if (net.plan.repeat) link_header |= LINK_HDR_TX_REPEAT;
    }
    tRxSlot* rs = &rxslot[status_slot];

    uint8_t lq_serial = stats.GetLQ_serial();
    if (Config.RxCount > 1) { // each receiver its own, as with the other fields of the status
        uint8_t lq = rs->lq_serial.GetLQ();
        lq_serial = (!slot_connected(status_slot)) ? 0 : (lq) ? lq : 1;
    }

    // what the answers may bring before the next frame would find no room there. Only transparent data is worth waiting for
    uint16_t answers_max = tx_link_data_max();
    bool hold = stream.Hold((Config.RxCount > 1) ? tx_answer_data_max() : answers_max);
    if (!stream.Packed() && Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT &&
        port_hold.Update(sx_serial.tx_room(), answers_max, Config.frame_rate_ms)) hold = true;

    bool ok = true;
    for (uint8_t lane = 0; lane < ((lanes) ? LINK_LANE_NUM : 1); lane++) {
        tFrame* frame = &outFrame[lane];
        frame->tx.antenna = rs->antenna;
        frame->tx.transmit_antenna = (lane == LINK_LANE_A) ? antenna : ANTENNA_2;
        frame->tx.rssi_u7 = rssi_u7_from_i8(rs->rssi);
        frame->tx.LQ_serial_u5 = lq_to_bits(lq_serial, 5);
        frame->tx.hold = hold;
        frame->tx.rx_silent = (one_way) ? 1 : 0;
        frame_set_acks(frame, rarq);
        frame_set_link_header(frame, link_header);
        if (net_on()) net.Put(frame);

        if (startup) return prepare_startup(frame, one_way);
        if (!frame_fill(frame, &sender, lane, rarq[lane].seq, FRAME_DATA_MAX, stream.Takes())) ok = false; // what was sent before goes again as it is
    }
    // no try for the ones that miss it: messages get only a few
    if (net_on() && frame_has_payload(&outFrame[LINK_LANE_A]) && !net.Reaches(slots_connected() & ~acked_slots)) sender.arq[LINK_LANE_A].NotSent();
    return ok;
}


bool out_lanes(void) { return tx_lanes() && outFrame[LINK_LANE_A].tx.kind != FRAME_KIND_PLAIN; }


void transmit_load(uint8_t antenna)
{
    if (bind.IsInBind()) {
        radio_load_frame(antenna, bind.Frame(), FRAME_TX_RX_LEN);
    } else {
        radio_load_out_frames(antenna, out_lanes());
    }
    frame_loaded = true;
}


// all that can be done before the frame's time. A radio that listens to the channel first would lose what is in it
void transmit_prepare(uint8_t antenna)
{
    rfpower.Update();
    radios_tune();
    if (bind.IsInBind()) {
        bind.MakeFrame();
        frame_ready = true;
    } else {
        frame_ready = prepare_frame(antenna);
    }
    frame_loaded = false;
    sent_marked = false;
    if (frame_ready && !cycle_late && !transmit_listens_first(antenna)) transmit_load(antenna);
    cycle_times.Made(micros16() - cycle_tstamp_us);
}


// sends what was prepared: its time on air, or 0 when the radios may not send now. Late it does not go: the receivers
// would take its end for that of a cycle in time
uint32_t transmit(uint8_t antenna)
{
    bool in_bind = bind.IsInBind();
    bool lanes = !in_bind && out_lanes();
    uint8_t len_a = (in_bind) ? FRAME_TX_RX_LEN : outFrame[LINK_LANE_A].len;
    uint8_t len_b = (lanes) ? outFrame[LINK_LANE_B].len : len_a;
    if (sysTasksWaiting() > 1) cycle_late = true; // a radio that hung, or its reset, took the time
    if (!frame_ready || cycle_late || !transmit_go(antenna, len_a, len_b)) { // the next cycle sends it, one way too
        if (!in_bind) out_frames_held(&sender, lanes);
        link_task_sent = false;
        return 0;
    }
    if (!frame_loaded) transmit_load(antenna);
    radio_send_loaded(antenna);
    if (in_bind) bind.Sent();
    return link_toa_us((len_a > len_b) ? len_a : len_b);
}


//-------------------------------------------------------
// The receivers' answers
//-------------------------------------------------------

void serial_heard(uint8_t rx) // the serial LQ: a cycle brought what was next
{
    if (lq_serial_counted & (1 << rx)) return;
    lq_serial_counted |= (1 << rx);
    rxslot[rx].lq_serial.Inc();
    if (rx == rx_selected) stats.serial_data_received.Inc();
}


void receive_frame(uint8_t slot, tFrame* const frame)
{
    tRxSlot* rs = &rxslot[slot];
    uint8_t rx = (Config.Bonded) ? 0 : slot; // the lanes are one receiver

    rs->ack = frame->rx.ack;
    rs->queued = frame->rx.queued * FRAME_QUEUED_UNIT;
    rs->blocked = (frame->rx.kind == FRAME_KIND_EMPTY && frame->rx.queued);
    rs->data = (frame->rx.kind == FRAME_KIND_DATA);
    if (Config.Bonded) {
        uint8_t link_header = frame_link_header(frame);
        bool single = (link_header & LINK_HDR_BOND_SINGLE) != 0;
        rs->single = single;
        rs->ack_b = (link_header >> LINK_HDR_RX_ACK_B_SHIFT) & ARQ_SEQ_MASK;
        if (single != bond_single_rx) {
            bond_single_rx = single;
            if (!single) rarq[BOND_LANE_B] = rarq[BOND_LANE_A]; // the lanes' payloads pair by their number
        }
    }

    rs = &rxslot[rx];
    rs->missed = frame->rx.missed;
    rs->hold = frame->rx.hold;
    rs->received_rssi = rssi_i8_from_u7(frame->rx.rssi_u7);
    rs->received_LQ_serial = lq_from_bits(frame->rx.LQ_serial_u5, 5);
    if (rx == rx_selected) {
        stats.received_antenna = frame->rx.antenna;
        stats.received_transmit_antenna = frame->rx.transmit_antenna;
        stats.received_rssi = rs->received_rssi;
        stats.received_LQ_link = lq_from_bits(frame->rx.LQ_link_u5, 5);
        stats.received_power_code = frame->rx.power_code;
        stats.received_LQ_serial = rs->received_LQ_serial;
    }

    stream.Heard(rx, frame->rx.kind == FRAME_KIND_DATA && frame->data_len, frame->rx.packed);

    bool is_cmd = (frame->rx.kind == FRAME_KIND_CMD);
    // the receiver has not heard yet that the lanes are one: what it still sends on lane B it will send behind lane A's
    if (Config.Bonded && slot == BOND_LANE_B && bond_single && !is_cmd) return;
    bool to_the_end = !is_cmd && (frame->rx.packed || Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT);
    bool is_new = false;
    if (is_cmd || (frame->rx.kind == FRAME_KIND_DATA && slot_connected(slot))) {
        is_new = rarq[slot].Payload(frame->rx.seq_no, to_the_end);
        if (rarq[slot].lost) { // the parsers know before the data after the gap gets to them
            mavlink.FrameLost(rx);
            msp.FrameLost();
        }
    }

    if (is_cmd) {
        if (is_new) {
            receive_command_answer(frame, slot);
            serial_heard(rx);
        }
        return;
    }

    if (!slot_connected(slot)) return;
    if (is_new) {
        if (Config.Bonded) {
            bond.Accepted(slot, frame->rx.seq_no, frame_data(frame), frame->data_len, frame->rx.packed);
        } else {
            tx_output(slot, frame_data(frame), frame->data_len, frame->rx.packed);
        }
    }
    if (is_new || frame->rx.kind == FRAME_KIND_EMPTY) serial_heard(rx);
}


// its signal: the stats keep the last frame heard, which can be another receiver's
void slot_stats_signal(uint8_t slot)
{
    tRxSlot* rs = &rxslot[slot];
    stats.last_antenna = rs->antenna;
    if (rs->antenna == ANTENNA_1) {
        stats.last_rssi1 = rs->rssi;
        stats.last_snr1 = rs->snr;
    } else {
        stats.last_rssi2 = rs->rssi;
        stats.last_snr2 = rs->snr;
    }
}


// a whole frame came in a slot, the first this cycle: true when it is of its receiver
bool slot_receive(uint8_t slot, tFrame* const frame)
{
    tRxSlot* rs = &rxslot[slot];
    uint8_t rx = (Config.Bonded) ? 0 : slot; // bonded lanes are one receiver, whose key is slot 0's

    uint32_t cycle = fhss.Cycle();
    if (net_on()) {
        cycle -= (frame_by(frame) >> NET_BY_AGE_SHIFT) & NET_BY_AGE_MASK;
        if (!net.New(slot, cycle)) return false;
    }

    uint8_t res = frame_open(frame, cycle, rx, (Config.Bonded) ? slot : 0);
    if (net_on() && res != FRAME_OPEN_BAD) net.Heard(slot, frame, cycle);
    switch (res) {
    case FRAME_OPEN_PLAIN:
        receive_hello(frame, rx);
        return true;
    case FRAME_OPEN_OK:
        receive_frame(slot, frame);
        rs->heard = true;
        rs->lq.Inc();
        if (rx == rx_selected && !lq_valid_counted) { stats.valid_frames_received.Inc(); lq_valid_counted = true; }
        return true;
    }
    event_log.FrameLocked();
    return false;
}


// after every slot: what the receivers have of what was sent, and how much they have to send. Several receivers are
// through with a payload once each connected one has it; bonded lanes hear their own acks
void answers_update(void)
{
    tRxSlot* rs = &rxslot[0];

    if (link_one_way()) { // the last payload goes a few times while there is no newer one
        if (sender.arq[LINK_LANE_A].tries >= ONE_WAY_TRIES && !link_task_stores()) sender.Drop();
        return;
    }

    bool any_heard = false;
    for (uint8_t s = 0; s < link_frames(); s++) if (rxslot[s].heard) any_heard = true;
    if (any_heard) share.Heard(rs->blocked, rs->queued, rs->data); else share.Missed();

    if (!connected() && !link_task_stores()) {
        sender.Drop();
        for (uint8_t s = 0; s < Config.RxCount; s++) if (rxslot[s].heard) sender.Skip(rxslot[s].ack);
        return;
    }

    if (Config.Bonded) {
        if (rs->heard) sender.Answer(LINK_LANE_A, sender.arq[LINK_LANE_A].Has(rs->ack)); else sender.NoAnswer(LINK_LANE_A);
        // lane B's ack comes on its own frame, or in the one frame's link header; as long as the receiver's frames do not
        // go as this end's do, it has not heard of the change and its ack may be an old one
        bool answered = (bond_single) ? (rs->heard && rs->single) : (rxslot[1].heard && !rxslot[1].single);
        uint8_t ack_b = (bond_single) ? rs->ack_b : rxslot[1].ack;
        if (answered) sender.Answer(LINK_LANE_B, sender.arq[LINK_LANE_B].Has(ack_b)); else sender.NoAnswer(LINK_LANE_B);
        if (rs->heard) sender.SkipIdle(rs->ack);

        // nothing left to be acked: the lane is good both ways
        if (!cycle_sent_us) return;
        if (bond_single) {
            bond_single_cycle(rs->heard && rs->single && !rs->missed && link_rx_status[ANTENNA_1] == RX_STATUS_VALID && link_rx_status[ANTENNA_2] == RX_STATUS_VALID);
        } else {
            bond_cycle(rs->heard && !sender.Pending(LINK_LANE_A), rxslot[1].heard && !sender.Pending(LINK_LANE_B));
        }
        return;
    }

    if (Config.RxCount <= 1) { // nothing heard, it may have it all the same
        if (rs->heard) sender.Answer(LINK_LANE_A, sender.arq[LINK_LANE_A].Has(rs->ack)); else sender.NoAnswer(LINK_LANE_A);
        if (rs->heard) sender.SkipIdle(rs->ack);
        return;
    }

    bool all_have_it = true;
    uint8_t waits_for = slots_connected() | ((link_task_stores()) ? store_slots : 0);
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (!(waits_for & (1 << s))) continue;
        if (rxslot[s].heard && sender.arq[LINK_LANE_A].Has(rxslot[s].ack)) acked_slots |= (1 << s);
        if (!(acked_slots & (1 << s))) all_have_it = false;
    }
    sender.Answer(LINK_LANE_A, all_have_it);
    for (uint8_t s = 0; s < Config.RxCount; s++) if (rxslot[s].heard) sender.SkipIdle(rxslot[s].ack);
}


// what the cycle tells of its channels, both ways
void channels_update(void)
{
    if (link_one_way() || bind.IsInBind()) return;

    if (connected() && cycle_sent_us) {
        bool both = fhss.TwoChannels();
        for (uint8_t a = 0; a < ((both) ? 2 : 1); a++) {
            bool ok = !both || Config.RxCount > 1 || link_rx_status[a] == RX_STATUS_VALID;
            if (Config.Bonded) {
                ok = ok && (rxslot[0].heard || rxslot[1].heard) && !(rxslot[0].missed & (1 << a));
            } else {
                for (uint8_t s = 0; s < Config.RxCount; s++) {
                    if (net_on() && !net.Expects(s)) continue;
                    if (slot_connected(s) && (!rxslot[s].heard || (rxslot[s].missed & (1 << a)))) ok = false;
                }
            }
            channel_watch.Cycle(fhss.List(a), fhss.CurrChannel(a), ok);
        }
    }

    tArqSender* arq = &sender.arq[LINK_LANE_A];
    if (arq->acked && sender.Kind(LINK_LANE_A) == FRAME_KIND_CMD && sender.Data(LINK_LANE_A)[0] == FRAME_CMD_SET_CHANNELS) {
        event_log.ChannelsChanged(channel_watch.Taken());
    }
}


//-------------------------------------------------------
// The radios
//-------------------------------------------------------

// the answer in a slot is the better of the antennas' copies: a valid one, else the stronger. True: this is it
bool slot_take(uint8_t slot, uint8_t antenna, uint8_t rx_status)
{
    tRxSlot* rs = &rxslot[slot];
    int8_t rssi = radio_rssi(antenna);
    if (rx_status < rs->rx_status || (rx_status == rs->rx_status && rssi <= rs->rssi)) return false;
    rs->rx_status = rx_status;
    rs->antenna = antenna;
    rs->rssi = rssi;
    rs->snr = radio_snr(antenna);
    return true;
}


// the slot of an answer that could not be read: the one whose time it is
uint8_t slot_from_time(void)
{
    if (Config.RxCount <= 1) return 0;
    uint16_t elapsed_ms = Config.frame_rate_ms - cycle_tick; // 1 ms ticks
    if (elapsed_ms + Config.SlotPeriod_ms / 2 < Config.FirstReplyEnd_ms) return 0;
    uint16_t slot = (elapsed_ms + Config.SlotPeriod_ms / 2 - Config.FirstReplyEnd_ms) / Config.SlotPeriod_ms;
    return (slot < Config.RxCount) ? slot : Config.RxCount - 1;
}


// an answer is in the radio. Returns whether the radio has to listen on: for the next receiver's, or because this was
// nobody's, and the one it waits for may still come
bool read_frame(uint8_t antenna)
{
    if (bind.IsInBind()) { // one receiver binds; both radios read into the one bind frame: a valid one stays
        if (rxslot[0].rx_status == RX_STATUS_VALID) return false;
        uint8_t rx_status = bind.ReadFrame(antenna, false);
        slot_take(0, antenna, rx_status);
        if (rx_status > link_rx_status[antenna]) link_rx_status[antenna] = rx_status;
        rxslot[0].heard = (rx_status == RX_STATUS_VALID);
        return false;
    }

    tFrame* frame = in_frame(antenna);
    uint8_t len = radio_read_frame(antenna, FRAME_AIR(frame), FRAME_LEN_MAX);
    bool valid = frame_check(frame, len);
#ifdef TLRS_TEST_LOSS // bench builds only: so many of 100 frames count as broken
    if (rand() % 100 < TLRS_TEST_LOSS) valid = false;
#endif
    radio_read_signal(antenna); // also when the frame is bad
    if (net_on() && !valid && !frame->status.from_rx && frame_whole(frame, len)) return true; // this end's own, repeated
    if (net_on() && valid) net.Signal(((frame_by(frame)) ? frame_by(frame) : frame_link_header(frame)) & NET_BY_WHO_MASK, radio_rssi(antenna));
    if (!valid) event_log.FrameBroken();

    // its slot is in the link header, or told by the time when it could not be read; bonded radios: the antenna is
    // the lane, unless the frame says that one went out on both
    uint8_t slot = 0;
    if (Config.Bonded) {
        bool single = (valid) ? (frame_link_header(frame) & LINK_HDR_BOND_SINGLE) : bond_single;
        if (!single) slot = (antenna == ANTENNA_1) ? BOND_LANE_A : BOND_LANE_B;
    } else if (Config.LinkHeader) {
        slot = (valid) ? (frame_link_header(frame) & LINK_HDR_RX_SLOT_MASK) : slot_from_time();
        if (slot >= Config.RxCount) slot = Config.RxCount - 1;
        if (net_on() && !valid) slot = net.Whose(slot);
    }
    bool more = (net_on() || slot + 1 < Config.RxCount);

    bool first = (rxslot[slot].rx_status != RX_STATUS_VALID);
    if (valid && first) {
        if (more) radio_listen(antenna); // it comes while this one is opened
        if (!slot_receive(slot, frame)) return !more;
        uint16_t mark_us = radio_mark_us[antenna];
        if (!slot && sent_marked) cycle_times.Answer(mark_us - sent_mark_us - radio_toa_us(antenna, frame->len),
                                      Config.frame_rate_ms * 1000 - (uint16_t)(mark_us - cycle_tstamp_us));
        cycle_times.Read(micros16() - mark_us);
    }
    if (valid) ant_lq[antenna].Inc();
    uint8_t rx_status = (valid) ? RX_STATUS_VALID : RX_STATUS_INVALID;
    slot_take(slot, antenna, rx_status);
    if (rx_status > link_rx_status[antenna]) link_rx_status[antenna] = rx_status;
    return more && !(valid && first);
}


void radio_event(uint8_t antenna)
{
    uint8_t ev = radio_event_take(antenna);
    if (!ev) return;

    if (link_state == LINK_STATE_TRANSMIT_WAIT && (ev & RADIO_EVENT_SENT)) {
        sent_marked = true;
        sent_mark_us = radio_mark_us[antenna];
        link_sent |= (1 << antenna);
        if (!Config.TransmitBoth || link_sent == 0x03) link_state = LINK_STATE_RECEIVE;
        return;
    }

    if (link_state != LINK_STATE_RECEIVE_WAIT) return; // nothing should come, and the next cycle starts anew

    // another link's: the answer may still come
    if (!(ev & RADIO_EVENT_FRAME) || read_frame(antenna)) radio_listen(antenna);
}


#endif // TX_LINK_H
