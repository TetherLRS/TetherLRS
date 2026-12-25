//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
// after mLRS's MAVLink handling, Copyright (c) OlliW, www.olliw.eu
//*******************************************************
// Rx Ser Link Mode = mavlink, mavlinkX: between the autopilot and the link
//*******************************************************
// Whole messages pass in both directions. The autopilot is told how the link is, and how much it may send. The tool and
// the autopilot can restart the receiver into its boot loader and start a bind: in every mode, see rx_cli.h.
#ifndef MAVLINK_INTERFACE_RX_H
#define MAVLINK_INTERFACE_RX_H
#pragma once


#include "../common/link_messages.h"
#include "flow_control.h"
#if defined ESP8266 || defined ESP32 // it takes about 3 KB of RAM, which STM32 receivers may not have
  #define USE_MAVLINK_COALESCE
  #include "../common/mavlink_coalesce.h"
#endif


extern volatile uint32_t millis32(void);
extern bool connected(void);
extern bool serial_data_old(void);
extern uint16_t rx_link_data_up(void);
extern uint16_t rx_link_data_max(void);
extern bool link_packs(void);

void rxcli_handle_command(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid); // rx_cli.h


#define REBOOT_SHUTDOWN_MAGIC         1234321
#if defined ESP8266 || defined ESP32
  #define REBOOT_SHUTDOWN_MAGIC_ACK   (REBOOT_SHUTDOWN_MAGIC + 1) // says so to the tool
#else
  #define REBOOT_SHUTDOWN_MAGIC_ACK   REBOOT_SHUTDOWN_MAGIC
#endif


// the mode's own, see link_memory_owner
struct tRxMavlinkMemory
{
    tMavlinkParser port; // the message coming from the autopilot
    tMavlinkParser link; // and from the ground
    tFifo<uint8_t,512> to_link; // MUST hold the longest message
#ifdef USE_MAVLINK_COALESCE
    tMavlinkCoalesce to_link_newest; // in its place with Rx Mav Coalesce
#endif
    fmav_message_t work; // for the short form
    uint8_t buf[LINK_MAVLINK_LEN_MAX];
};


//-------------------------------------------------------
// The autopilot
//-------------------------------------------------------

class tRxAutoPilot
{
  public:
    void Init(void) { sysid = 0; version = 0; asked_ms = heard_ms = 0; }

    void Heartbeat(tMavlinkParser* const m)
    {
        fmav_heartbeat_t hb;
        m->Decode(&hb);
        if (hb.autopilot != MAV_AUTOPILOT_INVALID) px4 = (hb.autopilot == MAV_AUTOPILOT_PX4);
        if (hb.autopilot != MAV_AUTOPILOT_ARDUPILOTMEGA) return;
        sysid = m->result.sysid;
        heard_ms = millis32();
    }

    void Version(tMavlinkParser* const m)
    {
        if (!sysid || m->result.sysid != sysid) return;
        fmav_autopilot_version_t v;
        m->Decode(&v);
        version = v.flight_sw_version;
    }

    // true: its version is to be asked for
    bool Do(uint32_t now_ms)
    {
        if (!sysid) return false;
        if (now_ms - heard_ms > 2500) { Init(); return false; }
        if (version || now_ms - asked_ms <= 250) return false;
        asked_ms = now_ms;
        return true;
    }

    bool IsPx4(void) const { return px4; }
    bool HasMFtpFlowControl(void) const { return version >= 0x04060000; } // ArduPilot 4.6
    bool HasRadioLinkStats(void) const { return version >= 0x04070000; } // 4.7

    uint8_t sysid; // of an ArduPilot; 0: none is there

  private:
    bool px4 = false; // the last one heard
    uint32_t version; // a byte each: major, minor, patch, type; 0: not known
    uint32_t heard_ms;
    uint32_t asked_ms;
};


//-------------------------------------------------------
// The handler
//-------------------------------------------------------

class tRxMavlink
{
  public:
    void Init(tRxMavlinkMemory* const _mem);
    void Do(void);
    void FrameLost(void) { if (mine()) mem->link.Reset(); } // bytes are missing
    void ModeChanged(void) { fmavX_config_compression(mode_is_slow(Config.Mode)); }

    void putbuf(const uint8_t* const buf, uint16_t len); // from the link
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max); // for it
    uint16_t queued(void); // so much of it waits
    void flush(void) { if (mine()) queue_flush(); }

    void HandleCommand(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid); // restart into the boot loader, bind

  private:
    bool mine(void) const { return link_memory_owner == this; }
    void take(void);

    // for the link
    void port_do(void);
    void look_at(tMavlinkParser* const m);
    bool coalesce(void);
    bool queue_has_space(void);
    void queue_put(uint8_t* const buf, uint16_t len, const fmav_result_t* const r);
    uint16_t queue_len(void);
    void queue_flush(void);

    // for the autopilot
    bool for_autopilot(tMavlinkParser* const m);
    void tell_txbuf(uint32_t now_ms);
    void send_link_stats(void);
    void send_link_information(uint32_t now_ms);
    void ask_version(void);

    void command_do(uint32_t now_ms);

    tRxMavlinkMemory* mem;
    fmav_status_t status; // of the messages made here
    tRxAutoPilot autopilot;
    tRxFlowControl flow;
    bool coalesced; // the setting can change at any time, then both queues begin empty

    uint32_t done_ms;
    uint32_t stats_ms;
    uint32_t information_ms;
    int8_t information_power_dbm;

    // a command takes effect when it came twice, with 1 and with 2 as the confirmation
    struct {
        uint16_t id;
        uint8_t sysid; // who sent it
        uint8_t compid;
        uint8_t result;
        uint8_t state; // 1: came once, 2: is to be done
        bool answer;
        uint32_t tdo_ms;
    } command;
};


void tRxMavlink::Init(tRxMavlinkMemory* const _mem)
{
    mem = _mem;
    link_memory_owner = nullptr;

    fmav_init();
    fmavX_init();
    ModeChanged();

    status = {};
    autopilot.Init();
    flow.Init(millis32());
    command = {};
    done_ms = stats_ms = information_ms = 0;
    information_power_dbm = INT8_MAX;
}


void tRxMavlink::take(void)
{
    if (mine()) return;
    link_memory_owner = this;
    mem->port.Init();
    mem->link.Init();
#ifdef USE_MAVLINK_COALESCE
    mem->to_link_newest.Init();
#endif
    coalesced = coalesce();
    queue_flush();
}


void tRxMavlink::Do(void)
{
    uint32_t now_ms = millis32();

    command_do(now_ms);

    if (!SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode)) return;

    take();
    if (serial_data_old() || coalesce() != coalesced) {
        coalesced = coalesce();
        queue_flush();
    }

    port_do();
    if (now_ms == done_ms) return; // the rest goes by the time
    done_ms = now_ms;
    tell_txbuf(now_ms);
    if (autopilot.Do(now_ms)) ask_version();
    if (connected() && autopilot.HasRadioLinkStats() && now_ms - stats_ms >= 100) {
        stats_ms = now_ms;
        send_link_stats();
        send_link_information(now_ms);
    }
}


//-- from the autopilot to the link

// one message at a time, the main loop has other things to do
void tRxMavlink::port_do(void)
{
    if (!queue_has_space()) return;

    tMavlinkParser* m = &mem->port;
    while (serial->available()) {
        if (!m->Put(serial->getc())) continue;
        if (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_MAVLINK_X && !link_packs() && m->Known()) {
            queue_put(mem->buf, m->Shorten(mem->buf, &mem->work), &m->result);
        } else {
            queue_put(m->buf, m->Len(), &m->result);
        }
        look_at(m);
        return;
    }
}


void tRxMavlink::look_at(tMavlinkParser* const m)
{
    bool is_autopilot = (Setup.Rx.SendRadioStatus != RX_SEND_RADIO_STATUS_OFF && m->result.compid == MAV_COMP_ID_AUTOPILOT1);

    switch (m->result.msgid) {
    case FASTMAVLINK_MSG_ID_HEARTBEAT:
        if (is_autopilot) autopilot.Heartbeat(m);
        break;
    case FASTMAVLINK_MSG_ID_AUTOPILOT_VERSION:
        if (is_autopilot) autopilot.Version(m);
        break;
    case FASTMAVLINK_MSG_ID_COMMAND_LONG: {
        fmav_command_long_t cmd;
        m->Decode(&cmd);
        HandleCommand(&cmd, m->result.sysid, m->result.compid);
        rxcli_handle_command(&cmd, m->result.sysid, m->result.compid);
        break; }
    }
}


uint16_t tRxMavlink::getbuf(uint8_t* const buf, uint16_t len_max)
{
    take();
    uint16_t len = 0;
#ifdef USE_MAVLINK_COALESCE
    if (coalesced) {
        while (len < len_max && mem->to_link_newest.Available()) buf[len++] = mem->to_link_newest.Get();
    } else
#endif
    len = mem->to_link.GetBuf(buf, len_max);
    flow.Sent(len);
    return len;
}


uint16_t tRxMavlink::queued(void)
{
    take();
    return queue_len() + serial->bytes_available() + mem->port.Unfinished();
}


bool tRxMavlink::coalesce(void)
{
#ifdef USE_MAVLINK_COALESCE
    return Setup.Rx.MavCoalesce;
#else
    return false;
#endif
}


bool tRxMavlink::queue_has_space(void)
{
#ifdef USE_MAVLINK_COALESCE
    if (coalesced) return mem->to_link_newest.HasSpace(LINK_MAVLINK_LEN_MAX);
#endif
    return mem->to_link.HasSpace(LINK_MAVLINK_LEN_MAX);
}


void tRxMavlink::queue_put(uint8_t* const buf, uint16_t len, const fmav_result_t* const r)
{
#ifdef USE_MAVLINK_COALESCE
    if (coalesced) { mem->to_link_newest.Put(buf, len, r->msgid, r->sysid, r->compid); return; }
#endif
    mem->to_link.PutBuf(buf, len);
}


uint16_t tRxMavlink::queue_len(void)
{
#ifdef USE_MAVLINK_COALESCE
    if (coalesced) return mem->to_link_newest.Available();
#endif
    return mem->to_link.Available();
}


void tRxMavlink::queue_flush(void)
{
#ifdef USE_MAVLINK_COALESCE
    mem->to_link_newest.Flush();
#endif
    mem->to_link.Flush();
}


//-- from the link to the autopilot

void tRxMavlink::putbuf(const uint8_t* const buf, uint16_t len)
{
    take();
    tMavlinkParser* m = &mem->link;
    for (uint16_t i = 0; i < len; i++) {
        if (m->PutPlainOrShort(buf[i]) && for_autopilot(m)) serial->putmsg(m->buf, m->Len());
    }
}


// false: not to be passed on
bool tRxMavlink::for_autopilot(tMavlinkParser* const m)
{
    // The parameters as one file by MAVFTP come in one go, which fills any buffer where the serial is much faster than the
    // link and the autopilot heeds no txbuf. For a name it does not know it says so, and the ground station takes the
    // parameters one by one
    if (m->result.msgid == FASTMAVLINK_MSG_ID_FILE_TRANSFER_PROTOCOL && !autopilot.HasMFtpFlowControl() &&
        Config.SerialBaudrate > 30 * FRAME_BYTES_S(Config.FrameLenHalf, Config.frame_rate_ms)) {
        const uint8_t OPEN_FILE_RO = 4;
        uint8_t* p = m->Payload(); // network, system, component, then the file transfer's: seq(2) session opcode ... data at 12
        const char* const name = "@PARAM/param.pck";
        if (m->PayloadLen() >= 15 + strlen(name) && (p[2] == MAV_COMP_ID_AUTOPILOT1 || p[2] == MAV_COMP_ID_ALL) &&
            p[6] == OPEN_FILE_RO && !memcmp(p + 15, name, strlen(name))) {
            p[15 + 1] = 'x';
            m->NewCrc();
        }
    }

#ifdef USE_DRONECAN
    // Some versions of MissionPlanner send this unasked, and some of ArduPilot then flood the CAN bus they are heard on
    if (m->result.msgid == FASTMAVLINK_MSG_ID_COMMAND_LONG && dronecan.serial_on) {
        fmav_command_long_t cmd;
        m->Decode(&cmd);
        if (cmd.command == MAV_CMD_CAN_FORWARD) return false;
    }
#endif

    return true;
}


//-- the receiver's own messages for the autopilot

void tRxMavlink::tell_txbuf(uint32_t now_ms)
{
    if (Setup.Rx.SendRadioStatus == RX_SEND_RADIO_STATUS_OFF) return;

    uint8_t txbuf;
    if (connected()) {
        bool px4 = (Setup.Rx.SendRadioStatus == RX_SEND_RADIO_STATUS_METHOD_PX4) ||
                   (Setup.Rx.SendRadioStatus == RX_SEND_RADIO_STATUS_AUTO && autopilot.IsPx4());
        if (!flow.Do(now_ms, (px4) ? &flow_px4 : &flow_ardupilot, queued(),
                     rx_link_data_up(), Config.frame_rate_ms, stats.FreshFrames(), &txbuf)) return;
    } else {
        if (!flow.Idle(now_ms, &txbuf)) return;
    }

    uint8_t buf[FASTMAVLINK_MSG_RADIO_STATUS_FRAME_LEN_MAX];
    serial->putmsg(buf, link_radio_status(buf, txbuf, &status));
}


void tRxMavlink::send_link_stats(void)
{
    const bool one = (USE_ANTENNA1 || !USE_ANTENNA2);
    const bool two = (USE_ANTENNA2);

    fmav_mlrs_radio_link_stats_t p = {};
    p.target_system = autopilot.sysid;
    p.flags = MLRS_RADIO_LINK_STATS_FLAGS_RSSI_DBM;
    if (stats.last_antenna == ANTENNA_2) p.flags |= MLRS_RADIO_LINK_STATS_FLAGS_RX_RECEIVE_ANTENNA2;
    p.flags |= (stats.last_transmit_antenna == ANTENNA_2) ? MLRS_RADIO_LINK_STATS_FLAGS_RX_TRANSMIT_ANTENNA2 : MLRS_RADIO_LINK_STATS_FLAGS_RX_TRANSMIT_ANTENNA1;
    if (stats.received_antenna == ANTENNA_2) p.flags |= MLRS_RADIO_LINK_STATS_FLAGS_TX_RECEIVE_ANTENNA2;
    p.flags |= (stats.received_transmit_antenna == ANTENNA_2) ? MLRS_RADIO_LINK_STATS_FLAGS_TX_TRANSMIT_ANTENNA2 : MLRS_RADIO_LINK_STATS_FLAGS_TX_TRANSMIT_ANTENNA1;

    // UINT8_MAX, INT8_MAX: there is none, or it is not known
    p.rx_LQ_rc = stats.GetLQ_link();
    p.rx_LQ_ser = stats.GetLQ_serial();
    p.rx_rssi1 = (one) ? rssi_i8_to_mavradio(stats.last_rssi1, connected()) : UINT8_MAX;
    p.rx_snr1 = (one) ? stats.last_snr1 : INT8_MAX;
    p.rx_rssi2 = (two) ? rssi_i8_to_mavradio(stats.last_rssi2, connected()) : UINT8_MAX;
    p.rx_snr2 = (two) ? stats.last_snr2 : INT8_MAX;
    p.tx_LQ_ser = (connected()) ? stats.received_LQ_serial : 0;
    p.tx_rssi1 = rssi_i8_to_mavradio(stats.received_rssi, connected());
    p.tx_snr1 = INT8_MAX;
    p.tx_rssi2 = UINT8_MAX;
    p.tx_snr2 = INT8_MAX;
    p.frequency1 = 1000.0f * fhss.CurrKHz(ANTENNA_1);
    p.frequency2 = 1000.0f * fhss.CurrKHz(ANTENNA_2);

#if defined DEVICE_HAS_DUAL_SX126x_SX128x || defined DEVICE_HAS_DUAL_SX126x_SX126x
    // a radio for each band: the same antenna for the same band at both ends
    if (!Config.IsDualBand) {
        if (TRANSMIT_USE_ANTENNA2) {
            p.tx_rssi2 = p.tx_rssi1;
            p.tx_rssi1 = UINT8_MAX;
            p.frequency1 = 0.0f;
        } else {
            p.frequency2 = 0.0f;
        }
    }
#endif

    uint8_t buf[FASTMAVLINK_MSG_MLRS_RADIO_LINK_STATS_FRAME_LEN_MAX];
    serial->putmsg(buf, fmav_msg_mlrs_radio_link_stats_encode_to_frame_buf(
        buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO, &p, &status));
}


// now and then, and when the power changes
void tRxMavlink::send_link_information(uint32_t now_ms)
{
    int8_t power_dbm = radios_power_dbm();
    if (now_ms - information_ms < 2500 && power_dbm == information_power_dbm) return;
    information_ms = now_ms;
    information_power_dbm = power_dbm;

    fmav_mlrs_radio_link_information_t p = {};
    p.target_system = autopilot.sysid;
    p.type = MLRS_RADIO_LINK_TYPE_MLRS;
    p.mode = Config.Mode;
    p.tx_power = INT8_MAX; // not known
    p.rx_power = power_dbm;
    p.tx_frame_rate = p.rx_frame_rate = Config.frame_rate_hz;
    mode_str_to_strbuf(p.mode_str, Config.Mode, sizeof(p.mode_str));
    frequency_band_str_to_strbuf(p.band_str, Config.FrequencyBand, sizeof(p.band_str));
    p.tx_ser_data_rate = p.rx_ser_data_rate = rx_link_data_max() * Config.frame_rate_hz; // with nothing in the other direction
    p.tx_receive_sensitivity = p.rx_receive_sensitivity = -link_sensitivity_dbm();

    uint8_t buf[FASTMAVLINK_MSG_MLRS_RADIO_LINK_INFORMATION_FRAME_LEN_MAX];
    serial->putmsg(buf, fmav_msg_mlrs_radio_link_information_encode_to_frame_buf(
        buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO, &p, &status));
}


void tRxMavlink::ask_version(void)
{
    uint8_t buf[FASTMAVLINK_MSG_COMMAND_LONG_FRAME_LEN_MAX];
    serial->putmsg(buf, fmav_msg_command_long_pack_to_frame_buf(
        buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO,
        autopilot.sysid, MAV_COMP_ID_AUTOPILOT1, MAV_CMD_REQUEST_AUTOPILOT_CAPABILITIES, 0,
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &status));
}


//-------------------------------------------------------
// Commands to the receiver
//-------------------------------------------------------

void tRxMavlink::HandleCommand(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid)
{
    if (cmd->target_system != RADIO_LINK_SYSTEM_ID || cmd->target_component != MAV_COMP_ID_TELEMETRY_RADIO) return;

    bool valid = (cmd->param7 == (float)REBOOT_SHUTDOWN_MAGIC);
    uint8_t result = MAV_RESULT_ACCEPTED;
    switch (cmd->command) {
    case MAV_CMD_PREFLIGHT_REBOOT_SHUTDOWN:
        valid = valid && cmd->param3 == REBOOT_SHUTDOWN_ACTION_REBOOT_TO_BOOTLOADER && cmd->param4 == MAV_COMP_ID_TELEMETRY_RADIO;
        if (!serial->has_systemboot()) { valid = false; result = MAV_RESULT_DENIED; }
        break;
    case MAV_CMD_START_RX_PAIR:
        break;
    default:
        return; // others are no concern of the receiver's, they get no answer
    }

    bool came = (command.id == cmd->command && command.state);
    command.id = cmd->command;
    command.sysid = sysid;
    command.compid = compid;
    command.result = result;
    command.state = 0;
    command.answer = true;
    if (valid && cmd->confirmation == 1) command.state = 1;
    if (valid && cmd->confirmation == 2 && came) {
        command.state = 2;
        command.tdo_ms = millis32();
    }
}


void tRxMavlink::command_do(uint32_t now_ms)
{
    if (command.answer) {
        command.answer = false;
        uint8_t buf[FASTMAVLINK_MSG_COMMAND_ACK_FRAME_LEN_MAX];
        serial->putmsg(buf, fmav_msg_command_ack_pack_to_frame_buf(
            buf, RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO,
            command.id, command.result, command.state, REBOOT_SHUTDOWN_MAGIC_ACK, command.sysid, command.compid, &status));
    }

    if (command.state != 2 || now_ms - command.tdo_ms <= 1000) return; // the answer leaves first
    command.state = 0;
    if (command.id == MAV_CMD_START_RX_PAIR) {
        bind.Start();
    } else {
        safe_start_leave();
        BootLoaderInit();
    }
}


#endif // MAVLINK_INTERFACE_RX_H
