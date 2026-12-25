//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// The modules' commands and the times they need come from mLRS, Copyright (c) MLRS project, OlliW @ www.olliw.eu
//*******************************************************
// The wireless module on the Tx's second UART: it passes the serial data on to a phone or a PC
//*******************************************************
// An ESP with the firmware of mLRS's wireless bridge (WiFi, Bluetooth), or an HC04 (Bluetooth). Both take AT commands on
// the UART that carries the data. At power up the module is told what the setup says, one command at a time, while the
// link is already looking for the receiver: until that is over the port is the module's, see tUartDPort::taken.
//
// USE_ESP_WIFI_BRIDGE            the ESP, with two pins to its RESET and GPIO0: held low, GPIO0 makes it take commands,
//                                and at a reset it starts its bootloader. "espboot" uses that to flash it over the com port
// USE_ESP_WIFI_BRIDGE_CONFIGURE  it takes commands. Else it has to be set up by hand
// USE_ESP_WIFI_BRIDGE_DTR_RTS    the com port's DTR and RTS arrive here: esptool starts the bootloader by itself
// USE_HC04_MODULE                the HC04
#ifndef WIRELESS_MODULE_H
#define WIRELESS_MODULE_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include "../common/hal/hal.h"
#include "../common/setup_types.h"
#include "tasks.h"


// early at power up: it should have started by the time it is set up
void wireless_module_power(uint8_t serial_port, uint8_t serial_port2)
{
#ifdef USE_ESP_WIFI_BRIDGE
    if (serial_port == TX_SERIAL_PORT_WIRELESS_BRIDGE || serial_port2 == TX_SERIAL_PORT2_WIRELESS_BRIDGE) {
        esp_gpio0_high();
        esp_reset_high();
    } else {
        esp_reset_low(); // not in use: it stays in reset
    }
#endif
}


#if !(defined USE_ESP_WIFI_BRIDGE || defined USE_HC04_MODULE)

class tWirelessModule
{
  public:
    void Init(void) {}
    void Tick_ms(void) {}
    void Do(void) {}
    void HandleTask(uint8_t task, uint16_t value, const char* const str) {}
};

#else

extern volatile uint32_t millis32(void);
extern tSetup Setup;
extern tGlobalConfig Config;


typedef enum { // esp_dtr_rts()
    ESP_DTR_SET = 0x01,
    ESP_RTS_SET = 0x02,
} ESP_DTR_RTS_ENUM;

#ifdef ESP_DTR_RTS_USB
uint8_t esp_dtr_rts(void)
{
    return (usb_dtr_is_set() ? 0 : ESP_DTR_SET) + (usb_rts_is_set() ? 0 : ESP_RTS_SET);
}
#endif


#ifdef USE_HC04_MODULE
#define MODULE_START_MS      0
#define MODULE_ANSWER_MS     100
#define MODULE_ROUNDS        1
#define MODULE_STORE_MS      1500 // after a change; 500 is not enough, 1000 is
#else
#define MODULE_START_MS      500 // it starts slowly
#define MODULE_ANSWER_MS     70 // at 9600 baud 50 is not enough, 60 is
#define MODULE_ROUNDS        3 // with Bluetooth it takes even longer
#define MODULE_STORE_MS      100
#define MODULE_RESTART_MS    1500 // 1000 is not always enough, 1200 is
#define MODULE_LISTEN_MS     50 // from GPIO0 low until it listens; 10 is not enough
#endif
#define MODULE_SPEEDS        7
#define MODULE_FLASH_BAUD    115200 // what a flash tool starts with, whatever the port runs at
#define MODULE_FLASH_TMO_MS  4000 // nothing of the flash tool: it is over. esptool waits up to 3 s
#define MODULE_BUTTON_MS     4000 // held so long the button starts the bootloader


class tWirelessModule
{
  public:
    void Init(void);
    void Tick_ms(void);
    void Do(void);
    void HandleTask(uint8_t task, uint16_t value, const char* const str);

  private:
    typedef enum {
        STEP_NONE = 0,
        STEP_SPEED, // one after the other, until it answers
        STEP_FIND, // its name
#ifdef USE_HC04_MODULE
        STEP_NAME,
        STEP_BAUD,
        STEP_STORED, // what was changed, it needs a while
        STEP_CLI, // a command of the CLI
#else
        STEP_BAUD,
        STEP_PROTOCOL,
        STEP_CHANNEL,
        STEP_POWER,
        STEP_PHRASE,
        STEP_RESTART,
        STEP_SSID, // the name it is seen under
        STEP_CLI,
        STEP_CLI_RESTART,
        STEP_CLI_SSID,
#endif
    } STEP_ENUM;

    void begin(uint8_t _step, uint16_t wait);
    void end(void);
    void set_baud(uint32_t baud);
    bool command(void);
    void send(void);
    bool read(void);
    void answered(void);
    void missed(void);
    uint16_t store_ms(void);
    void go_on(uint8_t _step, uint16_t wait);
    bool reply_is(const char* const s) { return !strncmp(reply, s, strlen(s)); }
    bool only_read(void) { return strlen(cmd) >= 2 && !strcmp(cmd + strlen(cmd) - 2, "=?"); }

    void ask_for_cli(const char* const what, const char* const value);
    void passthrough(bool until_flashed);
    void flash(void);

    uint8_t step;
    bool waiting; // before the step's command, else for its answer
    uint32_t since_ms;
    uint16_t wait_ms;

    uint32_t baud; // what the setup says
    uint32_t baud_found;
    uint8_t tries;

    char cmd[48];
    char reply[64 + 1];
    uint8_t reply_len;

#ifdef USE_HC04_MODULE
    char name[24];
#else
    uint32_t version;
    uint8_t dtr_rts_last;
    int8_t button_cnt;
    bool button;
    uint16_t button_ms;
#endif
};


void tWirelessModule::Init(void)
{
    step = STEP_NONE;
#ifdef USE_HC04_MODULE
    baud = 115200;
    uint8_t uid[STM32_MCU_UID_LEN];
    mcu_uid(uid);
    uint16_t id = 0;
    for (uint8_t i = 0; i < STM32_MCU_UID_LEN - 1; i++) id += uid[i] + ((uint16_t)uid[i + 1] << 8);
    strcpy(name, "Matek-TLRS-");
    strcat(name, u16toBCD_s(id));
    strcat(name, "-BT");
#else
    baud = (Setup.Tx[Config.ConfigId].SerialPort2 == TX_SERIAL_PORT2_WIRELESS_BRIDGE) ? Config.SerialBaudrate2 : Config.SerialBaudrate;
    version = 0;
    dtr_rts_last = 0;
    button_cnt = 0;
    button = false;
    button_ms = 0;
#endif

    if (Setup.Tx[Config.ConfigId].SerialPort != TX_SERIAL_PORT_WIRELESS_BRIDGE &&
        Setup.Tx[Config.ConfigId].SerialPort2 != TX_SERIAL_PORT2_WIRELESS_BRIDGE) return;
#ifdef USE_HC04_MODULE
    txinfo.SetWireless(name);
#endif
#if defined USE_HC04_MODULE || defined USE_ESP_WIFI_BRIDGE_CONFIGURE
    begin(STEP_SPEED, MODULE_START_MS);
#endif
}


void tWirelessModule::Tick_ms(void)
{
#ifdef DEVICE_HAS_ESP_WIFI_BRIDGE_BUTTON_FLASH
    if (button2_pressed()) { if (button_cnt < 50) button_cnt++; } else { if (button_cnt) button_cnt--; }
    if (button_cnt >= 50) button = true;
    if (!button_cnt) button = false;
    if (!button) button_ms = 0; else if (button_ms <= MODULE_BUTTON_MS) button_ms++;
#endif
}


//-------------------------------------------------------
// The commands
//-------------------------------------------------------

void tWirelessModule::begin(uint8_t _step, uint16_t wait)
{
    uartd_port.taken = true;
#ifdef USE_ESP_WIFI_BRIDGE
    esp_gpio0_low();
#endif
    tries = 0;
    baud_found = baud;
    go_on(_step, wait);
}


void tWirelessModule::end(void)
{
#ifdef USE_ESP_WIFI_BRIDGE
    esp_gpio0_high();
#endif
    if (baud_found != baud) uartd_setprotocol(baud, XUART_PARITY_NO, UART_STOPBIT_1);
    uartd_rx_flush();
    uartd_tx_flush();
    step = STEP_NONE;
    uartd_port.taken = false;
}


void tWirelessModule::go_on(uint8_t _step, uint16_t wait)
{
    step = _step;
    waiting = true;
    wait_ms = wait;
    since_ms = millis32();
}


// the step's command; false: there is nothing to tell
bool tWirelessModule::command(void)
{
#ifdef USE_HC04_MODULE
    switch (step) {
    case STEP_FIND: strcpy(cmd, "AT+NAME=?"); return true;
    case STEP_NAME: strcpy(cmd, "AT+NAME="); strcat(cmd, name); return true;
    case STEP_BAUD: strcpy(cmd, "AT+BAUD="); utoBCDstr(baud, cmd + 8); strcat(cmd, ",N"); return true;
    }
#else
    static const char protocol[WIFI_PROTOCOL_NUM] = { '0', '1', '3', '2', '5', '6' }; // the module's numbers
    static const char channel[WIFI_CHANNEL_NUM][3] = { "01", "06", "11", "13" };
    const tTxSetup* tx = &Setup.Tx[Config.ConfigId];

    switch (step) {
    case STEP_FIND: strcpy(cmd, "AT+NAME=?"); return true;
    case STEP_BAUD:
        if (baud_found == baud) return false;
        strcpy(cmd, "AT+BAUD=");
        utoBCDstr(baud, cmd + 8);
        return true;
    case STEP_PROTOCOL:
        strcpy(cmd, "AT+PROTOCOL=1");
        if (tx->WifiProtocol < WIFI_PROTOCOL_NUM) cmd[12] = protocol[tx->WifiProtocol];
        return true;
    case STEP_CHANNEL:
        strcpy(cmd, "AT+WIFICHANNEL=");
        strcat(cmd, channel[(tx->WifiChannel < WIFI_CHANNEL_NUM) ? tx->WifiChannel : WIFI_CHANNEL_6]);
        return true;
    case STEP_POWER:
        strcpy(cmd, "AT+WIFIPOWER=1");
        if (tx->WifiPower < WIFI_POWER_NUM) cmd[13] = '0' + tx->WifiPower;
        return true;
    case STEP_PHRASE:
        if (version < 10307) return false;
        strcpy(cmd, "AT+BINDPHRASE=");
        strcat(cmd, Setup.Common[Config.ConfigId].BindPhrase);
        return true;
    case STEP_RESTART:
    case STEP_CLI_RESTART: strcpy(cmd, "AT+RESTART"); return true; // it says no when nothing has changed
    case STEP_SSID:
    case STEP_CLI_SSID:
        if (version < 10307) return false;
        strcpy(cmd, "AT+WIFIDEVICENAME=?");
        return true;
    }
#endif
    return (step == STEP_CLI);
}


void tWirelessModule::set_baud(uint32_t _baud)
{
    baud_found = _baud;
    uartd_setprotocol(_baud, XUART_PARITY_NO, UART_STOPBIT_1);
    uartd_rx_flush();
    uartd_tx_flush();
}


void tWirelessModule::send(void)
{
    uartd_rx_flush();
    uartd_putbuf((uint8_t*)cmd, strlen(cmd));
    reply_len = 0;
    waiting = false;
    since_ms = millis32();
}


// true: a whole line is there
bool tWirelessModule::read(void)
{
    while (uartd_rx_available()) {
        char c = uartd_getc();
        if (reply_len >= sizeof(reply) - 1) reply_len = 0; // no answer is that long
        reply[reply_len++] = c;
        if (c == '\n') return true;
    }
    return false;
}


void tWirelessModule::Do(void)
{
#ifdef DEVICE_HAS_ESP_WIFI_BRIDGE_BUTTON_FLASH
    if (button_ms > MODULE_BUTTON_MS) HandleTask(TASK_ESPBRIDGE_FLASH, 0, "");
#endif
#ifdef USE_ESP_WIFI_BRIDGE_DTR_RTS
    uint8_t dtr_rts = esp_dtr_rts();
    if (dtr_rts_last == (ESP_DTR_SET | ESP_RTS_SET) && dtr_rts == ESP_DTR_SET) flash(); // as a flash tool begins
    dtr_rts_last = dtr_rts;
#endif

    if (step == STEP_NONE) return;
    bool over = (millis32() - since_ms >= ((waiting) ? wait_ms : MODULE_ANSWER_MS));

    if (waiting) {
        if (!over) return;
        if (step == STEP_SPEED) {
            static const uint32_t others[MODULE_SPEEDS - 1] = { 9600, 19200, 38400, 57600, 115200, 230400 };
            uint8_t n = tries % MODULE_SPEEDS;
            set_baud((n) ? others[n - 1] : baud);
            go_on(STEP_FIND, 5); // a few characters' time
            return;
        }
        if (command()) send(); else missed();
        return;
    }

    if (read()) {
        bool ok = (reply_len > 3 && reply[0] == 'O' && reply[1] == 'K' && reply[reply_len - 2] == '\r');
        reply[reply_len - ((ok) ? 2 : 0)] = '\0';
        if (ok) answered(); else missed();
    } else
    if (over) {
        missed();
    }
}


// what follows has to wait until the module has stored a change. A '*' in the place of the '+' says that there was one
uint16_t tWirelessModule::store_ms(void)
{
#ifndef USE_HC04_MODULE
    if (version >= 10307 && reply[2] == '+') return 5;
#endif
    return MODULE_STORE_MS;
}


void tWirelessModule::answered(void)
{
#ifdef USE_HC04_MODULE
    switch (step) {
    case STEP_FIND:
        if (!reply_is("OK+NAME=")) { missed(); return; }
        if (!strcmp(reply + 8, name) && baud_found == baud) { end(); return; }
        go_on(STEP_NAME, 0);
        return;
    case STEP_NAME: go_on(STEP_BAUD, store_ms()); return;
    case STEP_BAUD: go_on(STEP_STORED, store_ms()); return; // it answers at the old speed, then has the new one
    case STEP_CLI:
        Serials.com->puts(reply);
        Serials.com->puts(CLI_LINEND);
        if (only_read()) break;
        go_on(STEP_STORED, store_ms());
        return;
    }
    end();
#else
    switch (step) {
    case STEP_FIND:
        if (!reply_is("OK+NAME=mLRS-Wireless-Bridge")) { end(); return; } // an ESP with something else
        if (reply_len > 32) version = version_from_str(reply + 28);
        go_on(STEP_BAUD, 0);
        return;
    case STEP_RESTART:
    case STEP_CLI_RESTART:
        set_baud(baud);
        go_on(step + 1, MODULE_RESTART_MS);
        return;
    case STEP_SSID:
    case STEP_CLI_SSID:
        if (reply_is("OK+WIFIDEVICENAME=")) txinfo.SetWireless(reply + 18);
        end();
        return;
    case STEP_CLI:
        Serials.com->puts(reply);
        Serials.com->puts(CLI_LINEND);
        if (only_read()) { end(); return; }
        break;
    }
    go_on(step + 1, store_ms());
#endif
}


// no answer, a no, or nothing to ask: the next one
void tWirelessModule::missed(void)
{
    switch (step) {
    case STEP_FIND:
        if (++tries >= MODULE_ROUNDS * MODULE_SPEEDS) end(); else go_on(STEP_SPEED, 0);
        return;
    case STEP_CLI:
        Serials.com->puts("failed" CLI_LINEND);
        end();
        return;
#ifndef USE_HC04_MODULE
    case STEP_RESTART: // "KO": it need not
    case STEP_CLI_RESTART:
        set_baud(baud);
        // fall through
    case STEP_BAUD:
    case STEP_PROTOCOL:
    case STEP_CHANNEL:
    case STEP_POWER:
    case STEP_PHRASE:
        go_on(step + 1, 0);
        return;
#endif
    }
    end();
}


//-------------------------------------------------------
// The CLI and the display ask
//-------------------------------------------------------

// value: nullptr to read it
void tWirelessModule::ask_for_cli(const char* const what, const char* const value)
{
    Serials.com->puts("  ");
    if (step != STEP_NONE) {
        Serials.com->puts("the wireless module is being set up, try again in a few seconds" CLI_LINEND);
        return;
    }
#ifndef USE_HC04_MODULE
    if (version < 10309) {
        Serials.com->puts("not supported by this wireless bridge version" CLI_LINEND);
        return;
    }
#endif

    strcpy(cmd, "AT+");
    strcat(cmd, what);
    strcat(cmd, "=");
    if (!value) {
        strcat(cmd, "?");
        Serials.com->puts(cmd);
    } else {
        Serials.com->puts(cmd);
        Serials.com->puts(value);
        uint8_t len = strlen(cmd);
#ifdef USE_HC04_MODULE
        strcpy(cmd + len, value);
#else
        for (uint8_t i = 0; i < 24; i++) cmd[len + i] = 0xFF; // it wants 24 characters, these it leaves out
        cmd[len + 24] = '\0';
        for (uint8_t i = 0; i < 24 && value[i]; i++) cmd[len + i] = value[i];
#endif
    }
    Serials.com->puts("->");

#ifdef USE_HC04_MODULE
    begin(STEP_CLI, 0);
#else
    begin(STEP_CLI, MODULE_LISTEN_MS);
#endif
}


void tWirelessModule::HandleTask(uint8_t task, uint16_t value, const char* const str)
{
    switch (task) {
#ifdef USE_ESP_WIFI_BRIDGE
    case TASK_ESPBRIDGE_FLASH:
        display.Notice("FLASH ESP");
        esp_reset_low();
        esp_gpio0_low();
        delay_ms(10);
        esp_reset_high();
        delay_ms(100); // an ESP8285 needs more than 10
        esp_gpio0_high();
        delay_ms(10);
        passthrough(false);
        break;
    case TASK_ESPBRIDGE_PASSTHROUGH:
        display.Notice("ESP\nPASSTHRU");
        passthrough(false);
        break;
#ifdef USE_ESP_WIFI_BRIDGE_CONFIGURE
    case TASK_ESPBRIDGE_GET_PASSWORD:     ask_for_cli("PSWD", nullptr); break;
    case TASK_ESPBRIDGE_SET_PASSWORD:     ask_for_cli("PSWD", str); break;
    case TASK_ESPBRIDGE_GET_NETWORK_SSID: ask_for_cli("NETSSID", nullptr); break;
    case TASK_ESPBRIDGE_SET_NETWORK_SSID: ask_for_cli("NETSSID", str); break;
#endif
#endif
#ifdef USE_HC04_MODULE
    case TASK_HC04BRIDGE_PASSTHROUGH:
        display.Notice("HC04\nPASSTHRU");
        passthrough(false);
        break;
    case TASK_HC04BRIDGE_GETPIN: ask_for_cli("PIN", nullptr); break;
    case TASK_HC04BRIDGE_SETPIN: ask_for_cli("PIN", utoBCD_s(value)); break;
#endif
    }
}


//-------------------------------------------------------
// The module and the com port, straight through
//-------------------------------------------------------

// a flash tool is there: it moves RESET and GPIO0 itself
void tWirelessModule::flash(void)
{
#ifdef USE_ESP_WIFI_BRIDGE_DTR_RTS
    display.Notice("ESP\nFLASHING");
    passthrough(true);
    tasks.Set(TASK_RESTART_CONTROLLER);
#endif
}


// until the power goes, or until a flash tool has been silent for a while
void tWirelessModule::passthrough(bool until_flashed)
{
    step = STEP_NONE;
    tSerialBase* com = Serials.com;
#ifdef USE_COM_ON_SERIAL
    com = Serials.ser_or_com_set_to_com();
#endif
    uint32_t speed = MODULE_FLASH_BAUD;
    com->SetBaudRate(speed);
    com->flush();
    set_baud(speed);
    leds.InitPassthrough();

#ifdef USE_ESP_WIFI_BRIDGE
    uint32_t last_ms = millis32();
#endif
    while (1) {
        watchdog_refresh();
        if (doSysTask()) {
            serial_poll();
            leds.TickPassthrough_ms();
        }

#ifdef USE_ESP_WIFI_BRIDGE_DTR_RTS
        uint8_t dtr_rts = esp_dtr_rts();
        if (until_flashed && dtr_rts != dtr_rts_last) {
            if (dtr_rts & ESP_RTS_SET) esp_reset_high(); else esp_reset_low();
            if (dtr_rts & ESP_DTR_SET) esp_gpio0_high(); else esp_gpio0_low();
        }
        dtr_rts_last = dtr_rts;
#endif
#ifdef DEVICE_HAS_COM_ON_USB
        if (usb_baudrate() != speed) {
            speed = usb_baudrate();
            set_baud(speed);
            com->flush();
        }
#endif

        for (uint8_t n = 0; n < 64 && com->available() && uartd_tx_notfull(); n++) {
            uint8_t c = com->getc();
            uartd_putbuf(&c, 1);
#ifdef USE_ESP_WIFI_BRIDGE
            last_ms = millis32();
#endif
        }
        for (uint8_t n = 0; n < 64 && uartd_rx_available() && !com->full(); n++) com->putc(uartd_getc());

#ifdef USE_ESP_WIFI_BRIDGE
        if (until_flashed && millis32() - last_ms > MODULE_FLASH_TMO_MS) {
            esp_reset_low();
            delay_ms(100);
            esp_reset_high();
            display.Notice(nullptr);
            return;
        }
#endif
    }
}


#endif // USE_ESP_WIFI_BRIDGE || USE_HC04_MODULE

#endif // WIRELESS_MODULE_H
