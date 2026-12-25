//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
// after mLRS's MAVLink handling, Copyright (c) OlliW, www.olliw.eu
//*******************************************************
// Rx Ser Link Mode = mavlink, mavlinkX: between the ground stations and the link
//*******************************************************
// Whole messages pass in both directions. With a second port (Tx Ser Port 2) they are routed: each one gets what is for it.
//
//   port 1, 2 --> parser --> to_link   --> getbuf()   --> the link
//   port 1, 2 <-- parser <-- from_link <-- putbuf()   <-- the link
//
// The Tx module itself is a MAVLink component (Tx Mav Component): its settings are parameters a ground station can change.
#ifndef MAVLINK_INTERFACE_TX_H
#define MAVLINK_INTERFACE_TX_H
#pragma once


#include "../common/link_messages.h"
#define FASTMAVLINK_ROUTER_LINKS_MAX  3 // the link, and the two ports
#define FASTMAVLINK_ROUTER_COMPONENTS_MAX  12
#define FASTMAVLINK_ROUTER_LINK_PROPERTY_DEFAULT  FASTMAVLINK_ROUTER_LINK_PROPERTY_FLAG_ALWAYS_SEND_HEARTBEAT
#include "../common/mavlink/out/lib/fastmavlink_router.h"
#include "tasks.h"
#ifdef USE_DISPLAY
#include "autopilot_info.h"
#endif


extern volatile uint32_t millis32(void);
extern bool connected_and_rx_setup_available(void);
extern bool serial_link_up(void);
extern bool serial_data_old(void);
extern bool link_packs(void);
extern bool link_task_free(void);
extern uint8_t tx_rx_selected(void);
extern tGlobalConfig Config;
extern tSerialPorts Serials;
extern tTxTasks tasks;


// the mode's own, see link_memory_owner
struct tTxMavlinkMemory
{
    tMavlinkParser port[2]; // the messages coming from the ground stations
    // and from the receivers, whose streams are not one. What a cycle brings waits in from_link, each payload behind
    // its slot and length
    tMavlinkParser link[RX_SLOT_NUM];
    fmavx_status_t link_short[RX_SLOT_NUM]; // the short form's parser has but one, it is put aside for the next receiver's payload
    tFifo<uint8_t,512> from_link; // a payload of each of four receivers, two of bonded lanes
    uint8_t slot; // the payload being parsed: its receiver, and its bytes still in from_link
    uint8_t left;
    tFifo<uint8_t,512> to_link; // MUST hold the longest message
    fmav_message_t work; // for the short form
    uint8_t buf[LINK_MAVLINK_LEN_MAX];
};


class tTxMavlink
{
  public:
    void Init(tTxMavlinkMemory* const _mem);
    void Do(void);
    void FrameLost(uint8_t slot) { if (mine() && slot < RX_SLOT_NUM) mem->link[slot].Reset(); } // bytes are missing
    void LinkRestarted(void); // the payloads start over
    void ModeChanged(void) { fmavX_config_compression(mode_is_slow(Config.Mode)); }

    void putbuf(uint8_t slot, uint8_t* const buf, uint16_t len); // from the link
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) { take(); return mem->to_link.GetBuf(buf, len_max); } // for it
    uint16_t put_waiting(void) { return (mine()) ? mem->from_link.Available() : 0; } // of putbuf(), for the serial port
    void flush(void);

  private:
    bool mine(void) const { return link_memory_owner == this; }
    void take(void);

    bool routed(void) const { return port[1] != nullptr; }
    void link_drop(void) { mem->from_link.Flush(); mem->left = 0; }
    void link_do(void);
    void port_do(void);
    void to_link(tMavlinkParser* const m);
    void send(uint8_t* const buf, uint16_t len); // a message of its own

    tTxMavlinkMemory* mem;
    tSerialBase* port[2]; // the second one can be missing
    uint8_t port_turn;
    fmav_status_t status; // of the messages made here
    uint32_t radio_status_ms;

    // the component

    typedef enum {
        ASK_NONE = 0,
        ASK_PARAM       = 0x01,
        ASK_VERSION     = 0x02,
        ASK_HEARTBEAT   = 0x04,
    } COMPONENT_ASK_ENUM;

    typedef enum {
        STORE_NONE = 0,
        STORE_RX,
        STORE_TX,
    } COMPONENT_STORE_ENUM;

    // the parameters: three of its own, then those of SetupParameter[] but for its first one, the bind phrase as a text
    typedef enum {
        PARAM_PSTORE = 0,
        PARAM_CONFIG_ID,
        PARAM_BINDPHRASE,
        PARAM_OWN_NUM,
        PARAM_NUM = SETUP_PARAMETER_NUM + PARAM_OWN_NUM - 1,
    } COMPONENT_PARAM_ENUM;

    bool component_on(void) const { return Setup.Tx[Config.ConfigId].MavlinkComponent == TX_MAVLINK_COMPONENT_ENABLED; }
    void component_do(uint32_t now_ms);
    void component_handle(tMavlinkParser* const m);
    void component_command(uint16_t id, uint32_t param1, const fmav_result_t* const r);
    static uint8_t setup_idx(uint8_t param) { return param - PARAM_OWN_NUM + 1; }
    const char* param_name(uint8_t param) const;
    int16_t param_find(const char* const name) const;
    uint8_t param_type(uint8_t param) const;
    bool param_set(uint8_t param, float value);
    void send_param(uint8_t param);
    void send_heartbeat(void);
    void send_version(void);

    uint8_t asked;
    uint8_t param_next;
    bool param_list; // all of them, one after the other
    uint32_t param_ms;
    uint32_t heartbeat_ms;
    uint8_t store; // the settings are to be stored: the receiver's first
    uint32_t store_ms;
};


void tTxMavlink::Init(tTxMavlinkMemory* const _mem)
{
    mem = _mem;
    link_memory_owner = nullptr;

    port[0] = Serials.serial; // sorted out in Serials.Init()
    port[1] = nullptr;
    switch (Setup.Tx[Config.ConfigId].SerialPort2) {
    case TX_SERIAL_PORT2_SERIAL:
    case TX_SERIAL_PORT2_SERIAL2:
    case TX_SERIAL_PORT2_WIRELESS_BRIDGE:
        port[1] = Serials.serial2;
        break;
    }
    if (!port[0] || port[0] == port[1]) while(1){} // must not happen
    port_turn = 0;

    fmav_init();
    fmav_router_init();
    fmavX_init();
    ModeChanged();

    status = {};
    radio_status_ms = millis32();
#ifdef USE_DISPLAY
    autopilot_info.Init();
#endif

    asked = ASK_NONE;
    param_next = 0;
    param_list = false;
    param_ms = 0;
    heartbeat_ms = millis32();
    store = STORE_NONE;
    store_ms = 0;
}


void tTxMavlink::take(void)
{
    if (mine()) return;
    link_memory_owner = this;
    for (uint8_t n = 0; n < 2; n++) mem->port[n].Init();
    for (uint8_t s = 0; s < RX_SLOT_NUM; s++) { mem->link[s].Init(); mem->link_short[s] = {}; }
    mem->slot = 0;
    mem->to_link.Init();
    link_drop();
}


// what of the payloads waits to be parsed goes with them; only the slow modes shorten the payloads
void tTxMavlink::LinkRestarted(void)
{
    ModeChanged();
    if (!mine()) return;
    link_drop();
    for (uint8_t s = 0; s < RX_SLOT_NUM; s++) FrameLost(s);
}


void tTxMavlink::Do(void)
{
    uint32_t now_ms = millis32();

    if (!serial_link_up()) {
        if (mine()) link_drop();
#ifdef USE_DISPLAY
        autopilot_info.StreamBroken();
#endif
    }

    if (!SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode)) return;

    take();
    if (serial_data_old()) mem->to_link.Flush();

    link_do();
    port_do();

    if (!Setup.Tx[Config.ConfigId].SendRadioStatus || !serial_link_up()) {
        radio_status_ms = now_ms;
    } else if (now_ms - radio_status_ms >= 1000) {
        radio_status_ms = now_ms;
        uint8_t buf[FASTMAVLINK_MSG_RADIO_STATUS_FRAME_LEN_MAX];
        send(buf, link_radio_status(buf, 100, &status)); // no ground station looks at txbuf
        return; // one a loop
    }

    if (component_on()) component_do(now_ms);
}


void tTxMavlink::flush(void)
{
    if (mine()) mem->to_link.Flush();
    if (port[1]) port[1]->flush();
}


void tTxMavlink::send(uint8_t* const buf, uint16_t len)
{
    port[0]->putmsg(buf, len);
    if (port[1]) port[1]->putmsg(buf, len);
}


//-- from the link to the ports

void tTxMavlink::putbuf(uint8_t slot, uint8_t* const buf, uint16_t len)
{
    take();
    // whole or not at all, or the slots and lengths lose step
    if (slot >= RX_SLOT_NUM || !len || len > UINT8_MAX || !mem->from_link.HasSpace(len + 2)) return;
    mem->from_link.Put(slot);
    mem->from_link.Put(len);
    mem->from_link.PutBuf(buf, len);
}


// one message at a time, the main loop has other things to do
void tTxMavlink::link_do(void)
{
    while (mem->from_link.Available()) {
        if (!mem->left) {
            uint8_t slot = mem->from_link.Get();
            mem->left = mem->from_link.Get();
            if (slot != mem->slot) {
                mem->link_short[mem->slot] = fmavx_status;
                fmavx_status = mem->link_short[slot];
                mem->slot = slot;
            }
        }
        mem->left--;
        tMavlinkParser* m = &mem->link[mem->slot];
        if (!m->PutPlainOrShort(mem->from_link.Get())) continue;

        if (!routed()) {
            port[0]->putmsg(m->buf, m->Len());
        } else {
            fmav_router_handle_message(0, &m->result);
            for (uint8_t n = 0; n < 2; n++) if (fmav_router_send_to_link(1 + n)) port[n]->putmsg(m->buf, m->Len());
        }
#ifdef USE_DISPLAY
        if (mem->slot == tx_rx_selected()) autopilot_info.handle_msg(m);
#endif
        return;
    }
}


//-- from the ports to the link

void tTxMavlink::port_do(void)
{
    if (!mem->to_link.HasSpace(LINK_MAVLINK_LEN_MAX)) return;

    // in turns, if there is something
    if (!routed()) {
        port_turn = 0;
    } else if (port[1 - port_turn]->available()) {
        port_turn = 1 - port_turn;
    }
    uint8_t n = port_turn;

    tMavlinkParser* m = &mem->port[n];
    while (port[n]->available()) {
        if (!m->Put(port[n]->getc())) continue;
        bool up = true;
        if (routed()) {
            fmav_router_handle_message(1 + n, &m->result);
            if (fmav_router_send_to_link(2 - n)) port[1 - n]->putmsg(m->buf, m->Len());
            up = fmav_router_send_to_link(0);
        }
        if (up) to_link(m);
        if (component_on() && m->Known()) component_handle(m);
        return;
    }
}


void tTxMavlink::to_link(tMavlinkParser* const m)
{
    if (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_MAVLINK_X && !link_packs() && m->Known()) {
        mem->to_link.PutBuf(mem->buf, m->Shorten(mem->buf, &mem->work));
    } else {
        mem->to_link.PutBuf(m->buf, m->Len());
    }
}


//-------------------------------------------------------
// The component
//-------------------------------------------------------
// MissionPlanner: connects only when there is an autopilot, wants its Refresh Params, does not take over a PARAM_VALUE it
// has not asked for, and sends MAV_CMD_PREFLIGHT_STORAGE some 10 s after Write Params.

#define MAVLINK_VID  0x16D0
#define MAVLINK_PID  0x0FCB


void tTxMavlink::component_do(uint32_t now_ms)
{
    if (now_ms - heartbeat_ms >= 1000) {
        heartbeat_ms = now_ms;
        asked |= ASK_HEARTBEAT;
    }
    if (param_list && now_ms - param_ms >= 50) {
        param_ms = now_ms;
        asked |= ASK_PARAM;
    }

    if (asked & ASK_PARAM) { // one a loop
        asked &=~ ASK_PARAM;
        send_param(param_next);
        if (++param_next >= PARAM_NUM) param_list = false;
    } else if (asked & ASK_VERSION) {
        asked &=~ ASK_VERSION;
        send_version();
    } else if (asked & ASK_HEARTBEAT) {
        asked &=~ ASK_HEARTBEAT;
        send_heartbeat();
    }

    if (store == STORE_RX) {
        tasks.Set(TASK_RX_PARAM_SET);
        store = STORE_TX;
        store_ms = now_ms;
    } else if (store == STORE_TX) {
        if (now_ms - store_ms < 50) return; // the answer leaves first
        if (connected_and_rx_setup_available() && !link_task_free()) return; // and the receiver has its settings
        tasks.Set(TASK_PARAM_STORE);
        store = STORE_NONE;
    }
}


void tTxMavlink::component_handle(tMavlinkParser* const m)
{
    fmav_result_t* const r = &m->result;
    if (!fmav_msg_result_is_for_me(RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO, r)) return;
    bool only_me = (r->target_sysid == RADIO_LINK_SYSTEM_ID && r->target_compid == MAV_COMP_ID_TELEMETRY_RADIO);

    switch (r->msgid) {
    case FASTMAVLINK_MSG_ID_PARAM_REQUEST_LIST:
        param_list = true;
        param_next = 0;
        param_ms = millis32() - 100;
        break;

    case FASTMAVLINK_MSG_ID_PARAM_REQUEST_READ: {
        fmav_param_request_read_t p;
        m->Decode(&p);
        int16_t i = (p.param_index < 0) ? param_find(p.param_id) : p.param_index;
        if (i < 0 || i >= PARAM_NUM) break;
        param_next = i;
        asked |= ASK_PARAM;
        break; }

    case FASTMAVLINK_MSG_ID_PARAM_SET: {
        if (!only_me) break;
        fmav_param_set_t p;
        m->Decode(&p);
        int16_t i = param_find(p.param_id);
        if (i < 0 || p.param_type != param_type(i)) break;
        param_set(i, p.param_value);
        param_next = i; // the answer says what it is now
        asked |= ASK_PARAM;
        break; }

    case FASTMAVLINK_MSG_ID_COMMAND_LONG: {
        if (!only_me) break;
        fmav_command_long_t p;
        m->Decode(&p);
        component_command(p.command, p.param1, r);
        break; }

    case FASTMAVLINK_MSG_ID_COMMAND_INT: {
        if (!only_me) break;
        fmav_command_int_t p;
        m->Decode(&p);
        component_command(p.command, p.param1, r);
        break; }
    }
}


void tTxMavlink::component_command(uint16_t id, uint32_t param1, const fmav_result_t* const r)
{
    bool known = (id == MAV_CMD_REQUEST_PROTOCOL_VERSION || id == MAV_CMD_REQUEST_AUTOPILOT_CAPABILITIES ||
                  (id == MAV_CMD_REQUEST_MESSAGE &&
                   (param1 == FASTMAVLINK_MSG_ID_AUTOPILOT_VERSION || param1 == FASTMAVLINK_MSG_ID_PROTOCOL_VERSION)));
    if (known) asked |= ASK_VERSION; // MAVLink has nothing for the protocol's any more, the autopilot's says it is 2

    uint8_t buf[FASTMAVLINK_MSG_COMMAND_ACK_FRAME_LEN_MAX];
    send(buf, fmav_msg_command_ack_pack_to_frame_buf(
        buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO,
        id, (known) ? MAV_RESULT_ACCEPTED : MAV_RESULT_DENIED, 0, 0, r->sysid, r->compid, &status));
}


//-- its parameters

const char* tTxMavlink::param_name(uint8_t param) const
{
    switch (param) {
    case PARAM_PSTORE: return "PSTORE";
    case PARAM_CONFIG_ID: return "CONFIG ID";
    case PARAM_BINDPHRASE: return "BIND_PHRASE_U32";
    }
    return SetupParameter[setup_idx(param)].m_name;
}


int16_t tTxMavlink::param_find(const char* const name) const
{
    for (uint8_t i = 0; i < PARAM_NUM; i++) if (!strncmp(name, param_name(i), 16)) return i; // 16 need no end
    return -1;
}


uint8_t tTxMavlink::param_type(uint8_t param) const
{
    if (param == PARAM_BINDPHRASE) return MAV_PARAM_TYPE_UINT32;
    if (param < PARAM_OWN_NUM || SetupParameter[setup_idx(param)].type == SETUP_PARAM_TYPE_LIST) return MAV_PARAM_TYPE_UINT8;
    return MAV_PARAM_TYPE_INT8;
}


// a value the CLI would refuse is refused here too
bool tTxMavlink::param_set(uint8_t param, float value)
{
    uint8_t v[4]; // a float carries the bytes of any type
    memcpy(v, &value, 4);

    switch (param) {
    case PARAM_PSTORE:
        if (v[0]) store = STORE_RX;
        return true;
    case PARAM_CONFIG_ID:
        if (v[0] >= SETUP_CONFIG_NUM) return false;
        Setup._ConfigId = v[0];
        return true;
    case PARAM_BINDPHRASE: {
        uint32_t phrase;
        memcpy(&phrase, v, 4);
        bindphrase_from_u32(Setup.Common[Config.ConfigId].BindPhrase, phrase);
        break; }
    default: {
        bool rx_changed;
        int32_t i = (param_type(param) == MAV_PARAM_TYPE_INT8) ? (int8_t)v[0] : v[0];
        if (!param_set_val_fromint(&rx_changed, i, setup_idx(param))) return false;
        }
    }

    setup_sanitize_config(Config.ConfigId);
    // what would end this very conversation is not to be set from here
    Setup.Tx[Config.ConfigId].MavlinkComponent = TX_MAVLINK_COMPONENT_ENABLED;
    if (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT) Setup.Rx.SerialLinkMode = SERIAL_LINK_MODE_MAVLINK;
    return true;
}


void tTxMavlink::send_param(uint8_t param)
{
    fmav_param_value_t p = {};
    uint8_t v[4] = {};
    switch (param) {
    case PARAM_PSTORE: break;
    case PARAM_CONFIG_ID: v[0] = Setup._ConfigId; break;
    case PARAM_BINDPHRASE: {
        uint32_t phrase = u32_from_bindphrase(Setup.Common[Config.ConfigId].BindPhrase);
        memcpy(v, &phrase, 4);
        break; }
    default: v[0] = *(uint8_t*)SetupParameterPtr(setup_idx(param));
    }
    memcpy(&p.param_value, v, 4);
    p.param_type = param_type(param);
    p.param_count = PARAM_NUM;
    p.param_index = param;
    const char* const name = param_name(param);
    memcpy(p.param_id, name, (strlen(name) < sizeof(p.param_id)) ? strlen(name) : sizeof(p.param_id));

    uint8_t buf[FASTMAVLINK_MSG_PARAM_VALUE_FRAME_LEN_MAX];
    send(buf, fmav_msg_param_value_encode_to_frame_buf(buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO, &p, &status));
}


void tTxMavlink::send_heartbeat(void)
{
    uint8_t buf[FASTMAVLINK_MSG_HEARTBEAT_FRAME_LEN_MAX];
    send(buf, fmav_msg_heartbeat_pack_to_frame_buf(
        buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO,
        MAV_TYPE_GENERIC, MAV_AUTOPILOT_INVALID, MAV_MODE_FLAG_SAFETY_ARMED, 0, MAV_STATE_ACTIVE, &status));
}


void tTxMavlink::send_version(void)
{
    fmav_autopilot_version_t p = {};
    p.capabilities = MAV_PROTOCOL_CAPABILITY_MAVLINK2 | MAV_PROTOCOL_CAPABILITY_PARAM_ENCODE_BYTEWISE | MAV_PROTOCOL_CAPABILITY_COMMAND_INT;
    p.flight_sw_version = VERSION;
    p.vendor_id = MAVLINK_VID;
    p.product_id = MAVLINK_PID;

    uint8_t buf[FASTMAVLINK_MSG_AUTOPILOT_VERSION_FRAME_LEN_MAX];
    send(buf, fmav_msg_autopilot_version_encode_to_frame_buf(buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO, &p, &status));
}


#endif // MAVLINK_INTERFACE_TX_H
