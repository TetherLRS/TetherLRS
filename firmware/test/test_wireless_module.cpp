//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of how the wireless module is set up (src/tx/wireless_module.h), against one that takes commands as the
// firmware of mLRS's wireless bridge does, or as an HC04: it listens only at its speed, and not while it starts or stores.
// Run with test/run_tests.sh.
// build:
// build: -D HC04
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <map>
#include <deque>


static int failures;
static void check(const char* what, bool ok) { printf("  %-4s %s\n", ok ? "ok" : "FAIL", what); if (!ok) failures++; }

static uint32_t now_ms;
volatile uint32_t millis32(void) { return now_ms; }


//-- the module

static struct {
    bool there, in_reset, gpio0_low;
    std::map<std::string, std::string> stored, in_use;
    uint32_t deaf_until; // it starts, or stores
    std::string buf;
    int commands, restarts;
} mod;
static uint32_t uart_baud;
static std::deque<char> to_radio;
static std::string data_out; // what went out while it was no command

static void module_starts(uint32_t ms) { mod.in_use = mod.stored; mod.deaf_until = now_ms + ms; mod.buf = ""; mod.restarts++; }
static void answer(const std::string& s) { for (char c : s + "\r\n") to_radio.push_back(c); }

#ifndef HC04
static bool is_command(const std::string& s, std::string* key, std::string* value)
{
    if (s == "AT+NAME=?" || s == "AT+RESTART") { *key = s.substr(3); return true; }
    size_t eq = s.find('=');
    if (s.compare(0, 3, "AT+") || eq == std::string::npos) return false;
    *key = s.substr(3, eq - 3);
    *value = s.substr(eq + 1);
    if (*key == "BAUD") return *value == "9600" || *value == "19200" || *value == "38400" || *value == "57600" || *value == "115200" || *value == "230400";
    if (*key == "WIFICHANNEL") return *value == "01" || *value == "06" || *value == "11" || *value == "13";
    if (*key == "WIFIPOWER") return value->size() == 1 && (*value)[0] <= '2' && (*value)[0] >= '0';
    if (*key == "PROTOCOL") return value->size() == 1 && (*value)[0] <= '6' && (*value)[0] >= '0';
    if (*key == "WIFIDEVICENAME") return *value == "?";
    if (*key == "BINDPHRASE") return value->size() == 6;
    if (*key == "PSWD" || *key == "NETSSID") return *value == "?" || value->size() == 24;
    return false;
}

static void module_byte(char c)
{
    if (!mod.gpio0_low) { data_out += c; return; }
    mod.buf += c;
    std::string key, value;
    if (!is_command(mod.buf, &key, &value)) return;
    std::string s = "OK" + mod.buf.substr(2);
    mod.buf = "";
    mod.commands++;
    if (key == "NAME=?") { answer("OK+NAME=" + mod.in_use["NAME"]); return; }
    if (key == "RESTART") {
        bool needed = (mod.stored != mod.in_use);
        answer((needed) ? "OK+RESTART" : "KO+RESTART");
        if (needed) module_starts(900);
        return;
    }
    if (value == "?") { answer("OK+" + key + "=" + mod.in_use[key]); return; }
    std::string v = value.substr(0, value.find((char)0xFF));
    if (mod.stored[key] != v) { mod.stored[key] = v; s[2] = '*'; mod.deaf_until = now_ms + 60; }
    answer(s);
}
#else
static void module_byte(char c)
{
    static uint32_t last;
    if (now_ms - last > 20) mod.buf = "";
    last = now_ms;
    mod.buf += c;
}
static void module_silence(void) // it has no end of a line, only of the data
{
    if (mod.buf.empty()) return;
    std::string s = mod.buf;
    mod.buf = "";
    if (s.compare(0, 3, "AT+")) { data_out += s; return; }
    mod.commands++;
    size_t eq = s.find('=');
    std::string key = s.substr(3, eq - 3), value = s.substr(eq + 1);
    if (value == "?") { answer("OK+" + key + "=" + mod.in_use[key]); return; }
    if (key == "BAUD") value = value.substr(0, value.find(','));
    answer("OK+" + key + "=" + value);
    mod.stored[key] = value;
    module_starts(900);
}
#endif


//-- the radio around it

#ifdef HC04
#define USE_HC04_MODULE
#else
#define USE_ESP_WIFI_BRIDGE
#define USE_ESP_WIFI_BRIDGE_CONFIGURE
static void esp_reset_low(void) { mod.in_reset = true; }
static void esp_reset_high(void) { if (mod.in_reset) { mod.in_reset = false; module_starts(400); } }
static void esp_gpio0_low(void) { mod.gpio0_low = true; mod.buf = ""; }
static void esp_gpio0_high(void) { mod.gpio0_low = false; }
#endif

#define HAL_H
#include "../src/common/setup_types.h"
tSetup Setup;
tGlobalConfig Config;

#define XUART_PARITY_NO   0
#define UART_STOPBIT_1    0
static void uartd_setprotocol(uint32_t baud, int, int) { uart_baud = baud; to_radio.clear(); }
static bool uartd_rx_available(void) { return !to_radio.empty(); }
static char uartd_getc(void) { char c = to_radio.front(); to_radio.pop_front(); return c; }
static void uartd_rx_flush(void) { to_radio.clear(); }
static void uartd_tx_flush(void) {}
static bool uartd_tx_notfull(void) { return true; }
static void uartd_putbuf(uint8_t* buf, uint16_t len)
{
    if (!mod.there || mod.in_reset || now_ms < mod.deaf_until || uart_baud != std::stoul(mod.in_use["BAUD"])) return;
    for (uint16_t i = 0; i < len; i++) module_byte(buf[i]);
}

struct tSerialBase
{
    std::string out;
    void puts(const char* s) { out += s; }
    void putc(char c) { out += c; }
    void SetBaudRate(uint32_t) {}
    void flush(void) {}
    bool available(void) { return false; }
    char getc(void) { return 0; }
    bool full(void) { return false; }
};
static tSerialBase com;
static struct { tSerialBase* com; } Serials = { &com };
static struct { bool taken; } uartd_port;
#define CLI_LINEND "\r\n"
static struct { void Notice(const char*) {} } display;
static struct { void InitPassthrough(void) {} void TickPassthrough_ms(void) {} } leds;
static void watchdog_refresh(void) {}
static bool doSysTask(void) { return false; }
static void serial_poll(void) {}
[[maybe_unused]] static void delay_ms(uint32_t ms) { now_ms += ms; }
#define STM32_MCU_UID_LEN 12
[[maybe_unused]] static void mcu_uid(uint8_t uid[12]) { memset(uid, 0, 12); uid[0] = 0x09; uid[1] = 0x30; }
static char num[12];
[[maybe_unused]] static char* utoBCD_s(uint32_t n) { sprintf(num, "%u", n); return num; }
[[maybe_unused]] static char* u16toBCD_s(uint16_t n) { sprintf(num, "%05u", n); return num; }
static void utoBCDstr(uint32_t n, char* s) { sprintf(s, "%u", n); }
[[maybe_unused]] static uint32_t version_from_str(const char* s) { int a = 0, b = 0, c = 0; while (*s && (*s < '0' || *s > '9')) s++; sscanf(s, "%d.%d.%d", &a, &b, &c); return a * 10000 + b * 100 + c; }

#include "../src/tx/info.h"
tTxInfo txinfo;
#include "../src/tx/tasks.h"
#include "../src/tx/wireless_module.h"
tWirelessModule wireless_module;


static void runs(uint32_t ms)
{
    while (ms--) {
        now_ms++;
#ifdef HC04
        module_silence();
#endif
        wireless_module.Tick_ms();
        wireless_module.Do();
        wireless_module.Do();
    }
}

static uint32_t until_free(uint32_t ms_max) // how long the port was the module's
{
    uint32_t t = now_ms;
    while (uartd_port.taken && now_ms - t < ms_max) runs(1);
    return now_ms - t;
}

static uint32_t power_up(uint8_t port, uint8_t port2 = TX_SERIAL_PORT2_NONE)
{
    now_ms += 5;
    to_radio.clear();
    uartd_port.taken = false;
    uart_baud = Config.SerialBaudrate;
    mod.in_reset = true; mod.gpio0_low = false; mod.commands = mod.restarts = 0;
    Setup.Tx[0].SerialPort = port; Setup.Tx[0].SerialPort2 = port2;
    txinfo.Init();
#ifdef HC04
    mod.in_reset = false; mod.in_use = mod.stored; mod.deaf_until = now_ms;
#endif
    wireless_module_power(port, port2);
    uint32_t t = now_ms;
    wireless_module.Init();
    if (now_ms != t) check("nothing waits", false);
    return until_free(20000);
}


int main(void)
{
    char s[120];
    Config.SerialBaudrate = 115200;
    strcpy(Setup.Common[0].BindPhrase, "simula");
    mod.there = true;

    check("not in use: the port is free", power_up(TX_SERIAL_PORT_SERIAL) == 0 && !mod.commands);
    check("  and there is no name", !txinfo.Wireless()[0]);

#ifndef HC04
    check("  the ESP stays in reset", mod.in_reset);

    mod.stored = { { "NAME", "mLRS-Wireless-Bridge-v1.3.10" }, { "BAUD", "57600" }, { "PROTOCOL", "1" }, { "WIFICHANNEL", "06" },
                   { "WIFIPOWER", "1" }, { "BINDPHRASE", "mlrs.0" }, { "WIFIDEVICENAME", "mLRS-12345 AP UDP" }, { "PSWD", "" }, { "NETSSID", "" } };
    Setup.Tx[0].WifiProtocol = WIFI_PROTOCOL_UDPSTA; Setup.Tx[0].WifiChannel = WIFI_CHANNEL_13; Setup.Tx[0].WifiPower = WIFI_POWER_LOW;
    uint32_t ms = power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    snprintf(s, sizeof(s), "a new one, at another speed, takes the setup: %u ms", ms);
    check(s, ms < 5000 && mod.in_use["BAUD"] == "115200" && mod.in_use["PROTOCOL"] == "2" && mod.in_use["WIFICHANNEL"] == "13" &&
          mod.in_use["WIFIPOWER"] == "0" && mod.in_use["BINDPHRASE"] == "simula");
    check("  the radio runs at the setup's speed, and GPIO0 is free", uart_baud == 115200 && !mod.gpio0_low);
    char name[11];
    txinfo.WirelessShort(name);
    check("  its name is known", !strcmp(txinfo.Wireless(), "mLRS-12345 AP UDP") && !strcmp(name, "mLRS-12345"));

    ms = power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    snprintf(s, sizeof(s), "the next time nothing changes: %u ms", ms);
    check(s, ms < 700 && mod.restarts == 1 && txinfo.Wireless()[0]);

    Config.SerialBaudrate2 = 230400;
    power_up(TX_SERIAL_PORT_SERIAL, TX_SERIAL_PORT2_WIRELESS_BRIDGE);
    check("on the second port, with that one's speed", mod.in_use["BAUD"] == "230400" && uart_baud == 230400);
    power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);

    static const char* const protocols = "013256"; // what the module calls them: 0 TCP, 1 UDP, 2 station, 3 Bluetooth, 5 BLE, 6 ESP-NOW
    static const uint8_t setup_of[] = { WIFI_PROTOCOL_TCP, WIFI_PROTOCOL_UDP, WIFI_PROTOCOL_BT, WIFI_PROTOCOL_UDPSTA, WIFI_PROTOCOL_BLE, WIFI_PROTOCOL_ESPNOW };
    bool all = true;
    for (int i = 0; i < 6; i++) {
        Setup.Tx[0].WifiProtocol = setup_of[i];
        power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
        if (mod.in_use["PROTOCOL"] != std::string(1, protocols[i])) all = false;
    }
    check("each protocol has its number there", all);

    com.out = "";
    wireless_module.HandleTask(TASK_ESPBRIDGE_SET_PASSWORD, 0, "a password?");
    check("the CLI sets the password", uartd_port.taken);
    wireless_module.HandleTask(TASK_ESPBRIDGE_GET_PASSWORD, 0, nullptr);
    check("  another command meanwhile is told to wait", com.out.find("try again") != std::string::npos);
    until_free(10000);
    check("  and it is in use after a restart", mod.in_use["PSWD"] == "a password?" && com.out.find("OK*PSWD=a password?") != std::string::npos);
    mod.commands = 0;
    wireless_module.HandleTask(TASK_ESPBRIDGE_SET_NETWORK_SSID, 0, "is this my network's name");
    until_free(10000);
    check("  a name of 24 characters is whole", mod.in_use["NETSSID"] == "is this my network's nam");
    com.out = ""; mod.commands = 0;
    wireless_module.HandleTask(TASK_ESPBRIDGE_GET_NETWORK_SSID, 0, nullptr);
    until_free(10000);
    check("  and is read back with one command", com.out == "  AT+NETSSID=?->OK+NETSSID=is this my network's nam\r\n" && mod.commands == 1);
    wireless_module.HandleTask(TASK_ESPBRIDGE_SET_NETWORK_SSID, 0, "");
    until_free(10000);
    check("  an empty one clears it", mod.in_use["NETSSID"] == "");

    mod.there = false; com.out = "";
    wireless_module.HandleTask(TASK_ESPBRIDGE_GET_PASSWORD, 0, nullptr);
    until_free(10000);
    check("no answer is told", com.out.find("->failed\r\n") != std::string::npos);
    ms = power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    snprintf(s, sizeof(s), "no module: the port is free again after %u ms, at its speed", ms);
    check(s, ms < 2500 && uart_baud == 115200 && !txinfo.Wireless()[0]);

    mod.there = true;
    mod.stored["NAME"] = "mLRS-Wireless-Bridge-v1.3.05";
    Setup.Tx[0].WifiChannel = WIFI_CHANNEL_1; strcpy(Setup.Common[0].BindPhrase, "other.");
    power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    check("an old one is told only what it knows", mod.in_use["WIFICHANNEL"] == "01" && mod.in_use["BINDPHRASE"] == "simula");
    com.out = "";
    wireless_module.HandleTask(TASK_ESPBRIDGE_GET_PASSWORD, 0, nullptr);
    check("  and the CLI says so", !uartd_port.taken && com.out.find("not supported") != std::string::npos);

    mod.stored["NAME"] = "something else";
    Setup.Tx[0].WifiChannel = WIFI_CHANNEL_6;
    power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    check("an ESP with other firmware is left alone", mod.commands == 1 && mod.stored["WIFICHANNEL"] == "01");
#else
    mod.stored = { { "NAME", "HC04" }, { "BAUD", "9600" }, { "PIN", "1234" } };
    uint32_t ms = power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    snprintf(s, sizeof(s), "a new one, at another speed, takes name and speed: %u ms", ms);
    check(s, ms < 5000 && mod.in_use["NAME"] == "Matek-TLRS-12345-BT" && mod.in_use["BAUD"] == "115200" && uart_baud == 115200);
    char name[11];
    txinfo.WirelessShort(name);
    check("  its name is known", !strcmp(name, "TLRS-12345"));

    ms = power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    snprintf(s, sizeof(s), "the next time nothing changes: %u ms", ms);
    check(s, ms < 50 && mod.commands == 1 && !mod.restarts);

    com.out = "";
    wireless_module.HandleTask(TASK_HC04BRIDGE_SETPIN, 4321, nullptr);
    ms = until_free(10000);
    check("the CLI sets the PIN, and the port waits until it is stored", mod.in_use["PIN"] == "4321" && ms >= 1500);
    com.out = "";
    wireless_module.HandleTask(TASK_HC04BRIDGE_GETPIN, 0, nullptr);
    ms = until_free(10000);
    check("  and reads it", com.out == "  AT+PIN=?->OK+PIN=4321\r\n" && ms < 50);

    mod.there = false;
    ms = power_up(TX_SERIAL_PORT_WIRELESS_BRIDGE);
    snprintf(s, sizeof(s), "no module: the port is free again after %u ms, at its speed", ms);
    check(s, ms < 1000 && uart_baud == 115200);
#endif

    printf((failures) ? "%d FAILED\n" : "all ok\n", failures);
    return failures != 0;
}
