//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The receiver's end of the link: the Tx's frames and commands, and the answers
//*******************************************************
// A frame comes:
//   radio_event()            reads it from the radio, checks it and sets the clock by it
//   cycle_receive()          rx_connect.h, RX_ANSWER_US after its end: handle_receive() or handle_receive_none() per lane
//   -> receive_frame()       what it carries: data, a command, an ack; or receive_startup(), the key exchange
// The answer goes:
//   answer()                 the loop, right after that
//   -> prepare_frame()       a payload or an empty frame, one per lane; or prepare_hello(), the key exchange
#ifndef RX_LINK_H
#define RX_LINK_H
#pragma once


uint8_t link_state;
uint8_t link_sent; // a bit per radio: its frame is out

tLinkSender sender; // what goes up: lane A, and lane B of bonded radios
tArqReceiver rarq[LINK_LANE_NUM]; // what came down
tShareRx share;
tBondReorder bond; // the Tx's lanes, put out in order

bool rx_silent; // the Tx's last frame said Downlink off; frames keep saying it, so nothing is stored
uint8_t rx_silent_missed[LINK_LANE_NUM]; // frames missed in a row where the Tx sends one way

typedef enum {
    RX_KEYS_UNPROVEN = 0, // the frames do not open: this end's keys are old, or the Tx is another's. It hops along, silent
    RX_KEYS_ASKED, // a STARTUP proved the Tx, the keys are to come
    RX_KEYS_GOOD,
} RX_KEYS_ENUM;

uint8_t rx_keys; // what the Tx's frames proved since this end listens, RX_KEYS_ENUM
bool bond_single_rx; // bonded radios: the Tx's last frame said one frame goes out on both; mirrored in the answers

// bonded lanes bring two frames a cycle: the LQ counts the cycle once
bool lq_valid_counted, lq_serial_counted;
uint8_t heard_len; // of the cycle's frame, 0: none


bool rx_lanes(void) { return Config.Bonded && !bond_single_rx; }


//-------------------------------------------------------
// The serial side
//-------------------------------------------------------

tFifo<uint8_t, 512> loop_fifo; // Rx Test loopback: what came down waits here to go back up

// the data a cycle carries, for the autopilot's flow control: up it is what the last answers had room for, on average,
// and at most a whole cycle's when the other end has none
uint16_t link_data_up_x8;


uint16_t rx_link_data_up(void) { return link_data_up_x8 / 8; }

uint16_t rx_link_data_max(void) { return (share.Conf().cap - share.Conf().empty) * ((rx_lanes()) ? 2 : 1); }


// what came down goes out of the serial port, or back up with the loopback test
void rx_output(uint8_t* const data, uint8_t len)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) {
        loop_fifo.PutBuf(data, len);
    } else {
        sx_serial.putbuf(data, len);
    }
}


// the data to send up: from the serial port, or what came down with the loopback test
uint8_t rx_read_payload(uint8_t* const payload, uint8_t len_max)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) {
        sx_serial.discard();
        return loop_fifo.GetBuf(payload, len_max);
    }
    return sx_serial.getbuf(payload, len_max);
}


uint16_t rx_payload_waiting(void)
{
    if (!connected()) return 0;
    return (Setup.Rx.Test == RX_TEST_LOOPBACK) ? loop_fifo.Available() : sx_serial.queued();
}


//-------------------------------------------------------
// The Tx's commands
//-------------------------------------------------------

uint8_t link_task;
uint8_t link_log_page; // of the event log, for the Tx
bool link_hello; // the Tx has to name this receiver's random before its keys count: tell it
bool doParamsStore;
bool doLinkRestart; // Mode = auto: the link restarts with mode_auto_current
bool link_restart_after_ack; // the answer naming the new mode went out: restart once the Tx has it


void link_task_init(void)
{
    link_task = LINK_TASK_NONE;
    link_hello = false;
    doParamsStore = false;
    doLinkRestart = false;
    link_restart_after_ack = false;
    mode_auto_pending = MODE_AUTO;
}


bool frame_for_me(tFrame* const frame) // the receiver its command and the reception it reports are for
{
    return !Config.LinkHeader || ((frame_link_header(frame) >> LINK_HDR_TX_SLOT_SHIFT) & LINK_HDR_SLOT_MASK) == Config.RxSlot;
}


void receive_command(tFrame* const frame)
{
    uint8_t* data = frame_data(frame);

    // with several receivers a command is for one of them, or for all with the settings of the one it names
    bool for_me = frame_for_me(frame);
    if (!for_me && !(frame_link_header(frame) & LINK_HDR_TX_ALL)) return;

    switch (data[0]) {
    case FRAME_CMD_SET_RX_PARAMS:
        unpack_txcmdframe_setrxparams(data, for_me); // the others take the common ones
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        return;
    case FRAME_CMD_STORE_RX_PARAMS:
        doParamsStore = true;
        return;
    }

    if (!for_me) return;
    switch (data[0]) {
    case FRAME_CMD_GET_RX_SETUPDATA:
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break;
    case FRAME_CMD_GET_RX_SETUPDATA_WRELOAD:
        setup_reload();
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break;
    case FRAME_CMD_GET_RX_LOG:
        link_log_page = data[1];
        link_task = LINK_TASK_RX_SEND_LOG;
        break;
    case FRAME_CMD_UPDATE_RX:
        link_task = LINK_TASK_NONE; // no data frames come meanwhile to tell that the Tx has its answer
        rx_update.Put(data + 1, frame->data_len - 1);
        break;
    case FRAME_CMD_SET_LINK: {
        // Mode = auto: the mode and band to restart with; the answer names them, the restart waits for the Tx to have
        // the answer; a band or mode this receiver cannot run is not taken, and the answer says none
        uint8_t mode = data[1];
        uint8_t band = data[2];
        bool band_ok = (band == Config.Band1) || (band == Config.Band2);
        if (Config.ModeAuto && band_ok && mode < MODE_AUTO && (mode_mask_for_band(band, Config.Region, Config.CustomSpanKHz) & (1 << mode))) {
            mode_auto_pending = mode;
            band_auto_pending = band;
        } else {
            mode_auto_pending = MODE_AUTO;
        }
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break; }
    }
}


// the Tx's STARTUP with the session's keys: false when it is not from the Tx or for another receiver, and when a link
// may not live on it
bool receive_startup(tFrame* const frame)
{
    uint8_t* data = frame_data(frame);
    if (data[0] != FRAME_CMD_GET_RX_SETUPDATA_STARTUP || frame->data_len != 1 + CRYPTO_STARTUP_LEN) return false;

    switch (crypto.OpenStartup(data + 1, (Config.LinkHeader) ? Config.RxSlot : 0, connected())) {
    case CRYPTO_STARTUP_ASK:
        link_hello = true;
        if (connected()) return false; // it can be a recorded one
        rx_keys = RX_KEYS_ASKED;
        return true;
    case CRYPTO_STARTUP_SAME:
    case CRYPTO_STARTUP_NEW_KEYS:
        Config.SessionRandom = crypto.SessionRandom(); // only for reporting
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        sender.Drop(); // the Tx gave the link up, this end may not have: no STARTUP acks what is in flight, it would wait for ever
        rx_keys = RX_KEYS_GOOD;
        return true;
    case CRYPTO_STARTUP_REFUSED:
        if (Config.RxCount == 1) event_log.FrameLocked(); // with more it can be another receiver's
        break;
    }
    return !connected(); // it tells the hop index as good as one that does not open
}


//-------------------------------------------------------
// The answer
//-------------------------------------------------------

void set_transmit_status(tFrame* const frame, uint8_t antenna)
{
    frame->rx.antenna = stats.last_antenna;
    frame->rx.transmit_antenna = antenna;
    frame->rx.rssi_u7 = rssi_u7_from_i8(stats.GetLastRssi());
    frame->rx.LQ_link = stats.GetLQ_link();
    frame->rx.LQ_serial = stats.GetLQ_serial();
    frame->rx.power_code = rfpower.Code();
    frame->rx.queued = 0;

    uint8_t link_header = Config.RxSlot & LINK_HDR_RX_SLOT_MASK;
    if (Config.Bonded && bond_single_rx) {
        link_header |= LINK_HDR_BOND_SINGLE | (rarq[LINK_LANE_B].seq << LINK_HDR_RX_ACK_B_SHIFT);
    }
    frame_set_link_header(frame, link_header);
}


// the random the Tx's next STARTUP has to name
void prepare_hello(uint8_t antenna)
{
    tFrame* frame = &outFrame[LINK_LANE_A];
    uint32_t noise[4] = { micros16(), millis32(), device_random(), (uint32_t)stats.GetLastRssi() ^ ((uint32_t)stats.GetLastSnr() << 8) };
    uint64_t hello = crypto.Hello(noise);

    set_transmit_status(frame, antenna);
    frame->rx.kind = FRAME_KIND_PLAIN;
    frame_data(frame)[0] = FRAME_CMD_RX_HELLO;
    memcpy(frame_data(frame) + 1, &hello, 8);
    frame_close(frame, LINK_LANE_A, 1 + 8);
    link_hello = false;
}


void prepare_frame(uint8_t antenna)
{
    bool lanes = rx_lanes(); // a frame per lane, as the Tx runs them

    stats.last_transmit_antenna = antenna;

    if (link_restart_after_ack && sender.arq[LINK_LANE_A].acked) { // the Tx has the answer naming the new mode: restart with it
        link_restart_after_ack = false;
        doLinkRestart = true;
    }

    uint8_t data_room = share.Room() - frame_layout.empty;
    uint8_t data_max = share.Limit() - frame_layout.empty;
    link_data_up_x8 += data_max * ((lanes) ? 2 : 1) - link_data_up_x8 / 8;

    // the Tx alone hears it, whatever the number of receivers
    sender.SetTries(link_tries(Config.Mode, Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT, lanes, stats.FreshFrames()));

    if (sender.arq[LINK_LANE_A].acked) rx_update.Arrived(sender.Tag(LINK_LANE_A));

    if (sender.Free(lanes)) {
        if (link_task == LINK_TASK_RX_SEND_RX_SETUPDATA) {
            sender.LoadCmd(lanes, pack_rxcmdframe_rxsetupdata(sender.Data(LINK_LANE_A)));
            if (mode_auto_pending != MODE_AUTO) link_restart_after_ack = true;
        } else
        if (link_task == LINK_TASK_RX_SEND_LOG) {
            tRxCmdFrameRxLog log;
            log.cmd = FRAME_CMD_RX_LOG;
            uint8_t len = event_log.Page(&log, link_log_page);
            memcpy(sender.Data(LINK_LANE_A), &log, len);
            sender.LoadCmd(lanes, len);
        } else
        if (connected() && rx_update.StatusDue()) {
            uint8_t* data = sender.Data(LINK_LANE_A);
            tUpdateStatus status = rx_update.TakeStatus();
            data[0] = FRAME_CMD_RX_UPDATE;
            memcpy(data + 1, &status, sizeof(status));
            sender.LoadCmd(lanes, 1 + sizeof(status), status.state);
        } else
        if (doLinkRestart) { // no data into the last frame before the link restarts, it would be lost
        } else
        if (connected()) {
            if (sender.Load(lanes, data_max, rx_read_payload)) {
                stats.bytes_transmitted.Add(sender.Len(LINK_LANE_A) + ((lanes) ? sender.Len(LINK_LANE_B) : 0));
            }
        } else
        if (serial_data_old()) {
            sx_serial.discard();
        }
    }

    // what the ground has to leave room for: a payload that does not fit now, else what waits
    bool pending = sender.Pending(LINK_LANE_A);
    bool fits = sender.Fits(LINK_LANE_A, data_room);
    uint16_t queued = rx_payload_waiting();
    if (pending && !fits) {
        queued = sender.Len(LINK_LANE_A);
    } else
    if (!pending && queued > share.Conf().half - frame_layout.empty) {
        queued = share.Conf().half - frame_layout.empty;
    }
    queued = (queued + FRAME_QUEUED_UNIT - 1) / FRAME_QUEUED_UNIT;
    if (queued > FRAME_QUEUED_MAX) queued = FRAME_QUEUED_MAX;
    share.Told(queued * FRAME_QUEUED_UNIT);

    stats.FrameSent(!pending || (fits && !sender.arq[LINK_LANE_A].tries));

    for (uint8_t lane = 0; lane < ((lanes) ? LINK_LANE_NUM : 1); lane++) {
        tFrame* frame = &outFrame[lane];
        set_transmit_status(frame, (lane == LINK_LANE_A) ? antenna : ANTENNA_2);
        frame->rx.queued = queued;
        frame_fill(frame, &sender, lane, rarq[lane].seq, data_room);
    }
}


// true: it is on its way
bool answer(uint8_t antenna)
{
    rfpower.Update();

    if (bind.IsInBind()) {
        if (!transmit_go(antenna, FRAME_TX_RX_LEN, FRAME_TX_RX_LEN)) return false;
        bind.do_transmit(antenna);
        return true;
    }

    if (link_hello || !crypto.SessionKeys()) prepare_hello(antenna); else prepare_frame(antenna);

    bool lanes = rx_lanes();
    if (!transmit_go(antenna, outFrame[LINK_LANE_A].len, outFrame[(lanes) ? LINK_LANE_B : LINK_LANE_A].len)) {
        out_frames_held(&sender, lanes);
        return false;
    }
    radio_send_out_frames(antenna, lanes && outFrame[LINK_LANE_A].rx.kind != FRAME_KIND_PLAIN);
    return true;
}


//-------------------------------------------------------
// The Tx's frames
//-------------------------------------------------------

void serial_heard(void) // the serial LQ: a cycle brought what was next
{
    if (lq_serial_counted) return;
    lq_serial_counted = true;
    stats.serial_data_received.Inc();
}


void receive_frame(tFrame* const frame, uint8_t lane)
{
    if (frame_for_me(frame)) {
        stats.received_antenna = frame->tx.antenna;
        stats.received_transmit_antenna = frame->tx.transmit_antenna;
        stats.received_rssi = rssi_i8_from_u7(frame->tx.rssi_u7);
    }
    stats.received_LQ_serial = frame->tx.LQ_serial;
    rx_silent = frame->tx.rx_silent;

    // bonded: the Tx says how its frames go, a lane each or one on both
    if (Config.Bonded) {
        bool single = (frame_link_header(frame) & LINK_HDR_BOND_SINGLE) != 0;
        if (single != bond_single_rx) {
            bond_single_rx = single;
            if (single) {
                sender.ToSingle();
            } else {
                sender.ToLanes();
                rarq[LINK_LANE_B] = rarq[LINK_LANE_A]; // the lanes' payloads pair by their number
            }
        }
        if (single) sender.Answer(LINK_LANE_B, sender.arq[LINK_LANE_B].Has(frame_ack(frame, 1)));
    }

    uint8_t ack = frame_ack(frame, (Config.RxCount > 1) ? Config.RxSlot : 0);
    if (!connected()) {
        sender.Drop();
        sender.Skip(ack);
    }
    sender.Answer(lane, sender.arq[lane].Has(ack));

    bool is_cmd = (frame->tx.kind == FRAME_KIND_CMD);
    bool is_new = false;
    if (is_cmd || (frame->tx.kind == FRAME_KIND_DATA && connected())) {
        is_new = rarq[lane].Payload(frame->tx.seq_no);
        if (rarq[lane].lost) { // the parsers know before the data after the gap gets to them
            mavlink.FrameLost();
            msp.FrameLost();
        }
    }

    if (is_cmd) {
        if (is_new) receive_command(frame);
        if (is_new && frame_data(frame)[0] == FRAME_CMD_UPDATE_RX) serial_heard();
        return;
    }

    // no command: the Tx has its answer, on lane A, lane B carries data beside lane A's commands; and a link change still
    // waiting was given up, since after a change the Tx sends one more SET_LINK and restarts
    if (lane == LINK_LANE_A) {
        link_task = LINK_TASK_NONE;
        mode_auto_pending = MODE_AUTO;
        link_restart_after_ack = false;
    }

    if (!connected()) return;
    if (is_new) {
        if (Config.Bonded) {
            bond.Accepted(lane, frame->tx.seq_no, frame_data(frame), frame->data_len);
        } else {
            rx_output(frame_data(frame), frame->data_len);
        }
        stats.bytes_received.Add(frame->data_len);
    }
    if (is_new || frame->tx.kind == FRAME_KIND_EMPTY) serial_heard();
}


// nothing came for the lane, or nothing of the Tx
void handle_receive_none(uint8_t lane)
{
    sender.NoAnswer(lane);

    // one way nothing is sent again: after a gap as long as the numbers go round, the same number is a new payload
    if (rx_silent && rx_silent_missed[lane] < ARQ_SEQ_MASK) {
        rx_silent_missed[lane]++;
        if (rx_silent_missed[lane] == ARQ_SEQ_MASK) rarq[lane].Drop();
    }
}


// what came by an antenna; lane: whose ARQ the frame feeds, A unless the radios run bonded lanes. True for one of the Tx
bool handle_receive(uint8_t antenna, uint8_t lane)
{
    uint8_t rx_status = link_rx_status[antenna];
    tFrame* frame = in_frame(antenna);

    if (bind.IsInBind()) {
        bind.handle_receive(antenna, rx_status);
        return (rx_status == RX_STATUS_VALID);
    }

    stats.last_antenna = antenna;

    uint8_t opened = (rx_status == RX_STATUS_VALID) ? frame_open(frame, 0, lane) : FRAME_OPEN_BAD;
    if (opened == FRAME_OPEN_BAD) {
        if (rx_status == RX_STATUS_VALID) event_log.FrameLocked();
        handle_receive_none(lane);
        // without a link this end hops along with it all the same: with several receivers a STARTUP is rare
        if (rx_status != RX_STATUS_VALID || !crypto.PrivacyLevel() || connected()) return false;
    }

    // of a frame that proves nothing, or of the key exchange, the header is believed only this, and only until there is
    // a link
    stats.received_fhss_index_band = frame->tx.fhss_index_band;
    stats.received_fhss_index = frame->tx.fhss_index;
    if (opened != FRAME_OPEN_OK && !connected()) rx_silent = frame->tx.rx_silent;

    if (opened == FRAME_OPEN_PLAIN) {
        sender.NoAnswer(lane);
        if (!receive_startup(frame)) return false;
    } else if (opened == FRAME_OPEN_OK) {
        rx_keys = RX_KEYS_GOOD;
        rx_silent_missed[lane] = 0;
        receive_frame(frame, lane);
    }

    heard_len = frame->len;
    if (!lq_valid_counted) { stats.valid_frames_received.Inc(); lq_valid_counted = true; }
    return true;
}


//-------------------------------------------------------
// The radios
//-------------------------------------------------------

// a frame is in the radio: it is read now, and opened in the cycle's slack time
uint8_t read_frame(uint8_t antenna, bool sets_clock)
{
    if (bind.IsInBind()) return bind.do_receive(antenna, sets_clock);

    tFrame* frame = in_frame(antenna);
    uint8_t len = radio_read_frame(antenna, FRAME_AIR(frame), FRAME_LEN_MAX);
    bool ok = frame_check(frame, len);
    if (ok && sets_clock) {
        rxclock.Heard(RX_LATE_US + (int32_t)radio_toa_us(antenna, Config.FrameLenHalf) - (int32_t)radio_toa_us(antenna, len), Config.ReplyNominal);
    }
    radio_read_signal(antenna); // also when the frame is bad
    if (!ok) event_log.FrameBroken();

    return (ok) ? RX_STATUS_VALID : RX_STATUS_INVALID;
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

    if (link_state == LINK_STATE_RECEIVE_WAIT && (ev & RADIO_EVENT_FRAME)) {
        if (link_rx_status[antenna] == RX_STATUS_VALID) return; // the cycle's frame stays; what follows are other receivers' answers
        link_rx_status[antenna] = read_frame(antenna, link_rx_status[1 - antenna] == RX_STATUS_NONE);
        if (link_rx_status[antenna] == RX_STATUS_VALID) {
            radio_follow_frequency(antenna);
            if (Config.RxCount > 1) radio_idle(antenna); // nothing more for us this cycle
        }
        return;
    }

    // another link's frame, or what should not come. The cycle goes on as it is: a hop out of turn would lose the link
    if (link_state == LINK_STATE_TRANSMIT_WAIT && (ev & RADIO_EVENT_ERROR)) { // this answer does not get out any more
        link_state = LINK_STATE_RECEIVE;
        return;
    }
    if (link_state == LINK_STATE_RECEIVE_WAIT && link_rx_status[antenna] != RX_STATUS_VALID) { // the radio stands by, and the Tx's frame may still come
        radio_listen(antenna);
    }
}


#endif // RX_LINK_H
