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
//   prepare_frame()          LINK_STATE_TRANSMIT: a STARTUP, a payload or an empty frame, one per lane
//   transmit()               LINK_STATE_TRANSMIT_SEND, at the exact time
// An answer comes:
//   radio_event()            reads it from the radio, checks it, and puts it in its receiver's slot
//   cycle_receive()          tx_connect.h, before the next frame: handle_receive() per slot, then answers_update()
//   -> receive_frame()       what it carries: data, a command's answer, an ack; or receive_hello(), the key exchange
#ifndef TX_LINK_H
#define TX_LINK_H
#pragma once


uint8_t link_state;
uint8_t link_sent; // a bit per radio: its frame is out
uint16_t cycle_tick; // counts the cycle down, in sys ticks
uint8_t status_slot; // the receiver this cycle's frame is about: its reception, its command
uint8_t acked_slots; // the receivers that have the payload in flight, a bit each

// what the cycle counted: bonded lanes are one receiver's, and the stats are the selected one's
bool lq_valid_counted;
uint8_t lq_serial_counted; // a bit per receiver


bool link_one_way(void) { return (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF); }


// With several receivers their answers follow one another through the same radio: each is copied out of its buffer.
// They are half a cycle long at most
#define SLOT_FRAME_LEN_MAX  ((FRAME_LEN_MAX < FRAME_TX_RX_LEN_FLRC) ? FRAME_LEN_MAX : FRAME_TX_RX_LEN_FLRC)

uint8_t slot_frames[RX_SLOT_NUM][2 + SLOT_FRAME_LEN_MAX];

tFrame* slot_frame(uint8_t slot)
{
    return (Config.RxCount > 1) ? (tFrame*)slot_frames[slot] : in_frame(rxslot[slot].antenna);
}


//-------------------------------------------------------
// The Tx's frame
//-------------------------------------------------------

uint8_t tx_read_payload(uint8_t* const payload, uint8_t len_max) { return sx_serial.getbuf(payload, len_max); }


// the next payload once the last one is through: a command, or data from the serial port
void load_payload(bool lanes, bool one_way)
{
    bool cmd = link_task_cmd_due();
    if (!sender.Free(lanes, cmd)) return;

    if (cmd) {
        // the changes of a multipoint link go to every receiver
        bool to_all = (Config.RxCount > 1 && (link_task == LINK_TASK_TX_SET_RX_PARAMS || link_task == LINK_TASK_TX_STORE_RX_PARAMS));
        sender.LoadCmd(lanes, pack_txcmd(sender.Data(LINK_LANE_A)), link_task_slot | ((to_all) ? LINK_HDR_TX_ALL : 0));
        link_task_sent = true;
        acked_slots = 0;
        return;
    }

    if (link_restart_cnt) return; // no data into the last frames before a link restart, it would be lost

    if (rx_update.On() && slot_connected(rx_selected)) { // before the data: it comes from the CLI, which waits for it
        uint8_t* data = sender.Data(LINK_LANE_A);
        uint8_t len = rx_update.Read(data + 1, share.Limit() - frame_layout.empty - 1);
        if (len) {
            data[0] = FRAME_CMD_UPDATE_RX;
            sender.LoadCmd(lanes, 1 + len, rx_selected);
            acked_slots = 0;
            return;
        }
    }

    if (!connected() && !one_way) return;

    uint8_t data_max = ((one_way) ? share.Conf().cap : share.Limit()) - frame_layout.empty;
    if (sender.Load(lanes, data_max, tx_read_payload)) {
        stats.bytes_transmitted.Add(sender.Len(LINK_LANE_A) + ((lanes) ? sender.Len(LINK_LANE_B) : 0));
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
void prepare_startup(tFrame* const frame, bool one_way)
{
    uint8_t* data = frame_data(frame);
    frame->tx.kind = FRAME_KIND_PLAIN;
    data[0] = FRAME_CMD_GET_RX_SETUPDATA_STARTUP;
    crypto.SealStartup(data + 1, link_task_slot, (one_way) ? CRYPTO_HELLO_ONE_WAY : rxslot[link_task_slot].hello,
                       Config.StartupRandom, Config.BindRandom);
    frame_close(frame, LINK_LANE_A, 1 + CRYPTO_STARTUP_LEN);
    link_task_sent = true;
}


void prepare_frame(uint8_t antenna)
{
    bool lanes = tx_lanes(); // a frame per lane, or one on both radios while a channel is poor
    bool one_way = link_one_way(); // nobody acks: every frame a new payload
    bool startup = link_task_is_startup();

    stats.last_transmit_antenna = antenna;

    bool to_the_end = (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT || rx_update.On());
    sender.SetTries((one_way) ? 1 : link_tries(Config.Mode, to_the_end, Config.RxCount > 1 || lanes, stats.FreshFrames()));
    if (!startup) load_payload(lanes, one_way);

    stats.FrameSent(!sender.Pending(LINK_LANE_A) || !sender.arq[LINK_LANE_A].tries);

    uint8_t link_header = choose_status_slot(startup);
    tRxSlot* rs = &rxslot[status_slot];

    // the hop index of one band; with two the bands take turns, by chance
    uint8_t fhss_band = (Config.IsDualBand) ? fhss_band_next() : 0;
    uint8_t fhss_index = fhss.CurrI((fhss_band) ? ANTENNA_2 : ANTENNA_1);

    uint8_t lq_serial = stats.GetLQ_serial();
    if (Config.RxCount > 1) { // each receiver its own, as with the other fields of the status
        uint8_t lq = rs->lq_serial.GetLQ();
        lq_serial = (!slot_connected(status_slot)) ? 0 : (lq) ? lq : 1;
    }

    for (uint8_t lane = 0; lane < ((lanes) ? LINK_LANE_NUM : 1); lane++) {
        tFrame* frame = &outFrame[lane];
        frame->tx.antenna = rs->antenna;
        frame->tx.transmit_antenna = (lane == LINK_LANE_A) ? antenna : ANTENNA_2;
        frame->tx.rssi_u7 = rssi_u7_from_i8(rs->rssi);
        frame->tx.LQ_serial = lq_serial;
        frame->tx.fhss_index_band = fhss_band;
        frame->tx.fhss_index = fhss_index;
        frame->tx.rx_silent = (one_way) ? 1 : 0;
        frame_set_acks(frame, rarq);
        frame_set_link_header(frame, link_header);

        if (startup) {
            prepare_startup(frame, one_way);
            return;
        }
        frame_fill(frame, &sender, lane, rarq[lane].seq, FRAME_DATA_MAX); // what was sent before goes again as it is
    }
}


bool out_lanes(void) { return tx_lanes() && outFrame[LINK_LANE_A].tx.kind != FRAME_KIND_PLAIN; }


// sends what was prepared: its time on air, or 0 when the radios may not send now
uint32_t transmit(uint8_t antenna)
{
    if (bind.IsInBind()) {
        if (!transmit_go(antenna, FRAME_TX_RX_LEN, FRAME_TX_RX_LEN)) return 0;
        radio_send_frame(antenna, &txBindFrame, FRAME_TX_RX_LEN);
        return link_toa_us(FRAME_TX_RX_LEN);
    }

    bool lanes = out_lanes();
    uint8_t len_a = outFrame[LINK_LANE_A].len;
    uint8_t len_b = (lanes) ? outFrame[LINK_LANE_B].len : len_a;
    if (!transmit_go(antenna, len_a, len_b)) { // the next cycle sends it, one way too
        out_frames_held(&sender, lanes);
        link_task_sent = false;
        return 0;
    }
    radio_send_out_frames(antenna, lanes);
    return link_toa_us((len_a > len_b) ? len_a : len_b);
}


//-------------------------------------------------------
// The receivers' answers
//-------------------------------------------------------

void receive_frame(uint8_t slot, tFrame* const frame)
{
    tRxSlot* rs = &rxslot[slot];
    uint8_t rx = (Config.Bonded) ? 0 : slot; // the lanes are one receiver

    rs->ack = frame->rx.ack;
    rs->queued = frame->rx.queued * FRAME_QUEUED_UNIT;
    rs->blocked = (frame->rx.kind == FRAME_KIND_EMPTY && frame->rx.queued);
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
    rs->received_rssi = rssi_i8_from_u7(frame->rx.rssi_u7);
    rs->received_LQ_serial = frame->rx.LQ_serial;
    if (rx == rx_selected) {
        stats.received_antenna = frame->rx.antenna;
        stats.received_transmit_antenna = frame->rx.transmit_antenna;
        stats.received_rssi = rs->received_rssi;
        stats.received_LQ_link = frame->rx.LQ_link;
        stats.received_power_code = frame->rx.power_code;
        stats.received_LQ_serial = frame->rx.LQ_serial;
    }

    bool is_cmd = (frame->rx.kind == FRAME_KIND_CMD);
    bool is_new = false;
    if (is_cmd || (frame->rx.kind == FRAME_KIND_DATA && slot_connected(slot))) {
        is_new = rarq[slot].Payload(frame->rx.seq_no);
        if (rarq[slot].lost) { // the parsers know before the data after the gap gets to them
            mavlink.FrameLost(rx);
            msp.FrameLost();
        }
    }

    if (is_cmd) {
        if (is_new) receive_command_answer(frame, slot);
        return;
    }

    if (!slot_connected(slot)) return;
    if (is_new) {
        if (Config.Bonded) {
            bond.Accepted(slot, frame->rx.seq_no, frame_data(frame), frame->data_len);
        } else {
            sx_serial.putbuf_from(slot, frame_data(frame), frame->data_len);
        }
        stats.bytes_received.Add(frame->data_len);
    }
    if ((is_new || frame->rx.kind == FRAME_KIND_EMPTY) && !(lq_serial_counted & (1 << rx))) {
        lq_serial_counted |= (1 << rx);
        rs->lq_serial.Inc();
        if (rx == rx_selected) stats.serial_data_received.Inc();
    }
}


// what came in a slot this cycle: true for a frame of its receiver
bool handle_receive(uint8_t slot)
{
    tRxSlot* rs = &rxslot[slot];
    if (rs->rx_status == RX_STATUS_NONE) return false;

    if (bind.IsInBind()) {
        bind.handle_receive(rs->antenna, rs->rx_status);
        return (rs->rx_status == RX_STATUS_VALID);
    }

    if (slot == rx_selected) { // its signal: the stats keep the last frame heard, which can be another receiver's
        stats.last_antenna = rs->antenna;
        if (rs->antenna == ANTENNA_1) {
            stats.last_rssi1 = rs->rssi;
            stats.last_snr1 = rs->snr;
        } else {
            stats.last_rssi2 = rs->rssi;
            stats.last_snr2 = rs->snr;
        }
    }

    if (rs->rx_status != RX_STATUS_VALID) return false;

    tFrame* frame = slot_frame(slot);
    uint8_t rx = (Config.Bonded) ? 0 : slot; // bonded lanes are one receiver, whose key is slot 0's
    switch (frame_open(frame, rx, (Config.Bonded) ? slot : 0)) {
    case FRAME_OPEN_PLAIN:
        receive_hello(frame, rx);
        return false;
    case FRAME_OPEN_OK:
        receive_frame(slot, frame);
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
        if (sender.arq[LINK_LANE_A].tries >= ONE_WAY_TRIES) sender.Drop();
        return;
    }

    bool any_heard = false;
    for (uint8_t s = 0; s < link_frames(); s++) if (rxslot[s].heard) any_heard = true;
    if (any_heard) share.Heard(rs->blocked, rs->queued); else share.Missed();

    if (!connected()) {
        sender.Drop();
        for (uint8_t s = 0; s < Config.RxCount; s++) if (rxslot[s].heard) sender.Skip(rxslot[s].ack);
        return;
    }

    if (Config.Bonded) {
        sender.Answer(LINK_LANE_A, rs->heard && sender.arq[LINK_LANE_A].Has(rs->ack));
        // lane B's ack comes on its own frame, or in the one frame's link header; as long as the receiver's frames do not
        // go as this end's do, it has not heard of the change and its ack may be an old one
        bool answered = (bond_single) ? (rs->heard && rs->single) : (rxslot[1].heard && !rxslot[1].single);
        uint8_t ack_b = (bond_single) ? rs->ack_b : rxslot[1].ack;
        if (answered) sender.Answer(LINK_LANE_B, sender.arq[LINK_LANE_B].Has(ack_b)); else sender.NoAnswer(LINK_LANE_B);

        if (!bond_single) { // nothing left to be acked: the lane is good both ways
            if (!sender.Pending(LINK_LANE_A)) lane_ack_lq[0].Inc();
            if (!sender.Pending(LINK_LANE_B)) lane_ack_lq[1].Inc();
        }
        return;
    }

    bool all_have_it = true;
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (!slot_connected(s)) continue;
        if (rxslot[s].heard && sender.arq[LINK_LANE_A].Has(rxslot[s].ack)) acked_slots |= (1 << s);
        if (!(acked_slots & (1 << s))) all_have_it = false;
    }
    sender.Answer(LINK_LANE_A, all_have_it);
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
    uint16_t elapsed_ms = SYSTICK_DELAY_MS(Config.frame_rate_ms) - cycle_tick; // 1 ms ticks
    if (elapsed_ms + Config.SlotPeriod_ms / 2 < Config.FirstReplyEnd_ms) return 0;
    uint16_t slot = (elapsed_ms + Config.SlotPeriod_ms / 2 - Config.FirstReplyEnd_ms) / Config.SlotPeriod_ms;
    return (slot < Config.RxCount) ? slot : Config.RxCount - 1;
}


// an answer is in the radio: it is read now, and opened before the next frame. Returns the slot it is of
uint8_t read_frame(uint8_t antenna)
{
    uint8_t rx_status = RX_STATUS_INVALID;
    uint8_t slot = 0;

    if (bind.IsInBind()) { // one receiver binds; both radios read into the one bind frame: a valid one stays
        if (rxslot[0].rx_status == RX_STATUS_VALID) return 0;
        rx_status = bind.do_receive(antenna, false);
        slot_take(0, antenna, rx_status);
    } else {
        tFrame* frame = in_frame(antenna);
        uint8_t len = radio_read_frame(antenna, FRAME_AIR(frame), FRAME_LEN_MAX);
        bool valid = frame_check(frame, len);
        radio_read_signal(antenna); // also when the frame is bad
        if (valid) {
            rx_status = RX_STATUS_VALID;
            ant_lq[antenna].Inc();
        } else {
            event_log.FrameBroken();
        }

        // its slot is in the link header, or told by the time when it could not be read; bonded radios: the antenna is
        // the lane, unless the frame says that one went out on both
        if (Config.Bonded) {
            bool single = (valid) ? (frame_link_header(frame) & LINK_HDR_BOND_SINGLE) : bond_single;
            if (!single) slot = (antenna == ANTENNA_1) ? BOND_LANE_A : BOND_LANE_B;
        } else if (Config.LinkHeader) {
            slot = (valid) ? (frame_link_header(frame) & LINK_HDR_RX_SLOT_MASK) : slot_from_time();
            if (slot >= Config.RxCount) slot = Config.RxCount - 1;
        }

        if (slot_take(slot, antenna, rx_status) && valid && Config.RxCount > 1) memcpy(slot_frames[slot], frame, 2 + len);
    }

    if (rx_status > link_rx_status[antenna]) link_rx_status[antenna] = rx_status;
    return slot;
}


void radio_event(uint8_t antenna)
{
    uint8_t ev = radio_event_take(antenna);
    if (!ev) return;

    if (link_state == LINK_STATE_TRANSMIT_WAIT && (ev & RADIO_EVENT_SENT)) {
        link_sent |= (1 << antenna);
        if (!Config.TransmitBoth || link_sent == 0x03) link_state = LINK_STATE_RECEIVE;
        return;
    }

    if (link_state != LINK_STATE_RECEIVE_WAIT) return; // nothing should come, and the next cycle starts anew

    if (ev & RADIO_EVENT_FRAME) {
        if (read_frame(antenna) + 1 < Config.RxCount) radio_listen(antenna); // the next receiver's answer is coming
        return;
    }

    radio_listen(antenna); // it was another link's: the answer may still come
}


#endif // TX_LINK_H
