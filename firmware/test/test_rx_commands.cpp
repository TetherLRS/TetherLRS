//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the commands a receiver takes on its serial, in each Rx Ser Link Mode: the restart into the bootloader
// and the settings session of the tool, and the flight controller's MSP bind and reboot. The receiver's own files
// (src/rx/mavlink_interface_rx.h, msp_interface_rx.h, rx_cli.h) with a serial of plain byte queues.
// And the messages which pass between the port and the link in the MAVLink and MSP modes.
// Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include "telemetry.h"
#define DEVICE_IS_RECEIVER
#define DEVICE_NAME      "TEST"
#define USE_ANTENNA1     true
#define USE_ANTENNA2     false
#define _Static_assert   static_assert // stdstm32.h is C
#include "../src/common/common_types.cpp"
#include "../src/common/libs/utils.cpp"
#include "../src/modules/stm32ll-lib/src/stdstm32.c"
#include "../src/common/common_conf.h"
#include "../src/common/frame_types.h"
#include "../src/common/modes.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

// what the receiver's files need of the rest
static uint32_t now_ms;
volatile uint32_t millis32(void) { return now_ms; }
static bool is_connected;
bool connected(void) { return is_connected; }
bool serial_data_old(void) { return !is_connected; }
uint16_t rx_link_data_up(void) { return 0; }
uint16_t rx_link_data_max(void) { return 0; }
bool link_packs(void) { return false; }
tSetup Setup;
tGlobalConfig Config;
#include "../src/common/link_stats.h"
tStats stats;
#include "../src/common/link_messages.h"
static int bootloader_cnt;
void BootLoaderInit(void) { bootloader_cnt++; }
struct { int cnt; void StartBind(void) { cnt++; } } bind;
int8_t radios_power_dbm(void) { return 0; }
struct { uint32_t CurrKHz(uint8_t) { return 0; } } fhss;
int8_t link_sensitivity_dbm(void) { return -100; }
#define SAFE_START_H
static bool safe_start_bad = false;
static void safe_start_leave(void) {}
static bool safe_start_supply(void) { return false; }
#include "../src/common/event_log.h"

struct tTestSerial : tSerialBase
{
    std::deque<char> in;
    std::string out;
    bool available(void) override { return !in.empty(); }
    char getc(void) override { char c = in.front(); in.pop_front(); return c; }
    void putbuf(uint8_t* const buf, uint16_t len) override { out.append((char*)buf, len); }
    void flush(void) override { in.clear(); }
    bool has_systemboot(void) override { return true; }
} port;
tSerialBase* serial = &port;

#include "../src/rx/mavlink_interface_rx.h"
tRxMavlink mavlink;
#include "../src/rx/msp_interface_rx.h"
tRxMsp msp;
union { tRxMavlinkMemory mavlink; tRxMspMemory msp; } link_memory;
#include "../src/rx/serial_out2.h"
tRxSerialOut2 serial_out2;
#include "../src/rx/sx_serial_interface_rx.h"
tRxSxSerial sx_serial;

#define SETUP_LIST_H // two settings are enough here, the full list needs a board
#define SETUP_PARAMETER_LIST_COMMON_BINDPHRASE
#define SETUP_PARAMETER_LIST_COMMON_FURTHER
#define SETUP_PARAMETER_LIST_RX \
  X( Setup.Rx.Power, LIST, "Rx Power", "RX_POWER", 0,0,0, "", "min,max", nullptr) \
  X( Setup.Rx.SerialLinkMode, LIST, "Rx Ser Link Mode", "RX_SER_LNK_MODE", 0,0,0, "", "transp.,mavlink,mavlinkX,mspX", nullptr) \
  X( Setup.Common[0].RxCount, LIST, "Rx Count", "RX_COUNT", 0,0,0, "", "1,2,3,4", nullptr)
#define SETUP_OPT_RF_BAND_CLI ""
#define SETUP_OPT_DIVERSITY_CLI ""
#include "../src/rx/rx_cli.h"
tRxCli rxcli;
void rxcli_handle_command(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid) { rxcli.HandleCommand(cmd, sysid, compid); }
void rxcli_listen(const uint8_t* const buf, uint16_t len) { rxcli.Listen(buf, len); }


static uint32_t cycle_ms = 20;
static bool in_bind = false; // no session then, and the link takes no data
static bool link_takes_data = true; // else the downlink is off, or the loopback test runs
static std::string link_data;

// the main loop's part, tx_heard is not CONNECT_STATE_LISTEN
static void run(bool tx_heard, uint32_t ms)
{
    is_connected = tx_heard;
    for (uint32_t i = 0; i < ms; i++) {
        now_ms++;
        if (tx_heard && !in_bind && !(now_ms % cycle_ms)) { // a frame up, rx_link.h
            if (!link_takes_data) sx_serial.discard();
            uint8_t payload[66];
            link_data.append((char*)payload, sx_serial.getbuf(payload, sizeof(payload)));
        }
        rxcli.Do(!tx_heard && !in_bind, !tx_heard || in_bind);
        if (!rxcli.Active()) { mavlink.Do(); msp.Do(); }
    }
}

static void start(uint8_t mode)
{
    memset(&Setup, 0, sizeof(Setup));
    Setup.Rx.SerialLinkMode = mode;
    port.in.clear(); port.out.clear();
    bootloader_cnt = 0; bind.cnt = 0;
    memset((void*)&link_memory, 0xA5, sizeof(link_memory));
    mavlink.Init(&link_memory.mavlink); rxcli.Init(); msp.Init(&link_memory.msp);
    run(false, 10);
    port.out.clear();
    link_data.clear();
}

static void send(uint16_t cmd, uint8_t conf, float p1, float p2, float p3, float p4, float p7)
{
    static fmav_status_t st;
    uint8_t buf[300];
    uint16_t len = fmav_msg_command_long_pack_to_frame_buf(buf, 255, 190, 51, 68, cmd, conf, p1, p2, p3, p4, 0, 0, p7, &st);
    port.in.insert(port.in.end(), buf, buf + len);
}
static void send_reboot(uint8_t conf) { send(246, conf, 0, 0, 3, 68, 1234321); } // as the tool sends it, mavlink.ts
static void send_unlock(void) { send(31010, 0, 84, 76, 82, 83, 1234321); }
static void send_version(void) { send(31010, 0, 84, 76, 82, 86, 1234321); }

static void send_msp(uint8_t type, uint16_t function, uint32_t magic, uint16_t len)
{
    uint8_t buf[64];
    len = msp_message(buf, type, 0, function, &magic, len);
    port.in.insert(port.in.end(), buf, buf + len);
}

// result_param2 of the COMMAND_ACK to cmd in what the receiver sent, 0 if none
static int32_t acked(uint16_t cmd)
{
    fmav_status_t st = {};
    uint8_t buf[300];
    int32_t res = 0;
    for (char c : port.out) {
        fmav_result_t r;
        fmav_parse_and_check_to_frame_buf(&r, buf, &st, c);
        if (r.res != FASTMAVLINK_PARSE_RESULT_OK || r.msgid != FASTMAVLINK_MSG_ID_COMMAND_ACK) continue;
        fmav_message_t m;
        fmav_command_ack_t a;
        fmav_frame_buf_to_msg(&m, &r, buf);
        fmav_msg_command_ack_decode(&a, &m);
        if (a.command == cmd && a.result == MAV_RESULT_ACCEPTED) res = a.result_param2;
    }
    port.out.clear();
    return res;
}


//-- the messages which pass

static tBytes joined(const std::vector<tBytes>& all)
{
    tBytes s;
    for (auto& m : all) s.insert(s.end(), m.begin(), m.end());
    return s;
}

// what the port takes comes out for the link, and the other way round
static void through(uint8_t mode, tBytes in, tBytes* to_link, tBytes* to_port)
{
    Config.frame_rate_ms = 20;
    Config.FrameLenHalf = 182 / 2;
    Config.SerialBaudrate = 57600;
    start(mode);
    is_connected = true;
    for (size_t at = 0; at < in.size() + 2000; at += 50) {
        now_ms++;
        for (size_t i = at; i < at + 50 && i < in.size(); i++) port.in.push_back(in[i]);
        for (int i = 0; i < 4; i++) { mavlink.Do(); msp.Do(); }
        uint8_t buf[64];
        uint16_t len = sx_serial.getbuf(buf, sizeof(buf));
        to_link->insert(to_link->end(), buf, buf + len);
    }
    start(mode);
    Setup.Rx.SendRadioStatus = RX_SEND_RADIO_STATUS_OFF;
    for (size_t at = 0; at < in.size(); at += 37) sx_serial.putbuf(&in[at], (in.size() - at < 37) ? in.size() - at : 37);
    to_port->assign(port.out.begin(), port.out.end());
    is_connected = false;
}

static tBytes msp1(uint8_t type, uint8_t function, tBytes payload)
{
    tBytes s;
    if (payload.size() >= 255) { // the long form
        s = { '$', 'M', type, 255, function, (uint8_t)payload.size(), (uint8_t)(payload.size() >> 8) };
    } else {
        s = { '$', 'M', type, (uint8_t)payload.size(), function };
    }
    s.insert(s.end(), payload.begin(), payload.end());
    uint8_t x = 0;
    for (size_t i = 3; i < s.size(); i++) x ^= s[i];
    s.push_back(x);
    return s;
}

static void pass_through(void)
{
    tBytes a, b, in;

    for (int kind : { 0, 1 }) {
        in = telemetry(kind, 20000);
        a.clear(); b.clear();
        through(SERIAL_LINK_MODE_MAVLINK, in, &a, &b);
        check(kind ? "MAVLink 1: all messages pass both ways, as they are" : "MAVLink 2: all messages pass both ways, as they are", a == in && b == in);
    }

    tBytes unknown;
    mavlink_frame(unknown, true, 0, 1, 54321, { 1, 2, 3, 4, 5 }, 77);
    in = joined({ from_ground(false, 200), unknown, from_ground(false, 200) });
    a.clear(); b.clear();
    through(SERIAL_LINK_MODE_MAVLINK, in, &a, &b);
    check("MAVLink: a message no dialect here knows passes too", a == in && b == in);

    tBytes good = from_ground(false, 300), bad = messages(from_ground(false, 60))[0];
    bad[12] ^= 0x10;
    in = joined({ good, bad, good });
    a.clear(); b.clear();
    through(SERIAL_LINK_MODE_MAVLINK, in, &a, &b);
    check("MAVLink: a spoiled one does not, and those after it do", a == joined({ good, good }) && b == a);

    for (int kind : { 2, 3 }) {
        in = telemetry(kind, 20000);
        a.clear(); b.clear();
        through(SERIAL_LINK_MODE_MSP_X, in, &a, &b);
        check(kind == 2 ? "MSP v1: all messages pass both ways, as they are" : "MSP v2: all messages pass both ways, as they are", a == in && b == in);
    }

    in = joined({ msp1('<', 101, {}), msp1('<', 105, {}), msp1('>', 105, tBytes(32, 7)), msp1('>', 116, tBytes(600, 'x')), msp1('!', 3, {}) });
    a.clear(); b.clear();
    through(SERIAL_LINK_MODE_MSP_X, in, &a, &b);
    check("MSP v1: requests with nothing in them, and one of 600 bytes", a == in && b == in);

    tBytes one = msp1('>', 105, tBytes(32, 7)), broken = one, noise = { '$', '$', 'M', '$', 'X', '?', 'a', '$', 'X', 'b' };
    broken[10] ^= 1;
    in = joined({ one, broken, one, noise, one, { '$' }, one });
    a.clear(); b.clear();
    through(SERIAL_LINK_MODE_MSP_X, in, &a, &b);
    check("MSP: spoiled ones and noise do not pass, those after them do", a == joined({ one, one, one, one }) && b == a);

    tBytes too_long = { '$', 'X', '>', 0, 1, 0, 0xFF, 0xFF };
    in = joined({ too_long, one });
    a.clear(); b.clear();
    through(SERIAL_LINK_MODE_MSP_X, in, &a, &b);
    check("MSP: a length no message has takes nothing with it", a == one && b == one);

    // the parameters in one file: asked under a name an old ArduPilot does not know
    tBytes ftp(254, 0), out;
    ftp[1] = 1; ftp[2] = MAV_COMP_ID_AUTOPILOT1; ftp[6] = 4; ftp[7] = 16;
    memcpy(&ftp[15], "@PARAM/param.pck", 16);
    mavlink_frame(out, true, 0, 255, 110, ftp, 84);
    for (uint32_t baud : { 57600, 921600 }) {
        start(SERIAL_LINK_MODE_MAVLINK);
        Config.SerialBaudrate = baud;
        sx_serial.putbuf(out.data(), out.size());
        std::vector<tBytes> got = messages(tBytes(port.out.begin(), port.out.end()));
        bool same = (got.size() == 1 && got[0] == out);
        bool other = (got.size() == 1 && got[0].size() == out.size() && got[0][10 + 15 + 1] == 'x');
        uint16_t crc = 0xFFFF;
        if (other) for (size_t i = 1; i < out.size() - 2; i++) crc = crc16(crc, got[0][i]);
        if (other) crc = crc16(crc, 84);
        other = other && got[0][out.size() - 2] == (crc & 0xFF) && got[0][out.size() - 1] == (crc >> 8);
        check((baud == 57600) ? "the parameters as a file, to a port the link keeps up with: asked as they are" :
                                "to one much faster: under a name it does not know", (baud == 57600) ? same : other);
    }
    memset(&Config, 0, sizeof(Config));

    // the mode is changed while the radio runs: both modes use the same memory
    start(SERIAL_LINK_MODE_MAVLINK);
    is_connected = true;
    in = telemetry(0, 400);
    port.in.insert(port.in.end(), in.begin(), in.end());
    for (int i = 0; i < 5; i++) { now_ms++; mavlink.Do(); msp.Do(); }
    Setup.Rx.SerialLinkMode = SERIAL_LINK_MODE_MSP_X;
    port.in.clear(); port.out.clear();
    port.in.insert(port.in.end(), one.begin(), one.end());
    for (int i = 0; i < 5; i++) { now_ms++; mavlink.Do(); msp.Do(); }
    uint8_t buf[300];
    uint16_t len = sx_serial.getbuf(buf, sizeof(buf));
    bool ok = (tBytes(buf, buf + len) == one);
    Setup.Rx.SerialLinkMode = SERIAL_LINK_MODE_MAVLINK;
    in = from_ground(false, 100);
    port.in.insert(port.in.end(), in.begin(), in.end());
    for (int i = 0; i < 9; i++) { now_ms++; mavlink.Do(); msp.Do(); }
    len = sx_serial.getbuf(buf, sizeof(buf));
    check("another mode in between: each begins anew", ok && tBytes(buf, buf + len) == in);
    is_connected = false;
}


int main(void)
{
    const char* const names[] = { "transp.", "mavlink", "mavlinkX", "mspX" };
    char s[120];
    #define CHECK(ok, ...)  { snprintf(s, sizeof(s), __VA_ARGS__); check(s, ok); }

    fmav_init();

    for (uint8_t mode = 0; mode < 4; mode++) {
        const char* const n = names[mode];
        bool mav = SERIAL_LINK_MODE_IS_MAVLINK(mode);

        start(mode);
        port.in.insert(port.in.end(), 300, '\0'); // the tool's zeros
        send_reboot(1);
        run(false, 1500);
        CHECK(acked(246) == 1234321 && bootloader_cnt == 0, "%s: asked who it is, answers and stays", n);
        send_reboot(2);
        run(false, 900);
        CHECK(acked(246) == 1234321 && bootloader_cnt == 0, "%s: told to restart, answers first", n);
        run(false, 200);
        CHECK(bootloader_cnt == 1, "%s: and is in its bootloader 1 s later", n);

        start(mode);
        send_reboot(2);
        run(false, 1500);
        CHECK(bootloader_cnt == 0, "%s: the second command alone does nothing", n);

        // with a Tx heard, as the tool asks it: a second of silence before each question
        for (uint32_t cycle : { 9, 20, 120, 560 }) for (bool takes : { true, false }) {
            cycle_ms = cycle; link_takes_data = takes;
            start(mode);
            port.in.insert(port.in.end(), 60, '\x55'); // what the wrong baud rates before left
            run(true, 1000);
            send_reboot(1);
            run(true, 1000);
            bool who = (acked(246) == 1234321 && bootloader_cnt == 0);
            send_reboot(2);
            run(true, cycle + 5);
            bool told = (acked(246) == 1234321 && bootloader_cnt == 0);
            run(true, 1100);
            CHECK(who && told && bootloader_cnt == 1, "%s: with a Tx heard too, %u ms a cycle%s", n, (unsigned)cycle, takes ? "" : ", data not taken");
        }
        cycle_ms = 20; link_takes_data = true;

        start(mode);
        send_unlock();
        run(true, 1500);
        CHECK(acked(31010) == 0 && !rxcli.Active(), "%s: but not the settings session", n);

        for (bool tx_heard : { false, true }) {
            start(mode);
            run(tx_heard, 1000);
            send_version();
            run(tx_heard, 30);
            CHECK(acked(31010) == VERSION && !rxcli.Active(), "%s: asked its version%s, says it and stays", n, tx_heard ? " with a Tx heard" : "");
        }

        if (!mav) { // the same commands inside a stream are its data
            start(mode);
            for (uint8_t i = 0; i < 20; i++) {
                port.in.insert(port.in.end(), 40, 'x');
                send_reboot(i < 10 ? 1 : 2);
                run(true, 100);
            }
            CHECK(bootloader_cnt == 0 && port.out.find("\xfd") == std::string::npos, "%s: inside a stream they do nothing", n);
        }
        if (mode == SERIAL_LINK_MODE_TRANSPARENT) {
            start(mode);
            std::string sent;
            for (int i = 0; i < 3000; i++) { char c = (char)(i * 31 + (i >> 8)); sent += c; port.in.push_back(c); if (!(i % 50)) run(true, 20 + i % 700); }
            run(true, 2000);
            CHECK(link_data == sent, "%s: 3000 bytes with pauses go through as they are", n);
        }

        in_bind = true; // the app has to reach a receiver someone left in bind
        for (bool tx_heard : { false, true }) {
            start(mode);
            run(tx_heard, 1000);
            send_version();
            run(tx_heard, 30);
            bool told = acked(31010) == VERSION;
            for (uint8_t i = 0; i < 3; i++) { run(tx_heard, 1000); send_reboot(i); }
            run(tx_heard, 1500);
            CHECK(told && bootloader_cnt > 0, "%s: in a bind%s it says its version and restarts into the boot loader", n, tx_heard ? " with its Tx" : "");
        }
        in_bind = false;

        start(mode);
        send_unlock();
        run(false, 5);
        CHECK(acked(31010) == 1234322 && rxcli.Active(), "%s: the settings session opens", n);
        for (char c : std::string("p rx_ser_link_mode = MSPX\r")) port.in.push_back(c);
        run(false, 5);
        CHECK(port.out.find("Rx Ser Link Mode = mspX [3]") != std::string::npos, "%s: takes an option by its name", n);
        for (char c : std::string("p rx_count = 3\rp rx_count = 0\rp rx_ser_link_mode = 1\r")) port.in.push_back(c);
        run(false, 60);
        CHECK(port.out.find("Rx Count = 3 [2]") != std::string::npos && port.out.find("Rx Count = 1 [0]") != std::string::npos &&
              port.out.find("Rx Ser Link Mode = mavlink [1]") != std::string::npos, "%s: a number is an option's name first, then its place", n);
        port.out.clear();
        for (char c : std::string("v\r")) port.in.push_back(c);
        run(false, 5);
        CHECK(port.out.find("Rx: ") != std::string::npos, "%s: and answers v", n);
        port.out.clear();
        event_log.Start();
        for (uint8_t i = 0; i < 40; i++) event_log.Add(EVENT_STORED);
        for (char c : std::string("log\r")) port.in.push_back(c);
        run(false, 200);
        uint32_t lines = 0, stored = 0;
        for (char c : port.out) if (c == '\n') lines++;
        for (size_t at = 0; (at = port.out.find("settings stored", at)) != std::string::npos; at++) stored++;
        CHECK(port.out.find("  up ") != std::string::npos && lines == 1 + EVENT_COUNTS_LINES + EVENT_LOG_NUM && stored == EVENT_LOG_NUM && rxcli.Active(),
              "%s: and tells its whole event log", n);
        run(true, 2);
        CHECK(!rxcli.Active(), "%s: a Tx heard closes it", n);
    }

    start(SERIAL_LINK_MODE_MSP_X);
    send_msp(MSP_TYPE_RESPONSE, MSP2_RX_BIND, 0, 1);
    run(false, 5);
    check("mspX: the flight controller's bind, with no Tx heard", bind.cnt == 1);

    start(SERIAL_LINK_MODE_MSP_X);
    send_msp(MSP_TYPE_REQUEST, MSP_REBOOT, 1234321, 4);
    run(false, 1500);
    check("mspX: the flight controller's reboot to the bootloader, with no Tx heard", bootloader_cnt > 0);

    // what the receiver takes the autopilot for, from its heartbeat and its version
    const struct { uint8_t autopilot, major, minor, patch; bool mftp, link_stats; } fc[] = {
        { MAV_AUTOPILOT_ARDUPILOTMEGA, 4, 0, 9, false, false }, { MAV_AUTOPILOT_ARDUPILOTMEGA, 4, 5, 7, false, false },
        { MAV_AUTOPILOT_ARDUPILOTMEGA, 4, 6, 0, true, false }, { MAV_AUTOPILOT_ARDUPILOTMEGA, 4, 7, 0, true, true },
        { MAV_AUTOPILOT_GENERIC, 9, 0, 0, false, false }, { MAV_AUTOPILOT_PX4, 1, 16, 0, false, false },
    };
    for (auto& f : fc) {
        fmav_status_t st = {};
        fmav_heartbeat_t hb = {};
        fmav_autopilot_version_t v = {};
        tRxAutoPilot ap = {};
        ap.Init();
        hb.autopilot = f.autopilot;
        uint8_t buf[300];
        tMavlinkParser m;
        m.Init();
        auto read = [&](uint16_t len) { bool ok = false; for (uint16_t i = 0; i < len; i++) ok = m.Put(buf[i]); return ok; };
        if (read(fmav_msg_heartbeat_encode_to_frame_buf(buf, 1, 1, &hb, &st))) ap.Heartbeat(&m);
        v.flight_sw_version = ((uint32_t)f.major << 24) | ((uint32_t)f.minor << 16) | ((uint32_t)f.patch << 8);
        if (read(fmav_msg_autopilot_version_encode_to_frame_buf(buf, 1, 1, &v, &st))) ap.Version(&m);
        CHECK(ap.HasMFtpFlowControl() == f.mftp && ap.HasRadioLinkStats() == f.link_stats,
              "autopilot %u, version %u.%u.%u: MAVFTP with flow control %d, radio link messages %d", f.autopilot, f.major,
              f.minor, f.patch, f.mftp, f.link_stats);
    }

    // Rx Snd RadioStat = auto: PX4 has its own way to read RADIO_STATUS
    {
        fmav_status_t st = {};
        fmav_heartbeat_t hb = {};
        tRxAutoPilot ap = {};
        uint8_t buf[300];
        tMavlinkParser m;
        m.Init();
        auto beat = [&](uint8_t autopilot) {
            hb.autopilot = autopilot;
            uint16_t len = fmav_msg_heartbeat_encode_to_frame_buf(buf, 1, 1, &hb, &st);
            for (uint16_t i = 0; i < len; i++) if (m.Put(buf[i])) ap.Heartbeat(&m);
        };
        ap.Init();
        bool before = ap.IsPx4();
        beat(MAV_AUTOPILOT_PX4);
        bool px4 = ap.IsPx4();
        beat(MAV_AUTOPILOT_ARDUPILOTMEGA);
        check("PX4 is told from the others by its heartbeat", !before && px4 && !ap.IsPx4());
    }

    pass_through();

    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
