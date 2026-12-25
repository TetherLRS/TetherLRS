//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The tool on the receiver's own serial: the version and the restart into the boot loader at any time, the settings
// while no Tx is heard
//*******************************************************
// One MAVLink COMMAND_LONG to the radio component opens the session: TLRS_RXCLI_CMD with the magic values below,
// only in connect state LISTEN and not binding. Then nothing from a flight controller would go anywhere, so the
// serial is taken only when its bytes are thrown away anyway; with a Tx heard the command is not even looked at.
// In the session the serial is a text CLI like the Tx's (v, pl, p name = ?, p name = value, pstore, exit) on a
// copy of the setup: the running one never changes. It ends on exit, after 10 s without a byte, or the moment a
// Tx is heard; pstore writes the copy and the receiver restarts with it.
//*******************************************************
#ifndef RX_CLI_H
#define RX_CLI_H
#pragma once


#include "../common/cli_base.h"
#include "../common/tlrs_key.h"


#define TLRS_RXCLI_CMD            31010 // MAV_CMD_USER_1, and the values below on top
#define TLRS_RXCLI_MAGIC          1234321
#define TLRS_RXCLI_TMO_MS         10000
#define TLRS_RXCLI_SILENCE_MS     500 // before a command, with a Tx heard; the tool leaves 1 s


class tRxCli : public tCliBase
{
  public:
    void Init(tSetup* const _copy);
    bool Active(void) { return active; }
    bool StoreRequested(void) { return store_requested; }
    tSetup* Copy(void) { return copy; }

    // each loop, before MAVLink and MSP; allowed: no Tx heard and not binding; unread: the link does not take the
    // serial's data, as in a bind, where the tool's version and boot loader commands still count
    void Do(bool allowed, bool unread);

    // from the MAVLink handler in its modes
    void HandleCommand(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid);

    // in the other modes each serial byte: from the MSP parser, which needs them too, and in transparent mode from
    // whoever reads the serial, Do() or the link
    void Listen(const uint8_t* const buf, uint16_t len);

  private:
    bool is_tool_cmd(const fmav_command_long_t* const cmd, char last);
    void open(void);
    void close(void);
    void session(void);
    bool print_line(void);
    void send_ack(int32_t param2);
    void command(void);
    void link_key(const char* const text);
    void param(char* const text);

    bool active;
    bool allowed;
    bool unlock_pending;
    bool version_pending;
    bool store_requested;
    bool listening;
    uint32_t listen_tlast_ms;
    uint8_t requester_sysid;
    uint8_t requester_compid;
    uint32_t tlast_ms;

    tSetup* copy; // in the link's memory, see link_memory_owner

    typedef enum : uint8_t {
        PRINT_NOTHING = 0,
        PRINT_PARAMS,
        PRINT_LOG,
    } PRINT_ENUM;
    PRINT_ENUM printing; // as the port has room for it
    uint8_t index; // of its line

    tMavlinkParserOf<FASTMAVLINK_MSG_COMMAND_LONG_FRAME_LEN_MAX> parser; // for the tool's commands in the transparent and MSP modes
};


void tRxCli::Init(tSetup* const _copy)
{
    copy = _copy;
    active = false;
    allowed = false;
    unlock_pending = false;
    version_pending = false;
    store_requested = false;
    listening = false;
    listen_tlast_ms = millis32();
    com = serial;
    params.setup = copy;
    parser.Init();
}


bool tRxCli::is_tool_cmd(const fmav_command_long_t* const cmd, char last)
{
    return (cmd->command == TLRS_RXCLI_CMD &&
            cmd->target_system == RADIO_LINK_SYSTEM_ID && cmd->target_component == MAV_COMP_ID_TELEMETRY_RADIO &&
            cmd->param1 == 'T' && cmd->param2 == 'L' && cmd->param3 == 'R' && cmd->param4 == last &&
            cmd->param7 == (float)TLRS_RXCLI_MAGIC);
}


void tRxCli::HandleCommand(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid)
{
    if (active) return;

    // both are answered in Do(), outside the MAVLink parser
    if (is_tool_cmd(cmd, 'V')) version_pending = true;
    else if (allowed && is_tool_cmd(cmd, 'S')) unlock_pending = true;
    else return;

    requester_sysid = sysid;
    requester_compid = compid;
}


void tRxCli::Do(bool _allowed, bool unread)
{
    allowed = _allowed;

    if (active) {
        // a Tx is heard: the data path gets the serial back at once; or it has begun to use the memory
        if (!allowed || link_memory_owner != this) { close(); return; }
        session();
        return;
    }

    if (version_pending) {
        version_pending = false;
        send_ack(VERSION);
    }

    if (!allowed) unlock_pending = false;

    if (unread && Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT) {
        uint8_t c;
        while (!unlock_pending && serial->getbuf(&c, 1)) Listen(&c, 1);
    }

    if (unlock_pending) open();
}


// the tool's commands: the unlock, the version, and the restart into the boot loader. With a Tx heard the bytes are the link's data,
// and only a frame that comes first after a silence is looked at: a stream costs nothing and is never taken for one
void tRxCli::Listen(const uint8_t* const buf, uint16_t len)
{
    if (active || !len) return;

    uint32_t tnow_ms = millis32();
    if (!allowed && tnow_ms - listen_tlast_ms >= TLRS_RXCLI_SILENCE_MS) {
        listening = true;
        parser.Init();
    }
    listen_tlast_ms = tnow_ms;

    for (uint16_t i = 0; i < len; i++) {
        if (!allowed && !listening) return;
        bool is_one = (parser.Put(buf[i]) && parser.result.msgid == FASTMAVLINK_MSG_ID_COMMAND_LONG);
        if (!parser.Unfinished()) listening = false; // it is over, or was not one
        if (!is_one) continue;
        fmav_command_long_t cmd;
        parser.Decode(&cmd);
        HandleCommand(&cmd, parser.result.sysid, parser.result.compid);
        mavlink.HandleCommand(&cmd, parser.result.sysid, parser.result.compid);
    }
}


void tRxCli::open(void)
{
    unlock_pending = false;
    active = true;
    store_requested = false;
    printing = PRINT_NOTHING;
    LineClear();
    tlast_ms = millis32();
    sx_serial.flush(); // repeats of the unlock and half parsed frames of the other parsers go
    link_memory_owner = this;
    memcpy(copy, &Setup, sizeof(tSetup));
    send_ack(TLRS_RXCLI_MAGIC + 1);
}


void tRxCli::close(void)
{
    active = false;
    store_requested = false;
    sx_serial.flush(); // CLI leftovers must not reach the MAVLink or MSP parsers
    parser.Init();
}


void tRxCli::send_ack(int32_t param2)
{
    uint8_t frame[FASTMAVLINK_FRAME_LEN_MAX];
    fmav_status_t st = {};

    uint16_t len = fmav_msg_command_ack_pack_to_frame_buf(
        frame,
        RADIO_LINK_SYSTEM_ID, MAV_COMP_ID_TELEMETRY_RADIO,
        TLRS_RXCLI_CMD, MAV_RESULT_ACCEPTED, 0, param2, requester_sysid, requester_compid,
        //uint16_t command, uint8_t result, uint8_t progress, int32_t result_param2, uint8_t target_system, uint8_t target_component,
        &st);
    serial->putbuf(frame, len);
}


void tRxCli::session(void)
{
    uint32_t tnow_ms = millis32();

    if (store_requested) return; // main is writing the copy and restarts

    if (printing) {
        while (printing && com->tx_room() >= CLI_LINE_ROOM) if (!print_line()) printing = PRINT_NOTHING;
        tlast_ms = tnow_ms;
        return;
    }

    if (tnow_ms - tlast_ms > TLRS_RXCLI_TMO_MS) { close(); return; }

    char c;
    while (active && !printing && !store_requested && CharTake(&c)) {
        tlast_ms = tnow_ms;
        if (!LineTake(c)) continue;
        if (len) command();
        LineClear();
    }
}


bool tRxCli::print_line(void) // false: that was all
{
    if (printing == PRINT_PARAMS) {
        while (index < PARAMS_NUM && params.IsTx(index)) index++;
        if (index >= PARAMS_NUM) return false;
        PrintParam(index++);
        return true;
    }

    tEventCounts* const counts = event_log.Counts();
    if (index >= EVENT_COUNTS_LINES + counts->num) return false;
    char s[EVENT_TEXT_LEN];
    if (index < EVENT_COUNTS_LINES) event_counts_text(s, index, counts); else event_text(s, event_log.Get(index - EVENT_COUNTS_LINES));
    putsn(s);
    index++;
    return true;
}


void tRxCli::command(void)
{
    char* text;

    putsn(">");
    index = 0;
    if (!LineOk()) {
        putsn("err: the line is too long");
    } else if (Is("v")) {
        putsn("  Rx: " DEVICE_NAME ", " VERSIONONLYSTR);
    } else if (Is("pl")) {
        printing = PRINT_PARAMS;
    } else if (Is("log")) {
        printing = PRINT_LOG;
    } else if (Is("pstore")) {
        putsn("  parameters stored");
        store_requested = true;
    } else if (Is("exit")) {
        putsn("  back to data");
        close();
    } else if ((text = After("linkkey"))) {
        link_key(text);
    } else if ((text = After("p"))) {
        param(text);
    } else {
        putsn("err: invalid command");
    }
}


// linkkey, linkkey = <64 hex digits>, linkkey = none: into the copy, pstore keeps it
void tRxCli::link_key(const char* const text)
{
    if (!*text) {
        putsn(tlrs_key_is_set(copy->LinkKey) ? "  link key: set" : "  link key: not set");
        return;
    }
    const char* const value = Value(text);
    if (!value || !tlrs_key_from_text(value, copy->LinkKey)) { putsn("err: 64 hex digits, or none"); return; }
    putsn(tlrs_key_is_set(copy->LinkKey) ? "  link key: set, pstore keeps it" : "  link key: cleared, pstore keeps it");
    if (tlrs_key_is_set(copy->LinkKey) && copy->Common[0].Privacy == PRIVACY_NONE) putsn("  warn: not used while Privacy is off");
}


void tRxCli::param(char* const text)
{
    uint8_t idx;
    const char* const value = ParamValue(&idx, text);
    if (!value) return;
    bool asked = (*value == '?');
    if (!asked && ParamSet(idx, value) == PARAM_REFUSED) return;
    PrintParam(idx);
    if (asked) PrintOptions(idx);
}


#endif // RX_CLI_H
