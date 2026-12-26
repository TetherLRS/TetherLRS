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
bool one_way_counted; // this session has a number of its own
uint8_t store_slots; // the receivers that were there when a STORE began, a bit each


bool link_one_way(void) { return (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF); }


void link_task_init(void)
{
    link_task = LINK_TASK_NONE;
    link_task_slot = 0;
    link_task_delay_ms = 0;
    link_task_sent = false;
    link_startup_cnt = 0;
    one_way_counted = false;

    doParamsStore = false;
}


// the receivers take only a newer one: it must not come twice, also when the power goes now
void one_way_count(void)
{
    if (one_way_counted) return;
    one_way_counted = true;
    Setup.OneWayCount++;
    setup_store();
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
        rxslot[slot].setup_known = false; // both or none: what is not there has to be asked for
        if (slot == rx_selected) SetupMetaData.rx_available = false;
        break;
    case LINK_TASK_TX_STORE_RX_PARAMS: // store rx parameters
        link_task_delay_ms = (link_one_way()) ? 500 + 3 * Config.frame_rate_ms : 2000 + 24 * Config.frame_rate_ms; // at most
        store_slots |= slots_connected();
        break;
    case LINK_TASK_TX_SET_RX_PARAMS: // the receiver, or every connected one, answers it, or it ends here
        link_task_delay_ms = 5000 + ((net_on()) ? 24 * Config.frame_rate_ms : 0);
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
uint8_t link_task_queue[4]; // each of them once
uint8_t link_task_queue_len;

void link_task_queue_add(uint8_t task)
{
    for (uint8_t i = 0; i < link_task_queue_len; i++) if (link_task_queue[i] == task) return; // already waiting
    if (link_task_queue_len < sizeof(link_task_queue)) link_task_queue[link_task_queue_len++] = task;
}


// it is on its way, or still to go
bool link_task_there(uint8_t task)
{
    for (uint8_t i = 0; i < link_task_queue_len; i++) if (link_task_queue[i] == task) return true;
    return (link_task == task);
}


bool link_task_sets(void) { return link_task_there(LINK_TASK_TX_SET_RX_PARAMS); }


// what changes now would be stored by this end only
bool setup_storing(void) { return (doParamsStore || link_task_there(LINK_TASK_TX_STORE_RX_PARAMS)); }


// what ends the link has to wait: the receivers would be left with other settings
bool setup_on_its_way(void) { return (link_task_sets() || setup_storing()); }


void link_task_from_queue(void)
{
    if (!link_task_queue_len || !link_task_free()) return;
    uint8_t task = link_task_queue[0];
    link_task_queue_len--;
    for (uint8_t i = 0; i < link_task_queue_len; i++) link_task_queue[i] = link_task_queue[i + 1];
    bool stores = (task == LINK_TASK_TX_STORE_RX_PARAMS);
    if (connected() || (stores && (store_slots || link_one_way()))) {
        link_task_set(task);
    } else if (stores) {
        doParamsStore = true;
    }
}


// called each cycle with no task running: which receiver gets a setup request. One that asks for its key comes first,
// then a connected one that has not answered since it connected, and the request stays until it answers. One that is not
// connected gets a STARTUP with its key: every cycle while no receiver at all is connected, else one cycle in eight so
// the data keeps flowing.
void link_task_pick(void)
{
    if (link_task != LINK_TASK_NONE || bind.IsInBind()) return;
    if (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF) { // a silent receiver never asks for the keys
        if (!crypto.PrivacyLevel()) return;
        if (!fhss.MeetsNext()) {
            if (++link_startup_cnt < ONE_WAY_STARTUP_CYCLES) return;
            link_startup_cnt = 0;
        }
        one_way_count();
        link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, (link_task_slot + 1) % Config.RxCount);
        return;
    }

    for (uint8_t s = 0; s < Config.RxCount; s++) {
        if (rxslot[s].asks) { link_task_set(LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP, s); return; }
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
    if (!frame_cmd_whole(frame)) return;

    if (data[0] == FRAME_CMD_RX_LOG && slot == rx_selected) {
        memcpy(&rx_log, data, (frame->data_len < sizeof(rx_log)) ? frame->data_len : sizeof(rx_log));
        if (rx_log.num > EVENT_LOG_PAGE_NUM) rx_log.num = EVENT_LOG_PAGE_NUM;
        rx_log_here = (rx_log.page == rx_log_wanted);
        if (link_task == LINK_TASK_TX_GET_RX_LOG && rx_log_here) link_task_reset();
        return;
    }
    if (data[0] == FRAME_CMD_RX_UPDATE && slot == rx_selected) {
        rx_update.Write(data + 1, frame->data_len - 1);
        return;
    }
    if (data[0] != FRAME_CMD_RX_SETUPDATA) return;

    const tRxCmdFrameRxSetupData* const rx_setupdata = (tRxCmdFrameRxSetupData*)data;
    rxslot[slot].setup_known = true;
    rxslot[slot].key_tag = rx_setupdata->key_tag;
    rxslot[slot].bands = rx_setupdata->FrequencyBand_allowed_mask;
    rxslot[slot].modes = rx_setupdata->Mode_allowed_mask;
    rxslot[slot].regions = rx_setupdata->regions;
    bool knows = true;
    if (slot == rx_selected) {
        tRxSetup wanted = Setup.Rx;
        unpack_rxcmdframe_rxsetupdata(data);
        if (link_task_sets() && SetupMetaData.rx_setup_layout == SETUPLAYOUT && memcmp(&wanted, &Setup.Rx, sizeof(wanted))) {
            knows = false; // it answers an earlier command
            Setup.Rx = wanted;
        }
        strbufstrcpy(rxslot[slot].device_name, SetupMetaData.rx_device_name, 21);
        rxslot[slot].firmware_version = SetupMetaData.rx_firmware_version;
    } else {
        unpack_rxcmdframe_rxsetupdata_brief(data, rxslot[slot].device_name, &rxslot[slot].firmware_version);
    }

    if (link_task == LINK_TASK_TX_SET_RX_PARAMS && !knows) return;
    if (link_task_to_all()) {
        link_task_answers |= (1 << slot);
        if (link_task_all_answered()) link_task_reset();
    } else if (link_task_slot == slot && link_task != LINK_TASK_TX_STORE_RX_PARAMS) { // that one is not answered: this came late
        link_task_reset();
    }
}


// the receiver asks for a STARTUP that names its random. When it is another random than the last the receiver has lost
// its key, and gets a new one
void receive_hello(tFrame* const frame, uint8_t slot)
{
    uint64_t hello;
    memcpy(&hello, frame_data(frame) + 1, 8);
    rxslot[slot].asks = true;
    if (hello == rxslot[slot].hello) return;
    rxslot[slot].hello = hello;
    rxslot[slot].key_fresh = false;
}


// a STORE is one payload, which goes until every receiver that was there has it, also one that is not heard for a moment:
// one that missed it would be left behind with the old settings
bool link_task_stores(void) { return (link_task == LINK_TASK_TX_STORE_RX_PARAMS && link_task_sent && sender.Pending(LINK_LANE_A)); }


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
        return pack_txcmdframe_setrxparams(data, FRAME_CMD_SET_RX_PARAMS);
    case LINK_TASK_TX_STORE_RX_PARAMS: // with all of them: one that missed a change would be left behind with the old ones
        return pack_txcmdframe_setrxparams(data, FRAME_CMD_STORE_RX_PARAMS);
    case LINK_TASK_TX_GET_RX_LOG:
        data[0] = FRAME_CMD_GET_RX_LOG;
        data[1] = rx_log_wanted;
        return 2;
    }
    return 1;
}


// the receiver whose parameters, setup data and stats the Tx shows and sets
void tx_select_rx(uint8_t slot)
{
    if (slot < Config.RxCount) rx_wanted = slot;
}


// what was asked for the last one goes out first: it would be lost, or go to the new one with the settings of the last
void rx_select_update(void)
{
    if (rx_wanted == rx_selected || link_task_queue_len) return;
    if (link_task != LINK_TASK_NONE && link_task != LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP) return;

    rx_selected = rx_wanted;
    SetupMetaData.rx_available = false;
    rxslot[rx_selected].setup_known = false; // its setup is fetched for the parameters
    link_task_reset();
    stats.Clear();
#ifdef USE_DISPLAY
    autopilot_info.Init();
#endif
}


// each cycle, before the next frame is made: the command that is over makes room for the next one
void link_task_update(void)
{
    // a command to a receiver that is not connected goes out once: the data frames and the other receivers come back
    // after it (STORE ends on its own timer)
    if (link_task != LINK_TASK_NONE && link_task != LINK_TASK_TX_STORE_RX_PARAMS && link_task_sent &&
        !slot_connected(link_task_slot) && !link_task_to_all()) {
        link_task_reset();
    }
    // a change to every receiver: also done when the ones still missing went away
    if (link_task_to_all() && link_task_sent && link_task_all_answered()) link_task_reset();

    if (link_task == LINK_TASK_TX_STORE_RX_PARAMS && link_task_sent && !sender.Pending(LINK_LANE_A)) { // they all have it
        doParamsStore = true;
        link_task_reset();
    }

    // one that cannot go out, as on a channel that is always taken, lets the next one come
    if (link_task == LINK_TASK_TX_GET_RX_SETUPDATA_STARTUP && !link_task_sent && link_task_queue_len) link_task_reset();

    link_task_from_queue();
    rx_select_update();
    link_task_pick();
}


// what the CLI, the tool or the display ask for: now, or when the command that runs is over
void link_task_request(uint8_t task)
{
    if (task == LINK_TASK_TX_STORE_RX_PARAMS && !setup_storing()) store_slots = slots_connected(); // may be out of reach when its turn comes
    if (!link_task_set(task)) link_task_queue_add(task);
}


#endif // TX_COMMANDS_H
