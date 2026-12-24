//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The Tx's commands to the receivers, and their answers
//*******************************************************
// One command at a time, link_task, for one receiver, link_task_slot. It goes out as a payload of the link and is done
// once its answer is there. What the CLI, the tool and the display ask for meanwhile waits in link_task_queue.
#ifndef TX_COMMANDS_H
#define TX_COMMANDS_H
#pragma once


uint8_t link_task;
uint8_t link_task_slot; // the receiver the command is for
uint16_t link_task_delay_ms;
bool link_task_sent; // the command went out at least once
uint8_t link_task_answers; // multipoint: the receivers that answered a change that goes to all of them
bool doParamsStore;
uint8_t rx_log_wanted; // the page of the receiver's event log the CLI asks for
bool rx_log_here; // and it is in rx_log
tRxCmdFrameRxLog rx_log;
uint8_t link_startup_cnt; // cycles since the last setup request to a receiver that is not connected
bool doLinkRestart; // Mode = auto: the link restarts with mode_auto_current
uint8_t link_restart_cnt; // the restart waits for this many cycles: the next frame acks the receiver's answer
bool link_restart_acked; // the receiver's answer was acked: the restart takes the mode it named

// Mode = auto, tx_mode_auto.h
uint8_t mode_auto_up_s, mode_auto_down_s, mode_auto_lost_s, mode_auto_mismatch, mode_auto_task_s;
uint8_t mode_auto_hold_s = 0; // seconds before the next change; not reset by the restart a change makes


void link_task_init(void)
{
    link_task = LINK_TASK_NONE;
    link_task_slot = 0;
    link_task_delay_ms = 0;
    link_task_sent = false;
    link_startup_cnt = 0;

    doParamsStore = false;
    doLinkRestart = false;
    link_restart_cnt = 0;
    link_restart_acked = false;
    mode_auto_up_s = mode_auto_down_s = mode_auto_lost_s = mode_auto_mismatch = mode_auto_task_s = 0;
    mode_auto_pending = MODE_AUTO;
}


bool link_task_free(void) { return (link_task == LINK_TASK_NONE); }


bool link_task_set(uint8_t task, uint8_t slot = 0xFF) // 0xFF: the selected receiver
{
    if (link_task != LINK_TASK_NONE) return false; // a task is running
    if (slot >= RX_SLOT_NUM) slot = rx_selected;

    link_task = task;
    link_task_slot = slot;
    link_task_sent = false;

    link_task_delay_ms = 0;
    link_task_answers = 0;

    // set a timeout if relevant, or do other things as needed
    switch (link_task) {
    case LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP:
        if (!rxslot[slot].key_fresh) { // the repeats of the command carry the same key, also after the link was lost
            crypto.SetReceiveKey(slot, setup_new_random());
            rxslot[slot].key_fresh = true;
        }
        // fall through
    case LINK_TASK_TX_GET_RX_SETUPDATA:
    case LINK_TASK_TX_GET_RX_SETUPDATA_WRELOAD:
        if (slot == rx_selected) SetupMetaData.rx_available = false;
        break;
    case LINK_TASK_TX_STORE_RX_PARAMS: // store rx parameters
        link_task_delay_ms = 500; // we set a delay, the actual store is triggered when it expires
        break;
    case LINK_TASK_TX_SET_RX_PARAMS: // multipoint: every connected receiver answers it, or it ends here
        if (Config.RxCount > 1) link_task_delay_ms = 5000;
        break;
    }

    return true;
}


void link_task_reset(void)
{
    link_task = LINK_TASK_NONE;
    link_task_delay_ms = 0;
    link_task_sent = false;
}


// a change of the link goes to every receiver, and is done once each connected one has answered: a store after it
// must not find one with the old setup
bool link_task_to_all(void)
{
    return (Config.RxCount > 1 && link_task == LINK_TASK_TX_SET_RX_PARAMS);
}


bool link_task_all_answered(void)
{
    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (slot_connected(s) && !(link_task_answers & (1 << s))) return false;
    }
    return true;
}


void link_task_tick_ms(void)
{
    // if a delay has been set, count it down
    if (link_task_delay_ms) {
        link_task_delay_ms--;
        if (!link_task_delay_ms) {
            if (link_task == LINK_TASK_TX_STORE_RX_PARAMS) doParamsStore = true;
            link_task_reset();
        }
    }
}


// the CLI's and the tool's tasks that found another one running wait here, in order, until it is done
uint8_t link_task_queue[3];
uint8_t link_task_queue_len;

void link_task_queue_add(uint8_t task)
{
    for (uint8_t i = 0; i < link_task_queue_len; i++) if (link_task_queue[i] == task) return; // already waiting
    if (link_task_queue_len < sizeof(link_task_queue)) link_task_queue[link_task_queue_len++] = task;
}

void link_task_from_queue(void)
{
    if (!link_task_queue_len || !link_task_free()) return;
    uint8_t task = link_task_queue[0];
    link_task_queue_len--;
    for (uint8_t i = 0; i < link_task_queue_len; i++) link_task_queue[i] = link_task_queue[i + 1];
    if (connected()) {
        link_task_set(task);
    } else if (task == LINK_TASK_TX_STORE_RX_PARAMS) {
        doParamsStore = true;
    }
}


// called each cycle with no task running: which receiver gets a setup request. A connected one that has not answered
// since it connected comes first, and the request stays until it answers. One that is not connected gets a STARTUP
// with its key: every cycle while no receiver at all is connected, else one cycle in eight so the data keeps flowing.
void link_task_pick(void)
{
    if (link_task != LINK_TASK_NONE || bind.IsInBind()) return;
    if (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF) { // a silent receiver never asks for the keys
        if (crypto.PrivacyLevel() && ++link_startup_cnt >= ONE_WAY_STARTUP_CYCLES) {
            link_startup_cnt = 0;
            link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, (link_task_slot + 1) % Config.RxCount);
        }
        return;
    }

    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (slot_connected(s) && !rxslot[s].setup_known) { link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, s); return; }
    }

    bool any_connected = connected();
    link_startup_cnt++;
    if (any_connected && link_startup_cnt < 8) return;
    for (uint8_t n = 0; n < Config.RxCount; n++) {
        uint8_t s = (link_task_slot + 1 + n) % Config.RxCount; // in turn, from the one after the last asked
        if (!slot_connected(s)) {
            link_startup_cnt = 0;
            link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, s);
            return;
        }
    }
}


void receive_command_answer(tFrame* const frame, uint8_t slot)
{
    uint8_t* data = frame_data(frame);

    if (data[0] == FRAME_CMD_RX_LOG && slot == rx_selected) {
        memcpy(&rx_log, data, (frame->data_len < sizeof(rx_log)) ? frame->data_len : sizeof(rx_log));
        rx_log_here = (rx_log.page == rx_log_wanted);
        if (link_task == LINK_TASK_TX_GET_RX_LOG && rx_log_here) link_task_reset();
        return;
    }
    if (data[0] == FRAME_CMD_RX_UPDATE && slot == rx_selected) {
        rx_update.Write(data + 1, frame->data_len - 1);
        return;
    }
    if (data[0] != FRAME_CMD_RX_SETUPDATA) return;

    rxslot[slot].setup_known = true;
    if (slot == rx_selected) {
        unpack_rxcmdframe_rxsetupdata(data);
        strbufstrcpy(rxslot[slot].device_name, SetupMetaData.rx_device_name, 21);
        rxslot[slot].firmware_version = SetupMetaData.rx_firmware_version;
    } else {
        unpack_rxcmdframe_rxsetupdata_brief(data, rxslot[slot].device_name, &rxslot[slot].firmware_version);
    }

    if (link_task == LINK_TASK_TX_SET_LINK && slot == rx_selected) {
        // the receiver restarts with the mode it names; an answer to an older request names none
        if (SetupMetaData.rx_link_pending == (uint8_t)(mode_auto_pending | (band_auto_pending << 4))) {
            // one more frame, SET_LINK again, which acks this answer: the receiver restarts on that ack, while a data
            // frame would tell it the change was given up
            if (!link_restart_cnt) link_restart_cnt = 2;
        } else if (++mode_auto_mismatch >= MODE_AUTO_ANSWER_MISMATCH_MAX) { // the receiver will not take it
            mode_auto_pending = MODE_AUTO;
            link_task_reset();
        }
    } else if (link_task_to_all()) {
        link_task_answers |= (1 << slot);
        if (link_task_all_answered()) link_task_reset();
    } else if (link_task_slot == slot) {
        link_task_reset();
    }
}


// the receiver asks for a STARTUP that names its random. When it is another random than the last the receiver has lost
// its key, and gets a new one. False: this was not sent by it, or not in this cycle
bool receive_hello(tFrame* const frame, uint8_t slot)
{
    uint64_t hello;
    uint8_t mac[CRYPTO_HELLO_MAC_LEN];
    uint8_t* data = frame_data(frame);
    if (data[0] != FRAME_CMD_RX_HELLO || frame->data_len != 1 + 8 + CRYPTO_HELLO_MAC_LEN) return false;
    memcpy(&hello, data + 1, 8);
    crypto.HelloMac(mac, hello, fhss.Cycle(), slot);
    if (memcmp(data + 1 + 8, mac, CRYPTO_HELLO_MAC_LEN)) return false;
    if (hello == rxslot[slot].hello) return true;
    rxslot[slot].hello = hello;
    rxslot[slot].key_fresh = false;
    if (link_task_free()) link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, slot); // at once, not when its turn comes
    return true;
}


// a STORE goes out once, then its task waits for the time to store here too; the others until they are answered
bool link_task_cmd_due(void)
{
    return (link_task != LINK_TASK_NONE) && !(link_task == LINK_TASK_TX_STORE_RX_PARAMS && link_task_sent);
}


// with a privacy level the STARTUP deals the keys: it goes in a frame of its own, sealed with the static key
bool link_task_is_startup(void)
{
    return (link_task == LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP && crypto.PrivacyLevel());
}


uint8_t pack_txcmd(uint8_t* const data) // returns its length
{
    switch (link_task) {
    case LINK_TASK_TX_GET_RX_SETUPDATA:
    case LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP:
        data[0] = FRAME_CMD_GET_RX_SETUPDATA;
        break;
    case LINK_TASK_TX_GET_RX_SETUPDATA_WRELOAD:
        data[0] = FRAME_CMD_GET_RX_SETUPDATA_WRELOAD;
        break;
    case LINK_TASK_TX_SET_RX_PARAMS:
        return pack_txcmdframe_setrxparams(data);
    case LINK_TASK_TX_STORE_RX_PARAMS:
        data[0] = FRAME_CMD_STORE_RX_PARAMS;
        break;
    case LINK_TASK_TX_GET_RX_LOG:
        data[0] = FRAME_CMD_GET_RX_LOG;
        data[1] = rx_log_wanted;
        return 2;
    case LINK_TASK_TX_SET_LINK:
        data[0] = FRAME_CMD_SET_LINK;
        data[1] = mode_auto_pending;
        data[2] = band_auto_pending;
        return 3;
    }
    return 1;
}


// each cycle, before the next frame is made: the command that is over makes room for the next one
void link_task_update(void)
{
    // a command to a receiver that is not connected goes out once: the data frames and the other receivers come back
    // after it; a link change is given up with it (STORE ends on its own timer, a restart already counting down goes on)
    if (link_task != LINK_TASK_NONE && link_task != LINK_TASK_TX_STORE_RX_PARAMS && link_task_sent &&
        !slot_connected(link_task_slot) && !link_restart_cnt && !link_task_to_all()) {
        if (link_task == LINK_TASK_TX_SET_LINK) mode_auto_pending = MODE_AUTO;
        link_task_reset();
    }
    // a change to every receiver: also done when the ones still missing went away
    if (link_task_to_all() && link_task_sent && link_task_all_answered()) link_task_reset();

    link_task_from_queue();
    link_task_pick();
}


// what the CLI, the tool or the display ask for: now, or when the command that runs is over
void link_task_request(uint8_t task)
{
    if (!link_task_set(task)) link_task_queue_add(task);
}


// the receiver whose parameters, setup data and stats the Tx shows and sets
void tx_select_rx(uint8_t slot)
{
    if (slot >= Config.RxCount || slot == rx_selected) return;
    rx_selected = slot;
    SetupMetaData.rx_available = false;
    rxslot[slot].setup_known = false; // its setup is fetched for the parameters
    link_task_reset();
    stats.Clear();
#ifdef USE_DISPLAY
    autopilot_info.Init();
#endif
}


#endif // TX_COMMANDS_H
