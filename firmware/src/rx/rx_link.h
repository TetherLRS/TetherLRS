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
//   radio_event()            reads it from the radio and checks it
//   -> take_frame()          opens it, right away: only what is the Tx's sets the clock and the cycle
//   -> receive_frame()       what it carries: data, a command, an ack; or receive_startup(), the key exchange
//   link_cycle()             rx_connect.h, at once, or when none came in time: what it does to the link
// The answer goes:
//   answer_prepare()         right after that: makes it, a payload or an empty frame, one per lane, or the key exchange, and
//                            loads it into the radio
//   answer_send()            RX_ANSWER_US after the frame's end: the radio only has to be told
#ifndef RX_LINK_H
#define RX_LINK_H
#pragma once


uint8_t link_state;
uint8_t link_sent; // a bit per radio: its frame is out

tArqReceiver rarq[LINK_LANE_NUM]; // what came down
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

// what the cycle brought, taken as it came
uint8_t lanes_heard; // a bit per lane that had a frame of the Tx
uint8_t heard_len; // of that, 0: none
tPortHold port_hold;
bool rx_hold; // the serial port is full: new data waits at the Tx
bool tx_hold; // the Tx's is: it waits here
uint8_t radios_missed; // a bit per radio: its channel brought nothing in the last cycle
bool in_step; // it was of the cycle this end was in
bool lq_serial_counted; // once a cycle, bonded lanes bring two frames

uint8_t cycles_unheard; // in a row, without a frame of the Tx
bool connected_once;
bool listen_alone; // to the Tx this end had a link with, whatever another one says
uint64_t asked_session; // whose STARTUP it answers with its random
uint64_t vain_session; // where that never came back in a STARTUP
uint8_t vain_times; // in a row
uint16_t vain_cycles; // so long it is not answered

bool cycle_taken; // link_cycle() has done its work, and its time is still to come

bool hopped; // to the cycle's channel, or a frame told where the Tx is: else the count is still to go on
uint32_t hops_ahead; // how much further that frame was than this end


void cycle_clear(void)
{
    rx_status_clear();
    lanes_heard = 0;
    heard_len = 0;
    in_step = false;
    lq_serial_counted = false;
}


bool rx_lanes(void) { return Config.Lanes && !bond_single_rx; }


//-------------------------------------------------------
// The serial side
//-------------------------------------------------------

#define LOOP_FIFO_SIZE  512
tFifo<uint8_t, LOOP_FIFO_SIZE> loop_fifo; // Rx Test loopback: what came down waits here to go back up
tStreamLink stream;

// the data a cycle carries, for the autopilot's flow control: up it is what the last answers had room for, on average,
// and at most a whole cycle's when the other end has none
uint16_t link_data_up_x8;


uint16_t rx_link_data_up(void) { return stream.Worth(link_data_up_x8 / 8); }

uint16_t rx_link_data_max(void) { return (share.Conf().cap - share.Conf().empty) * ((rx_lanes()) ? 2 : 1); }


// the serial port, or with the loopback test the queue from its output to its input

void rx_port_write(uint8_t* const data, uint16_t len)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) {
        loop_fifo.PutBuf(data, len);
    } else {
        sx_serial.putbuf(data, len);
    }
}


void rx_port_unpacked(uint8_t slot, uint8_t* const data, uint16_t len) { rx_port_write(data, len); }


uint16_t rx_port_room(void)
{
    return (Setup.Rx.Test == RX_TEST_LOOPBACK) ? LOOP_FIFO_SIZE - 1 - loop_fifo.Available() : sx_serial.unpacked_room();
}


uint16_t rx_port_read(uint8_t* const data, uint16_t len_max)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) {
        sx_serial.discard();
        link_memory_owner = nullptr; // what waits in the mode's queue would be old after the test
        return loop_fifo.GetBuf(data, len_max);
    }
    return sx_serial.getbuf(data, len_max);
}


// what came down
void rx_output(uint8_t* const data, uint8_t len, bool packed)
{
    if (packed) {
        stream.Put(0, data, len);
    } else {
        rx_port_write(data, len);
        stats.bytes_received.Add(len);
    }
}


bool rx_stream_wanted(void)
{
    return !rx_silent && Setup.Rx.Downlink != RX_DOWNLINK_OFF;
}


bool link_packs(void) { return stream.On(); }


// whether what comes down with the next cycle may find no room there. Only transparent data is worth waiting for
void rx_hold_update(void)
{
    if (stream.Packed()) {
        rx_hold = stream.Hold(rx_link_data_max());
        return;
    }
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) {
        rx_hold = !loop_fifo.HasSpace(rx_link_data_max());
        return;
    }
    rx_hold = link_mode_now() == SERIAL_LINK_MODE_TRANSPARENT &&
              port_hold.Update(sx_serial.tx_room(), rx_link_data_max(), Config.frame_rate_ms);
}


// the data to send up
uint8_t rx_read_payload(uint8_t* const payload, uint8_t len_max)
{
    return (stream.On()) ? stream.Read(payload, len_max) : rx_port_read(payload, len_max);
}


uint16_t rx_payload_waiting(void)
{
    if (!connected() || tx_hold) return 0;
    uint16_t at_port = (Setup.Rx.Test == RX_TEST_LOOPBACK) ? loop_fifo.Available() : sx_serial.queued();
    return (stream.On()) ? stream.Waiting(at_port) : at_port;
}


//-------------------------------------------------------
// The Tx's commands
//-------------------------------------------------------

#define LINK_TAG_SETUP  0xFF // of the payload with the setup, beside the update's states

uint8_t link_task;
uint8_t link_log_page; // of the event log, for the Tx
bool link_setup_told; // the Tx has this receiver's setup since it started: it may have missed that, and know an older one
bool link_hello; // the Tx has to name this receiver's random before its keys count: tell it
bool doParamsStore;

#define STORE_STAY_CYCLES  4 // the Tx hears that it has the order, and repeats it for the others: with Relay those behind this one get it through it
uint8_t store_cycles; // left before this end stores, 0: nothing to store


void link_task_init(void)
{
    store_cycles = 0;
    link_task = LINK_TASK_NONE;
    link_hello = false;
    doParamsStore = false;
}


void link_task_over(void) // the Tx has its answer, or wants none
{
    link_task = (link_setup_told) ? LINK_TASK_NONE : LINK_TASK_RX_SEND_RX_SETUPDATA;
}


bool frame_for_me(tFrame* const frame) // the receiver its command and the reception it reports are for
{
    return !Config.LinkHeader || ((frame_link_header(frame) >> LINK_HDR_TX_SLOT_SHIFT) & LINK_HDR_SLOT_MASK) == Config.RxSlot;
}


bool link_time_known; // not only the place in the round

struct { bool kept; uint32_t ahead_ms; int32_t back_us; } own_clock; // see own_clock_keep()

extern uint32_t rxclock_shift_us(void);

// with a privacy level this end has the clock from the STARTUP on
void set_link_time(uint32_t time_ms)
{
    if (!crypto.PrivacyLevel()) fhss.SetCycle(fhss.CycleAt(time_ms));
    link_time_known = true;
}


void receive_command(tFrame* const frame)
{
    uint8_t* data = frame_data(frame);

    if (!frame_cmd_whole(frame)) return;

    // with several receivers a command is for one of them, or for all with the settings of the one it names
    bool for_me = frame_for_me(frame);
    if (!for_me && !(frame_link_header(frame) & LINK_HDR_TX_ALL)) return;

    switch (data[0]) {
    case FRAME_CMD_SET_RX_PARAMS:
        unpack_txcmdframe_setrxparams(data, for_me); // the others take the common ones
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        return;
    case FRAME_CMD_STORE_RX_PARAMS:
        unpack_txcmdframe_setrxparams(data, for_me);
        store_cycles = STORE_STAY_CYCLES;
        return;
    case FRAME_CMD_GET_RX_SETUPDATA_WRELOAD:
        setup_reload();
        if (for_me) link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        return;
    case FRAME_CMD_SET_CHANNELS: {
        uint8_t num = (frame->data_len - sizeof(tTxCmdFrameSetChannels)) / sizeof(tFhssSwap);
        set_link_time(((tTxCmdFrameSetChannels*)data)->time_ms);
        fhss.Swap((tFhssSwap*)((tTxCmdFrameSetChannels*)data)->swap, num);
        return; }
    }

    if (!for_me) return;
    switch (data[0]) {
    case FRAME_CMD_GET_RX_SETUPDATA:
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
    case FRAME_CMD_START_STREAM:
        stream.Start();
        break;
    case FRAME_CMD_SET_LINK: { // the Tx only names what this receiver can run, and hears nothing if it does not go there
        tTxCmdFrameSetLink* f = (tTxCmdFrameSetLink*)data;
        uint8_t mode = f->mode;
        uint8_t band = f->band;
        set_link_time(f->time_ms);
        if (!Config.ModeAuto || (band != Config.Band1 && band != Config.Band2) || mode >= MODE_AUTO) break;
        if (mode_mask_for_band(band, Config.Region, Config.CustomSpanKHz) & (1 << mode)) link_move.Plan(mode, band, fhss.Cycle() + f->cycles);
        break; }
    }
}


#define LINK_WELL_CYCLES  6

// a link that is well knows what comes and when: old frames sent again shall not talk it into anything else
bool link_well(void) { return connected() && cycles_unheard < LINK_WELL_CYCLES; }


// one of this session that somebody held back while they jammed the link: after a short loss this end's clock still tells
bool frame_held_back(uint32_t cycle)
{
    if (!connected_once || cycles_unheard == UINT8_MAX || !crypto.PrivacyLevel()) return false;
    uint32_t now_ms = fhss.Time_ms() + ((own_clock.kept) ? own_clock.ahead_ms : 0); // the keys are this session's, so is its clock
    return (int32_t)(now_ms - fhss.TimeOf(cycle)) > 100 + 2 * Config.frame_rate_ms;
}


// what came is from the Tx, but maybe long ago, or this end's clock is wrong: only new keys tell. It goes along and asks
// for them; false: it does not
bool ask_for_keys(uint64_t session)
{
    if (link_well() || listen_alone) return false;
    asked_session = session;
    if (vain_cycles && asked_session == vain_session) return false;
    link_hello = true;
    if (connected()) return false;
    rx_keys = RX_KEYS_ASKED;
    return true;
}


// a STARTUP with the session's keys, this receiver's or another's, sent in that cycle: false when it is not from the Tx,
// and when a link may not live on it
bool receive_startup(tFrame* const frame, uint32_t cycle)
{
    uint8_t* data = frame_data(frame);
    uint8_t slot = (Config.LinkHeader) ? (frame_link_header(frame) >> LINK_HDR_TX_SLOT_SHIFT) & LINK_HDR_SLOT_MASK : 0;

    sender.NoAnswer(LINK_LANE_A); // the acks are of the Tx's last frames, only with the same keys of this link's
    uint8_t res = crypto.OpenStartup(data + 1, frame_for_me(frame));
    if (res == CRYPTO_STARTUP_REFUSED) return false;
    if ((res == CRYPTO_STARTUP_SAME || res == CRYPTO_STARTUP_OTHERS) && frame_held_back(cycle)) return ask_for_keys(crypto.SessionRandom());
    if (frame_for_me(frame)) stats.received_LQ_serial = lq_from_bits(frame->tx.LQ_serial_u5, 5);
    switch (res) {
    case CRYPTO_STARTUP_ASK:
        return ask_for_keys(crypto.StartupSession(data + 1));
    case CRYPTO_STARTUP_OTHERS:
        rx_keys = RX_KEYS_GOOD;
        return true;
    case CRYPTO_STARTUP_SAME:
    case CRYPTO_STARTUP_NEW_KEYS:
        Config.SessionRandom = crypto.SessionRandom(); // only for reporting
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        rx_keys = RX_KEYS_GOOD;
        if (res == CRYPTO_STARTUP_SAME && connected() && !Config.Bonded) { // the Tx gave the link up, this end did not: it goes on
            sender.Answer(LINK_LANE_A, sender.arq[LINK_LANE_A].Has(frame_ack(frame, slot)));
            return true;
        }
        sender.Drop();
        stream.Again();
        return true;
    }
    return false;
}


//-------------------------------------------------------
// The answer
//-------------------------------------------------------

void set_transmit_status(tFrame* const frame, uint8_t antenna)
{
    frame->rx.antenna = stats.last_antenna;
    frame->rx.transmit_antenna = antenna;
    frame->rx.rssi_u7 = rssi_u7_from_i8(stats.GetLastRssi());
    frame->rx.LQ_link_u5 = lq_to_bits(stats.GetLQ_link(), 5);
    frame->rx.LQ_serial_u5 = lq_to_bits(stats.GetLQ_serial(), 5);
    frame->rx.hold = rx_hold;
    frame->rx.missed = radios_missed;
    frame->rx.power_code = rfpower.Code();
    frame->rx.queued = 0;

    uint8_t link_header = Config.RxSlot & LINK_HDR_RX_SLOT_MASK;
    if (Config.Bonded && bond_single_rx) {
        link_header |= LINK_HDR_BOND_SINGLE | (rarq[LINK_LANE_B].seq << LINK_HDR_RX_ACK_B_SHIFT);
    }
    if (net_on()) {
        if (net.known && net.direct) link_header |= LINK_HDR_RX_DIRECT;
        net.Tell(frame);
    }
    frame_set_link_header(frame, link_header);
}


// the random the Tx's next STARTUP has to name
bool prepare_hello(uint8_t antenna)
{
    tFrame* frame = &outFrame[LINK_LANE_A];
    uint32_t noise[4] = { micros16(), millis32(), device_random(), (uint32_t)stats.GetLastRssi() ^ ((uint32_t)stats.GetLastSnr() << 8) };
    uint64_t hello = crypto.Hello(noise);

    set_transmit_status(frame, antenna);
    frame->rx.kind = FRAME_KIND_PLAIN;
    frame_data(frame)[0] = FRAME_CMD_RX_HELLO;
    memcpy(frame_data(frame) + 1, &hello, 8);
    link_hello = false;
    return frame_close(frame, LINK_LANE_A, 1 + CRYPTO_HELLO_LEN + CRYPTO_PLAIN_MAC_LEN);
}


// false: there was an answer in this cycle already
bool prepare_frame(uint8_t antenna)
{
    bool lanes = rx_lanes(); // a frame per lane, as the Tx runs them

    stats.last_transmit_antenna = antenna;
    rx_hold_update();

    uint8_t data_room = share.Room() - frame_layout.empty;
    uint8_t len_max = share.Limit();
    if (len_max > link_move.FrameLenMax()) len_max = link_move.FrameLenMax();
    uint8_t data_max = len_max - frame_layout.empty;
    link_data_up_x8 += data_max * ((lanes) ? 2 : 1) - link_data_up_x8 / 8;

    // the Tx alone hears it, whatever the number of receivers
    bool to_the_end = (link_mode_now() == SERIAL_LINK_MODE_TRANSPARENT || stream.On());
    sender.SetTries(link_tries(Config.Mode, to_the_end, false, stats.FreshFrames()));

    if (sender.arq[LINK_LANE_A].acked) rx_update.Arrived(sender.Tag(LINK_LANE_A));

    if (sender.Free(lanes)) {
        if (sender.HasRest()) { // of the payload before
            sender.Load(lanes, data_max, rx_read_payload);
        } else
        if (link_task == LINK_TASK_RX_SEND_RX_SETUPDATA) {
            sender.LoadCmd(lanes, pack_rxcmdframe_rxsetupdata(sender.Data(LINK_LANE_A)), LINK_TAG_SETUP);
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
        if (connected()) {
            if (!tx_hold && sender.Load(lanes, data_max, rx_read_payload, stream.On()) && !stream.On()) {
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

    bool ok = true;
    for (uint8_t lane = 0; lane < ((lanes) ? LINK_LANE_NUM : 1); lane++) {
        tFrame* frame = &outFrame[lane];
        set_transmit_status(frame, (lane == LINK_LANE_A) ? antenna : ANTENNA_2);
        frame->rx.queued = queued;
        if (!frame_fill(frame, &sender, lane, rarq[lane].seq, data_room, stream.Takes())) ok = false;
    }
    return ok;
}


bool answer_ready; // made
bool answer_loaded; // and in the radio
uint8_t answer_antenna;


void answer_load(void)
{
    if (bind.IsInBind()) {
        radio_load_frame(answer_antenna, bind.Frame(), FRAME_TX_RX_LEN);
    } else {
        radio_load_out_frames(answer_antenna, rx_lanes() && outFrame[LINK_LANE_A].rx.kind != FRAME_KIND_PLAIN);
    }
    answer_loaded = true;
}


// all that can be done before its time. A radio that listens to the channel first would lose what is in it
void answer_prepare(uint8_t antenna)
{
    answer_antenna = antenna;
    answer_loaded = false;
    rfpower.Update();
    if (bind.IsInBind()) {
        bind.MakeFrame();
        answer_ready = true;
    } else {
        // nothing under the session's key at a time that only a STARTUP told, which may be an old one: its nonce would come
        // again, or this end could not send until then
        bool ask = link_hello || !crypto.SessionKeys() || rx_keys != RX_KEYS_GOOD;
        // it left the lanes behind with the band and the Tx does not know yet what of lane B's arrived: nothing new before that
        bool lanes_gone = !ask && Config.Bonded && !Config.Lanes && !bond_single_rx;
        answer_ready = (ask) ? prepare_hello(antenna) : (!lanes_gone && prepare_frame(antenna));
        if (!answer_ready) out_frames_held(&sender, rx_lanes());
        else if (net_on()) net.Mark(&outFrame[LINK_LANE_A]);
    }
    if (answer_ready && !transmit_listens_first(antenna) && !(net_on() && net.Busy())) answer_load(); // the turns before are the others'
}


// true: it is on its way; in_time: else the loop stood still, and the next frame is about to come
bool answer_send(bool in_time)
{
    if (!answer_ready) return false;
    answer_ready = false;
    bool in_bind = bind.IsInBind();
    bool lanes = !in_bind && rx_lanes();
    uint8_t len_a = (in_bind) ? FRAME_TX_RX_LEN : outFrame[LINK_LANE_A].len;
    if (!in_time || !transmit_go(answer_antenna, len_a, (lanes) ? outFrame[LINK_LANE_B].len : len_a)) {
        if (!in_bind) out_frames_held(&sender, lanes);
        return false;
    }
    if (!answer_loaded) answer_load();
    answer_loaded = false;
    radio_send_loaded(answer_antenna);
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
    stats.received_LQ_serial = lq_from_bits(frame->tx.LQ_serial_u5, 5);
    tx_hold = frame->tx.hold;
    rx_silent = frame->tx.rx_silent;

    // bonded: the Tx says how its frames go, a lane each or one on both
    if (Config.Bonded) {
        bool single = (frame_link_header(frame) & LINK_HDR_BOND_SINGLE) != 0;
        if (single != bond_single_rx) {
            bond_single_rx = single;
            if (single) {
                sender.ToSingle();
                bond.GiveUp(&rarq[LINK_LANE_B]);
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
    if (lane == LINK_LANE_A) {
        if (sender.arq[LINK_LANE_A].acked && sender.Tag(LINK_LANE_A) == LINK_TAG_SETUP) {
            link_setup_told = true;
            if (link_task == LINK_TASK_RX_SEND_RX_SETUPDATA) link_task = LINK_TASK_NONE; // also while the Tx has commands for others
        }
        sender.SkipIdle(ack);
    }

    stream.Heard(0, frame->tx.kind == FRAME_KIND_DATA && frame->data_len, frame->tx.packed);

    bool is_cmd = (frame->tx.kind == FRAME_KIND_CMD);
    bool to_the_end = !is_cmd && (frame->tx.packed || (link_mode_now() == SERIAL_LINK_MODE_TRANSPARENT && Config.RxCount <= 1 && !rx_silent));
    bool is_new = false;
    if (is_cmd || (frame->tx.kind == FRAME_KIND_DATA && connected())) {
        is_new = rarq[lane].Payload(frame->tx.seq_no, to_the_end);
        if (rarq[lane].lost) { // the parsers know before the data after the gap gets to them
            mavlink.FrameLost();
            msp.FrameLost();
        }
    }

    if (is_cmd) {
        if (is_new) {
            receive_command(frame);
            serial_heard();
        } else if (store_cycles && frame_data(frame)[0] == FRAME_CMD_STORE_RX_PARAMS) {
            store_cycles = STORE_STAY_CYCLES;
        }
        return;
    }

    // no command: the Tx has its answer, on lane A, lane B carries data beside lane A's commands
    if (lane == LINK_LANE_A) link_task_over();

    if (!connected()) return;
    if (is_new) {
        if (Config.Bonded) {
            bond.Accepted(lane, frame->tx.seq_no, frame_data(frame), frame->data_len, frame->tx.packed);
        } else {
            rx_output(frame_data(frame), frame->data_len, frame->tx.packed);
        }
    }
    if (is_new || frame->tx.kind == FRAME_KIND_EMPTY) serial_heard();
}


// nothing of the Tx came for the lane
void receive_none(uint8_t lane)
{
    sender.NoAnswer(lane);

    // one way nothing is sent again: after a gap as long as the numbers go round, the same number is a new payload
    if (rx_silent && rx_silent_missed[lane] < ARQ_SEQ_MASK) {
        rx_silent_missed[lane]++;
        if (rx_silent_missed[lane] == ARQ_SEQ_MASK) rarq[lane].Drop();
    }
}


//-------------------------------------------------------
// The radios
//-------------------------------------------------------

// how much later one of half a cycle would have ended, and the clock takes it for missed
int32_t frame_late_us(tFrame* const frame, uint8_t antenna)
{
    if (net_on() && (frame->status.from_rx || frame_by(frame))) return net.LateUs(frame, antenna);
    return RX_LATE_US + (int32_t)radio_toa_us(antenna, Config.FrameLenHalf) - (int32_t)radio_toa_us(antenna, frame->len);
}


// whoever sends a frame of the Tx again, which this end missed, is late: it is true all the same, and would take this
// end's clock along
bool frame_in_time(tFrame* const frame, uint8_t antenna, uint32_t cycle)
{
    if (!link_well() || cycles_missed) return true;
    int32_t off_us = rxclock.Off(antenna, frame_late_us(frame, antenna));
    return cycle == fhss.Cycle() && off_us >= -TX_JITTER_US && off_us <= TX_JITTER_US;
}


// this end goes along with a Tx that it does not know, or that may be an old recording: its own clock is kept, for when
// nothing comes of it
void own_clock_keep(tFrame* const frame, uint8_t antenna, uint32_t cycle)
{
    if (!connected_once || lanes_heard) return;
    if (!own_clock.kept) {
        own_clock.ahead_ms = 0;
        own_clock.back_us = 0;
        own_clock.kept = true;
    }
    int32_t period_us = 1000 * Config.frame_rate_ms;
    int32_t shift_us = rxclock_shift_us(); // a cycle ends so long after its frame
    int32_t off_us = rxclock.Off(antenna, frame_late_us(frame, antenna));
    if (off_us > shift_us) off_us -= period_us;
    if (off_us <= shift_us - period_us) off_us += period_us;
    uint32_t now_ms = (hopped) ? fhss.Time_ms() : fhss.Next_ms(); // while it waits on a channel, a cycle counts at its end
    own_clock.ahead_ms += now_ms - fhss.TimeOf(cycle); // each frame it goes along with moves the clock again
    own_clock.back_us -= off_us;
}


// true: it is the cycle this end was in
bool hops_follow(uint32_t cycle)
{
    hops_ahead = cycle - fhss.Cycle() - ((hopped) ? 0 : 1);
    hopped = true;
    return fhss.Follow(cycle);
}


// the frame is the Tx's: the cycle it was sent in, and its end, are where this end is now
void frame_sets_cycle(tFrame* const frame, uint8_t antenna, uint32_t cycle)
{
    if (net_on() && !lanes_heard) net.Take(frame);
    if (!lanes_heard) {
        in_step = hops_follow(cycle);
        rxclock.Heard(antenna, frame_late_us(frame, antenna), Config.ReplyNominal);
        stats.valid_frames_received.Inc();
    }
    if (!connected()) rx_silent = frame->tx.rx_silent; // it proves nothing yet: only until there is a link
    if (rx_keys == RX_KEYS_GOOD) own_clock.kept = false;
    heard_len = frame->len;
}


// a whole frame, the lane's first this cycle; lane: whose ARQ it feeds, A unless the radios run bonded lanes. False: it
// is not the Tx's, or an old one
bool take_frame(tFrame* const frame, uint8_t antenna, uint8_t lane)
{
    uint32_t cycle = frame_cycle(frame);
    if (!frame_in_time(frame, antenna, cycle)) return false;

    switch (frame_open(frame, cycle, 0, lane)) {
    case FRAME_OPEN_OK:
        if (frame_held_back(cycle)) {
            if (!ask_for_keys(crypto.SessionRandom())) return false;
            own_clock_keep(frame, antenna, cycle);
            frame_sets_cycle(frame, antenna, cycle);
            return true;
        }
        rx_keys = RX_KEYS_GOOD;
        frame_sets_cycle(frame, antenna, cycle);
        rx_silent_missed[lane] = 0;
        receive_frame(frame, lane);
        return true;
    case FRAME_OPEN_PLAIN:
        cycle = fhss.CycleAt(crypto.StartupCycle(frame_data(frame) + 1));
        if (!receive_startup(frame, cycle)) { event_log.FrameLocked(); return false; }
        if (rx_keys != RX_KEYS_GOOD) own_clock_keep(frame, antenna, cycle);
        frame_sets_cycle(frame, antenna, cycle);
        return true;
    }

    // with several receivers a STARTUP is rare, but every frame tells its cycle: without a link this end goes along with
    // what may be the others' Tx, silent
    if (!connected() && !listen_alone && frame_layout.has_cycle && fhss.Fits(antenna, cycle)) {
        own_clock_keep(frame, antenna, cycle);
        frame_sets_cycle(frame, antenna, cycle);
        return true;
    }
    event_log.FrameLocked();
    return false;
}


// Relay: a receiver without a link goes along with the ones that have it, from any answer it hears. Then it is there
// when one of them repeats a frame of the Tx for it. Nothing proves such an answer, it may be an old one: when nothing
// of the Tx comes of it in time, this end hears none of them for a while, see listen_update()
extern uint8_t connect_state;
extern uint16_t connect_listen_cnt;
uint8_t along_cycles; // since the first of those answers
bool along_vain; // none of them for now

void go_along_with(tFrame* const frame, uint8_t antenna)
{
    if (connect_state != CONNECT_STATE_LISTEN || lanes_heard || along_vain) return;
    uint32_t cycle = net.CycleOf(frame);
    if (!fhss.Fits(antenna, cycle)) return;
    own_clock_keep(frame, antenna, cycle);
    hops_follow(cycle);
    rxclock.Heard(antenna, frame_late_us(frame, antenna), true);
    connect_listen_cnt = 0;
    if (!along_cycles) along_cycles = 1;
}


// a frame is in the radio. False: it was nobody's, or could not be read
bool read_frame(uint8_t antenna)
{
    if (bind.IsInBind()) {
        link_rx_status[antenna] = bind.ReadFrame(antenna, !lanes_heard);
        if (link_rx_status[antenna] != RX_STATUS_VALID) return false;
        fhss.BindBandGood();
        lanes_heard = 1 << LINK_LANE_A;
        in_step = hopped = true; // on the one channel
        return true;
    }

    tFrame* frame = in_frame(antenna);
    uint8_t len = radio_read_frame(antenna, FRAME_AIR(frame), FRAME_LEN_MAX);
    bool valid = frame_check(frame, len, antenna);
#ifdef TLRS_TEST_LOSS // bench builds only: so many of 100 frames count as broken
    if (rand() % 100 < TLRS_TEST_LOSS) valid = false;
#endif
    radio_read_signal(antenna); // also when the frame is bad
    if (net_on() && (valid || frame_whole(frame, len))) {
        if (frame->status.from_rx || frame_by(frame)) net.Heard(frame, antenna);
        if (frame->status.from_rx) { go_along_with(frame, antenna); return false; }
        net.Keep(frame);
    }
    if (!valid) {
        if (link_rx_status[antenna] == RX_STATUS_NONE) event_log.FrameBroken(); // once, others' answers follow
        link_rx_status[antenna] = RX_STATUS_INVALID;
        return false;
    }

    // bonded radios: each antenna is a lane, unless the frame says that one went out on both
    uint8_t lane = LINK_LANE_A;
    if (Config.Bonded && antenna == ANTENNA_2 && frame->status.kind != FRAME_KIND_PLAIN && !(frame_link_header(frame) & LINK_HDR_BOND_SINGLE)) {
        lane = LINK_LANE_B;
    }
    if (!(lanes_heard & (1 << lane))) { // else the other radio had it too
        if (!take_frame(frame, antenna, lane)) return false;
        lanes_heard |= 1 << lane;
    }
    link_rx_status[antenna] = RX_STATUS_VALID;
    return true;
}


// every radio has its frame, there is nothing to wait for: the cycle can be taken up before its time
bool cycle_whole(void)
{
    if (net_on() && lanes_heard) return true; // the first turn may be this end's
    return lanes_heard && !bind.IsInBind() && (!USE_ANTENNA1 || link_rx_status[ANTENNA_1] == RX_STATUS_VALID) &&
           (!USE_ANTENNA2 || link_rx_status[ANTENNA_2] == RX_STATUS_VALID);
}


void radio_event(uint8_t antenna)
{
    uint8_t ev = radio_event_take(antenna);
    if (!ev) return;

    if (link_state == LINK_STATE_TRANSMIT_WAIT) {
        if (ev & RADIO_EVENT_SENT) {
            link_sent |= (1 << antenna);
            if (!Config.TransmitBoth || link_sent == 0x03) link_state = LINK_STATE_RECEIVE;
        } else if (ev & RADIO_EVENT_ERROR) { // this answer does not get out any more
            link_state = LINK_STATE_RECEIVE;
        }
        return;
    }

    if (net_on() && net.Sending()) {
        if (ev & (RADIO_EVENT_SENT | RADIO_EVENT_ERROR)) net.Sent(antenna);
        return;
    }
    if (net_on() && net.Listening()) {
        if (ev & RADIO_EVENT_FRAME) {
            tFrame* frame = in_frame(antenna);
            uint8_t len = radio_read_frame(antenna, FRAME_AIR(frame), FRAME_LEN_MAX);
            radio_read_signal(antenna);
            if (frame_whole(frame, len) && (frame->status.from_rx || frame_by(frame))) net.Heard(frame, antenna);
        }
        radio_listen(antenna);
        return;
    }

    // the cycle's frame stays; what follows are other receivers' answers
    if (link_state != LINK_STATE_RECEIVE_WAIT || link_rx_status[antenna] == RX_STATUS_VALID) return;

    if ((ev & RADIO_EVENT_FRAME) && read_frame(antenna)) {
        radio_follow_frequency(antenna);
        if (Config.RxCount > 1) radio_idle(antenna); // nothing more for us this cycle
        return;
    }

    // another link's, a broken one, or what should not come: the Tx's may still come. The cycle goes on as it is, a hop
    // out of turn would lose the link
    radio_listen(antenna);
}


#endif // RX_LINK_H
