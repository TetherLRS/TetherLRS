//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The Tx's command line
//*******************************************************
// A line ends at a line end, ',' or ';', and the table below says what to do with it. What is longer than a few lines is
// printed as the port has room for it, a part each cycle: the link does not wait for a port.
#ifndef TX_CLI_H
#define TX_CLI_H
#pragma once


#include <ctype.h>
#include <string.h>
#include "../common/hal/hal.h"
#include "../common/cli_base.h"
#include "../common/tlrs_key.h"
#include "tasks.h"
#include "tx_scan.h"
#include "link_history.h"
#ifdef USE_SERIAL_ESCAPE
#include "sik_at.h"
#endif


extern volatile uint32_t millis32(void);
extern bool connected(void);
extern bool connected_and_rx_setup_available(void);
extern bool slot_connected(uint8_t slot);
extern uint8_t rx_log_wanted;
extern bool rx_log_here;
extern tRxCmdFrameRxLog rx_log;
extern uint8_t tx_rx_selected(void);
extern uint8_t tx_bond_lanes(void);
extern uint8_t tx_antenna_lq(uint8_t antenna);
extern uint8_t tx_mode_current(void);
extern bool tx_rx_slot_info(uint8_t slot, char* const name_21, uint32_t* const version, uint8_t* const lq, int8_t* const rssi);
extern tSerialPorts Serials;
extern tStats stats;
extern tTxInfo txinfo;
extern tTxTasks tasks;
extern tTxScan scan;

#include "tx_update.h"


#define CLI_LINE_TMO_MS   2000
#define CLI_PRINT_US      1000 // at most each cycle
#define CLI_STATS_ROOM    220 // of its line
#define CLI_STATS_MS      500
#define CLI_RX_LOG_TMO_MS 3000


class tTxCli : public tCliBase
{
  public:
    void Init(void);
    void Do(void); // each cycle

  private:
    //-- commands

    typedef enum : uint8_t {
        TAKES_NOTHING = 0,
        TAKES_NUMBER, // behind a '=' or not
        TAKES_NUMBER_OR_NOT,
        TAKES_TEXT, // behind a '=', "" too
        TAKES_ANY,
    } TAKES_ENUM;

    typedef struct {
        const char* name;
        TAKES_ENUM takes;
        void (tTxCli::*run)(void); // nullptr: just the task
        TX_TASK_ENUM task;
        const char* usage; // for the help: what comes after the name
        const char* help; // nullptr: not there
    } tCommand;

    static const tCommand commands[];

    bool takes(const tCommand* const c);
    void command(void);
    void layout_warning(void);
    void config_id(void);

    char* text; // what came with the command
    uint32_t number;
    bool number_there;

    void help(void) { print(&tTxCli::print_help); }
    void version(void);
    void param(void);
    void param_list(void);
    void store(void);
    void reload(void);
    void set_config_id(void);
    void bind_start(void);
    void rx_select(void);
    void rx_list(void);
    void link_key(void);
    void custom_plan(void);
    void stats_start(void);
    void log(void) { print(&tTxCli::print_log); }
    void log_rx(void);
    void history(void);
    void timing(void);
    void frequencies(void) { print(&tTxCli::print_frequencies); }
    void scan_start(void);
    void update_rx(void);
#ifdef USE_SERIAL_ESCAPE
    void escape_exit(void);
#endif
#ifdef USE_ESP_WIFI_BRIDGE_CONFIGURE
    void esp_name(void);
    void esp_password(void);
    void esp_network(void);
#endif
#ifdef USE_HC04_MODULE
    void hc04_pin(void);
#endif

    bool slot_wrong(void); // says it too
    bool plan_edges(uint32_t* const fmin, uint32_t* const fmax);
    void print_plan(const tCommonSetup* const c);

    //-- what is printed bit by bit

    typedef enum : uint8_t {
        PRINT_DONE = 0,
        PRINT_MORE,
        PRINT_LATER, // there is nothing to print yet
    } PRINT_ENUM;

    typedef PRINT_ENUM (tTxCli::*tPrinter)(void); // prints a line, CLI_LINE_ROOM at most

    void print(tPrinter p) { printer = p; index = 0; }
    bool print_stopped(void); // by a character

    tPrinter printer; // nullptr: a command can come
    uint16_t index; // of its line, 0: it begins
    uint32_t tlast_ms; // of the last character, or of what the printer waits for

    PRINT_ENUM print_help(void);
    PRINT_ENUM print_params(void);
    PRINT_ENUM print_stats(void);
    PRINT_ENUM print_log(void);
    PRINT_ENUM print_log_rx(void);
    PRINT_ENUM print_frequencies(void);
    PRINT_ENUM print_scan(void);
    PRINT_ENUM print_history(void);
    PRINT_ENUM print_update_rx(void);

    typedef enum : uint8_t {
        LIST_ALL = 0,
        LIST_COMMON,
        LIST_TX,
        LIST_RX,
    } LIST_ENUM;
    uint8_t list;

    void log_rx_get(uint8_t page);

    void history_print_sum(void);
    bool history_sector_read(void);
    uint16_t history_wanted; // 0: all, a line each
    uint16_t history_sector;
    uint16_t history_sectors_left;
    uint16_t history_rec; // in the sector
    uint32_t history_lines;
    tHistorySum history_sum;

#ifdef USE_SERIAL_ESCAPE
    void sik_at(const tSikAtCmd* const c);
    void sik_info(uint8_t n, bool remote);
    bool sik_get(uint8_t n, bool remote, uint32_t* const v);
    bool sik_set(uint8_t n, bool remote, uint32_t v);
    bool sik_store_pending; // AT&W, stored at ATZ
#endif
};


//-------------------------------------------------------
// The commands
//-------------------------------------------------------
// in the order of the help

const tTxCli::tCommand tTxCli::commands[] = {
    { "help",        TAKES_NOTHING,       &tTxCli::help,          TASK_NONE, "", "this page, also h or ?" },
    { "h",           TAKES_NOTHING,       &tTxCli::help,          TASK_NONE, "", nullptr },
    { "?",           TAKES_NOTHING,       &tTxCli::help,          TASK_NONE, "", nullptr },
    { "v",           TAKES_NOTHING,       &tTxCli::version,       TASK_NONE, "", "device and version, the receiver's too" },
    { "pl",          TAKES_ANY,           &tTxCli::param_list,    TASK_NONE, " [c, tx or rx]", "the parameters: all, the common ones, the Tx's, the Rx's" },
    { "p",           TAKES_ANY,           &tTxCli::param,         TASK_NONE, " name [= value]", "a parameter and what it can be, or set it" },
    { "pstore",      TAKES_NOTHING,       &tTxCli::store,         TASK_NONE, "", "store the parameters" },
    { "reload",      TAKES_NOTHING,       &tTxCli::reload,        TASK_NONE, "", "back to the stored parameters" },
    { "setconfigid", TAKES_NUMBER,        &tTxCli::set_config_id, TASK_NONE, " = 0..9", "another set of parameters" },
    { "bind",        TAKES_NUMBER_OR_NOT, &tTxCli::bind_start,    TASK_NONE, " [= slot]", "start binding, the receiver gets that reply slot" },
    { "setrx",       TAKES_NUMBER,        &tTxCli::rx_select,     TASK_NONE, " = slot", "the receiver the parameters and stats are of (Rx Count > 1)" },
    { "rxlist",      TAKES_NOTHING,       &tTxCli::rx_list,       TASK_NONE, "", "the receivers: slot, state, name, version, LQ, RSSI" },
    { "linkkey",     TAKES_ANY,           &tTxCli::link_key,      TASK_NONE, " [= hex]", "show, set (64 hex digits) or clear (none) the link key" },
    { "customplan",  TAKES_ANY,           &tTxCli::custom_plan,   TASK_NONE, " [= kHz/span/lbt/dBm]", "the plan of Region = custom" },
    { "stats",       TAKES_NOTHING,       &tTxCli::stats_start,   TASK_NONE, "", "how the link is, twice a second" },
    { "log",         TAKES_NOTHING,       &tTxCli::log,           TASK_NONE, "", "what happened to this radio" },
    { "log rx",      TAKES_NOTHING,       &tTxCli::log_rx,        TASK_NONE, "", "what happened to the receiver" },
    { "history",     TAKES_NUMBER_OR_NOT, &tTxCli::history,       TASK_NONE, " [number]", "the last times the link was up, or that one second by second (CSV)" },
    { "timing",      TAKES_NOTHING,       &tTxCli::timing,        TASK_NONE, "", "how long the steps of a cycle took at most, since it was last asked" },
    { "listfreqs",   TAKES_NOTHING,       &tTxCli::frequencies,   TASK_NONE, "", "the frequencies the link hops over" },
    { "scan",        TAKES_NOTHING,       &tTxCli::scan_start,    TASK_NONE, "", "how loud it is on each channel, the link stops meanwhile" },
    { "update rx",   TAKES_NOTHING,       &tTxCli::update_rx,     TASK_NONE, "", "for the app: a new firmware for the receiver, over the link" },
#ifdef USE_SERIAL_ESCAPE
    { "exit",        TAKES_NOTHING,       &tTxCli::escape_exit,   TASK_NONE, "", "back to data on the serial port, also ato" },
    { "ato",         TAKES_NOTHING,       &tTxCli::escape_exit,   TASK_NONE, "", nullptr },
    { "ati5",        TAKES_NOTHING,       nullptr,                TASK_NONE, ", ATSn=v...", "SiK's AT commands, RT... for the receiver" }, // sik_at()
#endif
#if !defined ESP32 || defined CONFIG_IDF_TARGET_ESP32C3 || defined CONFIG_IDF_TARGET_ESP32S3 // the others cannot in software
    { "systemboot",  TAKES_NOTHING,       nullptr,                TASK_SYSTEM_BOOT, "", "restart into the boot loader" },
#endif
#ifdef USE_ESP_WIFI_BRIDGE // the first two end with a new power up
    { "esppt",       TAKES_NOTHING,       nullptr,                TASK_ESPBRIDGE_PASSTHROUGH, "", "talk to the wireless module" },
    { "espboot",     TAKES_NOTHING,       nullptr,                TASK_ESPBRIDGE_FLASH, "", "restart the wireless module to flash it" },
#endif
#ifdef USE_ESP_WIFI_BRIDGE_CONFIGURE
    { "espname",         TAKES_NOTHING, &tTxCli::esp_name,     TASK_NONE, "", "the wireless module's name" },
    { "esp get pswd",    TAKES_NOTHING, nullptr,               TASK_ESPBRIDGE_GET_PASSWORD, "", "its password (TCP, UDP, UDP STA)" },
    { "esp set pswd",    TAKES_TEXT,    &tTxCli::esp_password, TASK_NONE, " = text", "8 to 24 characters, nothing clears it" },
    { "esp get netssid", TAKES_NOTHING, nullptr,               TASK_ESPBRIDGE_GET_NETWORK_SSID, "", "the network it joins (UDP STA)" },
    { "esp set netssid", TAKES_TEXT,    &tTxCli::esp_network,  TASK_NONE, " = text", "24 characters at most" },
#endif
#ifdef USE_HC04_MODULE
    { "hc04 pt",     TAKES_NOTHING, nullptr,           TASK_HC04BRIDGE_PASSTHROUGH, "", "talk to the HC04, until a new power up" },
    { "hc04 getpin", TAKES_NOTHING, nullptr,           TASK_HC04BRIDGE_GETPIN, "", "its PIN" },
    { "hc04 setpin", TAKES_NUMBER,  &tTxCli::hc04_pin, TASK_NONE, " = 1000..9999", "set it" },
#endif
};

#define CLI_COMMANDS_NUM  (sizeof(tTxCli::commands) / sizeof(tTxCli::commands[0]))


void tTxCli::Init(void)
{
    com = Serials.com;
    printer = nullptr;
    LineClear();
    rx_update.Init(com);
#ifdef USE_SERIAL_ESCAPE
    sik_store_pending = false;
#endif
}


void tTxCli::Do(void)
{
    if (!com) return;

    if (rx_update.On()) { // the port is the app's and the receiver's
        if (!rx_update.Do()) putsn("  update rx: over, nothing came for 3 s");
        return;
    }

    if (printer) {
        uint16_t tstart_us = micros16();
        while (com->tx_room() >= CLI_LINE_ROOM && (uint16_t)(micros16() - tstart_us) < CLI_PRINT_US) {
            PRINT_ENUM res = (this->*printer)();
            if (res == PRINT_DONE) printer = nullptr;
            if (res != PRINT_MORE) break;
        }
        return;
    }

    uint32_t tnow_ms = millis32();
    if (len && tnow_ms - tlast_ms > CLI_LINE_TMO_MS) { putsn(">"); putsn("  timeout"); LineClear(); }

    char c;
    while (!printer && !rx_update.On() && CharTake(&c)) {
        tlast_ms = tnow_ms;
        if (!LineTake(c)) continue;
        command();
        LineClear();
        return; // what it asks for is done before the next line
    }
}


void tTxCli::command(void)
{
#ifdef USE_SERIAL_ESCAPE
    // SiK programs send bare line ends around their commands, and AT and RT lines get SiK's answers
    if (!len) return;
    tSikAtCmd sik_cmd;
    if (LineOk() && sik_at_parse(line, &sik_cmd)) { putsn(""); sik_at(&sik_cmd); return; }
#endif
    putsn(">");
    if (!LineOk()) { putsn("err: the line is too long"); return; }
    if (!len) { putsn("  empty cmd"); return; }

    for (uint8_t i = 0; i < CLI_COMMANDS_NUM; i++) {
        const tCommand* const c = &commands[i];
        if (!takes(c)) continue;
        if (c->run) (this->*(c->run))(); else tasks.Set(c->task);
        return;
    }
    putsn("  invalid cmd");
}


bool tTxCli::takes(const tCommand* const c)
{
    text = After(c->name);
    if (!text) return false;

    switch (c->takes) {
    case TAKES_NOTHING:
        return !*text;
    case TAKES_NUMBER:
    case TAKES_NUMBER_OR_NOT:
        number_there = *text;
        if (!number_there) return (c->takes == TAKES_NUMBER_OR_NOT);
        return text_to_number(&number, (*text == '=') ? Value(text) : text);
    case TAKES_TEXT:
        if (*text != '=') return false;
        text = Value(text);
        return true;
    case TAKES_ANY:
        return true;
    }
    return false;
}


tTxCli::PRINT_ENUM tTxCli::print_help(void)
{
    if (index >= CLI_COMMANDS_NUM) return PRINT_DONE;

    const tCommand* const c = &commands[index++];
    if (!c->help) return PRINT_MORE;
    puts("  "); puts(c->name); puts(c->usage);
    for (uint8_t n = strlen(c->name) + strlen(c->usage); n < 22; n++) putc(' ');
    puts(" -> "); putsn(c->help);
    return PRINT_MORE;
}


bool tTxCli::print_stopped(void)
{
    char c;
    return CharTake(&c);
}


//-- device

void tTxCli::layout_warning(void)
{
    if (!connected_and_rx_setup_available() || SetupMetaData.rx_setup_layout == SETUPLAYOUT) return;
    bool rx_old = (SetupMetaData.rx_setup_layout < SETUPLAYOUT);
    putsn((rx_old) ? "!! Rx param version smaller than Tx param version. !!" : "!! Tx param version smaller than Rx param version. !!");
    putsn((rx_old) ? "!! Please upgrade receiver.                        !!" : "!! Please upgrade Tx module.                       !!");
}


void tTxCli::version(void)
{
    layout_warning();
    puts("  Tx: " DEVICE_NAME ", " VERSIONONLYSTR);
    if (txinfo.Wireless()[0]) { puts(", "); puts(txinfo.Wireless()); }
    putsn("");

    puts("  Rx: ");
    if (!connected()) {
        putsn("receiver not connected");
    } else if (!connected_and_rx_setup_available()) { // while a link task goes on, or another receiver was picked
        putsn("- (unexpected error)");
    } else {
        char s[32];
        version_to_str(s, SetupMetaData.rx_firmware_version);
        puts(SetupMetaData.rx_device_name); puts(", "); putsn(s);
    }
}


//-- parameters

void tTxCli::config_id(void)
{
    layout_warning();
    puts("ConfigId:"); putsn(utoBCD_s(Config.ConfigId));
}


void tTxCli::param(void)
{
    uint8_t idx;
    const char* const value = ParamValue(&idx, text);
    if (!value) return;
    if (params.IsRx(idx) && !connected_and_rx_setup_available()) { putsn("warn: receiver not connected"); return; }

    bool asked = (*value == '?');
    PARAM_SET_ENUM res = (asked) ? PARAM_AS_IT_WAS : ParamSet(idx, value);
    if (res == PARAM_REFUSED) return;
    config_id();
    PrintParam(idx);
    if (asked) PrintOptions(idx);
    if (res != PARAM_CHANGED || params.IsTx(idx)) return;
    if (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF) putsn("warn: Tx Downlink is off, the receiver may not follow: turn it on first");
    tasks.Set(TASK_RX_PARAM_SET);
}


void tTxCli::param_list(void)
{
    const char* const names[] = { "", "c", "tx", "rx" };
    for (list = LIST_ALL; list <= LIST_RX; list++) {
        if (same_text(names[list], text)) { config_id(); print(&tTxCli::print_params); return; }
    }
    putsn("  invalid cmd");
}


tTxCli::PRINT_ENUM tTxCli::print_params(void)
{
    bool rx_there = connected_and_rx_setup_available();
    if (!index && list != LIST_TX && !rx_there) putsn("warn: receiver not connected");

    while (index < PARAMS_NUM) {
        uint8_t idx = index++;
        bool tx = params.IsTx(idx), rx = params.IsRx(idx);
        if ((list == LIST_TX && !tx) || (list == LIST_RX && !rx) || (list == LIST_COMMON && (tx || rx)) || (rx && !rx_there)) continue;
        PrintParam(idx);
        return PRINT_MORE;
    }
    return PRINT_DONE;
}


void tTxCli::store(void)
{
    tasks.Set(TASK_PARAM_STORE);
    config_id();
    if (!connected()) putsn("warn: receiver not connected");
    putsn((connected()) ? "  parameters stored" : "  Tx parameters stored");
}


void tTxCli::reload(void)
{
    tasks.Set(TASK_PARAM_RELOAD);
    config_id();
    if (!connected()) putsn("warn: receiver not connected");
    putsn((connected()) ? "  parameters reloaded" : "  Tx parameters reloaded");
}


void tTxCli::set_config_id(void)
{
    if (number >= SETUP_CONFIG_NUM) { putsn("err: invalid config id number (0-9)"); return; }
    config_id();
    if (number == Config.ConfigId) { putsn("  no change required"); return; }
    tasks.Set(TASK_CHANGE_CONFIG_ID, number);
    puts("  change ConfigId to "); putsn(utoBCD_s(number));
}


// linkkey, linkkey = <64 hex digits>, linkkey = none: the key stays on this radio
void tTxCli::link_key(void)
{
    if (!*text) {
        putsn(tlrs_key_is_set(Setup.LinkKey) ? "  link key: set" : "  link key: not set");
    } else {
        const char* const value = Value(text);
        if (!value || !tlrs_key_from_text(value, Setup.LinkKey)) { putsn("err: 64 hex digits, or none"); return; }
        putsn(tlrs_key_is_set(Setup.LinkKey) ? "  link key: set, pstore keeps it, the receiver needs the same" : "  link key: cleared, pstore keeps it");
    }
    // the key is the encryption's: without that a link comes up whatever the other radio's key
    if (!tlrs_key_is_set(Setup.LinkKey) || Setup.Common[Config.ConfigId].Privacy != PRIVACY_NONE) return;
    putsn((SetupMetaData.Privacy_allowed_mask) ? "  warn: not used while Privacy is off" : "  warn: not used, this radio cannot encrypt");
}


// the edges of a band, for a custom plan to stay inside; false: a dual band pair has none
bool tTxCli::plan_edges(uint32_t* const fmin, uint32_t* const fmax)
{
    switch (Setup.Common[Config.ConfigId].FrequencyBand) {
    case SETUP_FREQUENCY_BAND_2P4_GHZ: *fmin = 2400000; *fmax = 2483500; return true;
    case SETUP_FREQUENCY_BAND_915_MHZ_FCC: *fmin = 902000; *fmax = 928000; return true;
    case SETUP_FREQUENCY_BAND_868_MHZ: *fmin = 863000; *fmax = 870000; return true;
    case SETUP_FREQUENCY_BAND_866_MHZ_IN: *fmin = 865000; *fmax = 867000; return true;
    case SETUP_FREQUENCY_BAND_433_MHZ: *fmin = 433050; *fmax = 434790; return true;
    case SETUP_FREQUENCY_BAND_70_CM_HAM: *fmin = 430000; *fmax = 440000; return true;
    default: return false;
    }
}


// customplan, customplan = <centre kHz>/<span kHz>/<lbt 0 or 1>/<max dBm>
void tTxCli::custom_plan(void)
{
    tCommonSetup* const c = &Setup.Common[Config.ConfigId];
    if (!*text) { print_plan(c); return; }

    uint32_t v[4];
    uint8_t n = 0;
    for (char* s = Value(text); s; n++) {
        char* const next = strchr(s, '/'); // a comma ends the line
        if (next) *next = '\0';
        if (n >= 4 || !text_to_number(&v[n], s)) { n = 0; break; }
        s = (next) ? next + 1 : nullptr;
    }
    if (n != 4) { putsn("err: customplan = <centre kHz>/<span kHz>/<lbt 0 or 1>/<max dBm>"); return; }

    uint32_t fmin, fmax;
    if (!plan_edges(&fmin, &fmax)) { putsn("err: a dual band pair has no custom plan"); return; }
    if (v[0] < fmin || v[0] > fmax) {
        puts("err: the centre is outside the band, "); puts(utoBCD_s(fmin)); puts(" to "); puts(utoBCD_s(fmax)); putsn(" kHz");
        return;
    }
    if (v[1] < 25 || v[1] > fmax - fmin) { putsn("err: the span is 25 kHz up to the band's width"); return; }
    if (v[2] > 1) { putsn("err: lbt is 0 or 1"); return; }
    if (v[3] > 33) { putsn("err: the power cap is 0 to 33 dBm"); return; }

    c->CustomFreqKHz = v[0];
    c->CustomSpanKHz = v[1];
    c->CustomLbt = v[2];
    c->CustomPowerMaxDbm = v[3];
    print_plan(c);
    putsn("  pstore keeps it, Region = custom runs it");
}


void tTxCli::print_plan(const tCommonSetup* const c)
{
    puts("  custom plan: "); puts(utoBCD_s(c->CustomFreqKHz)); puts(" kHz centre, "); puts(utoBCD_s(c->CustomSpanKHz)); puts(" kHz span, ");
    puts((c->CustomLbt) ? "LBT on, " : "no LBT, "); puts(utoBCD_s(c->CustomPowerMaxDbm)); puts(" dBm (");
    puts(utoBCD_s(cvt_power(c->CustomPowerMaxDbm))); putsn(" mW) max");

    uint16_t modes = mode_mask_for_band(c->FrequencyBand, REGION_CUSTOM, c->CustomSpanKHz);
    uint8_t mode = (c->Mode < MODE_AUTO) ? c->Mode : Config.Mode; // auto: the one in use
    if (!(modes & (1 << mode))) mode = mode_auto_base(modes); // which the plan starts with
    uint16_t bw = mode_radio(mode, c->FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ)->bw_khz;
    uint16_t n = c->CustomSpanKHz / bw;
    if (n < 1) n = 1;
    if (n > FHSS_MAX_NUM) n = FHSS_MAX_NUM;
    char s[PARAM_OPTION_LEN];
    params.Option(s, PARAM_OF(Common[0].Mode), mode);
    puts("  "); puts(utoBCD_s(n)); puts(" channel(s) of "); puts(utoBCD_s(bw)); puts(" kHz at "); putsn(s);

    if (bw > c->CustomSpanKHz) putsn("  warn: no speed of this radio is as narrow as the plan");
#ifndef USE_REGION_EU
    if (c->CustomLbt) putsn("  warn: this radio cannot listen before talk, it sends anyway");
#endif
}


//-- receivers

bool tTxCli::slot_wrong(void)
{
    if (number < Config.RxCount) return false;
    putsn("err: the slot is 0 up to Rx Count - 1");
    return true;
}


void tTxCli::bind_start(void)
{
    if (!number_there) {
        tasks.Set(TASK_BIND_START, BIND_SLOT_KEEP);
        putsn("  Tx entered bind mode");
    } else if (!slot_wrong()) {
        tasks.Set(TASK_BIND_START, number);
        puts("  Tx entered bind mode, the receiver gets slot "); putsn(utoBCD_s(number));
    }
}


void tTxCli::rx_select(void)
{
    if (slot_wrong()) return;
    tasks.Set(TASK_SELECT_RX, number);
    puts("  receiver "); puts(utoBCD_s(number)); putsn(" selected, its parameters follow once it answers");
}


// a line each, the selected one marked
void tTxCli::rx_list(void)
{
    for (uint8_t slot = 0; slot < Config.RxCount; slot++) {
        char name[20 + 1], s[32];
        uint32_t version;
        uint8_t lq;
        int8_t rssi;
        bool up = tx_rx_slot_info(slot, name, &version, &lq, &rssi);
        puts((slot == tx_rx_selected()) ? "  *" : "   "); puts(utoBCD_s(slot)); puts(": ");
        if (!up) { putsn("not connected"); continue; }
        if (name[0]) { version_to_str(s, version); puts(name); puts(", "); puts(s); } else { puts("setup pending"); }
        puts(", LQ "); puts(u8toBCD_s(lq)); puts(" %, RSSI "); puts(s8toBCD_s(rssi)); putsn(" dBm");
    }
}


void tTxCli::update_rx(void)
{
    if (!connected()) { putsn("err: receiver not connected"); return; }
    if (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF) { putsn("err: not without the downlink"); return; }
    putsn("  the app sends the receiver a firmware");
    rx_update.Start();
}


//-- how the link is

void tTxCli::stats_start(void)
{
    putsn("  starts streaming stats");
    putsn("  send any character to stop");
    print(&tTxCli::print_stats);
}


tTxCli::PRINT_ENUM tTxCli::print_stats(void)
{
    if (print_stopped()) { putsn("  streaming stats stopped"); return PRINT_DONE; }

    uint32_t tnow_ms = millis32();
    if (tnow_ms - tlast_ms < CLI_STATS_MS || com->tx_room() < CLI_STATS_ROOM) return PRINT_LATER;
    tlast_ms = tnow_ms;

    puts(u8toBCD_s(stats.GetLQ_serial())); putc('('); puts(u8toBCD_s(stats.valid_frames_received.GetLQ())); puts("),");
    puts(u8toBCD_s(stats.received_LQ_serial)); puts(", ");
    puts(s8toBCD_s(stats.last_rssi1)); putc('/'); puts(s8toBCD_s(stats.last_rssi2)); putc(','); puts(s8toBCD_s(stats.received_rssi)); puts(", ");
    puts(s8toBCD_s(stats.last_snr1)); putc('/'); puts(s8toBCD_s(stats.last_snr2)); puts("; ");
    puts(u16toBCD_s(stats.bytes_transmitted.GetBytesPerSec())); puts(", "); puts(u16toBCD_s(stats.bytes_received.GetBytesPerSec())); putc(';');
    if (Config.Region == REGION_EU) { // the Tx's frames the region held back: channel busy, time limits
        puts(" cca "); puts(u32toBCD_s(regulatory.cca_busy_cnt)); puts(", lim "); puts(u32toBCD_s(regulatory.blocked_cnt)); putc(';');
    }
    puts(" pwr "); puts(s8toBCD_s(rfpower.Current_dbm())); // now, below the setting with Dyn Power
    char s[PARAM_OPTION_LEN] = "-"; // the receiver's as its Rx Power has it, - when it does not tell
    if (stats.received_power_code) params.Option(s, PARAM_OF(Rx.Power), stats.received_power_code - 1);
    puts("; rxp "); puts(s);
    puts("; sch "); puts(utoBCD_s(Config.RadioScheme)); putc(';'); // what the pair runs
    if (Config.ModeAuto) { // the mode in use, and with RF Band 2 the band
        puts(" mode "); puts(u8toBCD_s(tx_mode_current())); putc(';');
        if (Config.Band2 < SETUP_FREQUENCY_BAND_NUM) { puts(" band "); puts(utoBCD_s(Config.FrequencyBand)); putc(';'); }
    }
    if (Config.Lanes) { // 2: a lane out of each radio, 1: one frame on both while a channel is poor
        puts(" lanes "); puts(utoBCD_s(tx_bond_lanes())); putc(';');
    }
    if (USE_ANTENNA1 && USE_ANTENNA2) { // valid frames on each antenna, a channel's health
        puts(" ant "); puts(u8toBCD_s(tx_antenna_lq(ANTENNA_1))); putc('/'); puts(u8toBCD_s(tx_antenna_lq(ANTENNA_2))); putc(';');
    }
    if (Config.RxCount > 1) { // slot:LQ/RSSI, * the selected one, - not connected
        puts(" mp");
        for (uint8_t slot = 0; slot < Config.RxCount; slot++) {
            char name[20 + 1];
            uint32_t version;
            uint8_t lq;
            int8_t rssi;
            bool up = tx_rx_slot_info(slot, name, &version, &lq, &rssi);
            putc(' '); puts(utoBCD_s(slot)); putc((slot == tx_rx_selected()) ? '*' : ':');
            if (up) { puts(u8toBCD_s(lq)); putc('/'); puts(s8toBCD_s(rssi)); } else { putc('-'); }
        }
        putc(';');
    }
    putsn("");
    return PRINT_LATER;
}


void tTxCli::timing(void)
{
    const tCycleTimes* const t = &cycle_times;
    puts("  cycle:            "); puts(utoBCD_s(Config.frame_rate_ms * 1000)); putsn(" us");
    puts("  frame made in:    "); puts(utoBCD_s(t->made_us)); puts(" us, goes after "); putsn(utoBCD_s(CYCLE_PREPARE_US));
    if (t->answers) {
        puts("  answer begins:    "); puts(utoBCD_s(t->turn_min_us)); puts(" to "); puts(utoBCD_s(t->turn_max_us)); putsn(" us after its end");
        puts("  answer read in:   "); puts(utoBCD_s(t->read_us)); putsn(" us");
        puts("  left after it:    "); puts(utoBCD_s(t->left_us)); putsn(" us, at least");
    } else {
        putsn("  no answer");
    }
    cycle_times.Clear();
}


tTxCli::PRINT_ENUM tTxCli::print_frequencies(void)
{
    // on one band both radios have the same list
    uint8_t num1 = fhss.Cnt(ANTENNA_1);
    if (index >= num1 + ((Config.IsDualBand) ? fhss.Cnt(ANTENNA_2) : 0)) return PRINT_DONE;

    uint8_t antenna = (index < num1) ? ANTENNA_1 : ANTENNA_2;
    uint8_t i = (index < num1) ? index : index - num1;
    if (!i) { puts((antenna == ANTENNA_1) ? "fhss1 (" : "fhss2 ("); puts(u8toBCD_s(fhss.Cnt(antenna))); putsn(")"); }
    puts(u8toBCD_s(i)); puts("  ch: "); puts(u8toBCD_s(fhss.Channel(antenna, i)));
    puts("  f: "); puts(utoBCD_s(fhss.KHz(antenna, i)));
    puts(" kHz  "); puts(u8toBCD_s(channel_watch.Quality(fhss.List(antenna), fhss.Channel(antenna, i))));
    putsn((channel_watch.Swapped(fhss.List(antenna), i)) ? " %, in place of a disturbed one" : " %");
    index++;
    return PRINT_MORE;
}


void tTxCli::scan_start(void)
{
    if (bind.IsInBind()) { putsn("err: binding"); return; }
    putsn("  scans the channels, the link stops meanwhile: -dBm by channel, for a minute");
    putsn("  send any character to stop");
    scan.Start();
    print(&tTxCli::print_scan);
}


// scan <the first channel's kHz>+<the step>: how loud it was on each one, in dBm without the minus
tTxCli::PRINT_ENUM tTxCli::print_scan(void)
{
    if (print_stopped()) scan.Stop();
    if (!scan.Running()) { putsn("  scan stopped, the link starts again"); return PRINT_DONE; }
    if (!scan.PassDone()) return PRINT_LATER;

    if (!index) { puts("scan "); puts(utoBCD_s(scan.KHz(0))); putc('+'); puts(utoBCD_s(scan.KHz(1) - scan.KHz(0))); putc(':'); }
    putc(' '); puts(utoBCD_s(-(int16_t)scan.Level_dbm(index)));
    if (++index < scan.Num()) return PRINT_MORE;
    putsn("");
    index = 0;
    scan.PassNext();
    return PRINT_LATER;
}


//-- what happened

tTxCli::PRINT_ENUM tTxCli::print_log(void)
{
    tEventCounts* const counts = event_log.Counts();
    if (index >= EVENT_COUNTS_LINES + counts->num) return PRINT_DONE;

    char s[EVENT_TEXT_LEN];
    if (index < EVENT_COUNTS_LINES) event_counts_text(s, index, counts); else event_text(s, event_log.Get(index - EVENT_COUNTS_LINES));
    putsn(s);
    index++;
    return PRINT_MORE;
}


void tTxCli::log_rx(void)
{
    if (!connected()) { putsn("err: receiver not connected"); return; }
    log_rx_get(0);
    print(&tTxCli::print_log_rx);
}


void tTxCli::log_rx_get(uint8_t page)
{
    rx_log_wanted = page;
    rx_log_here = false;
    tasks.Set(TASK_GET_RX_LOG);
    tlast_ms = millis32();
    index = 0;
}


// a page at a time, as the receiver sends them; the first has the counts
tTxCli::PRINT_ENUM tTxCli::print_log_rx(void)
{
    if (!rx_log_here) {
        if (millis32() - tlast_ms <= CLI_RX_LOG_TMO_MS) return PRINT_LATER;
        putsn("err: the receiver does not answer");
        return PRINT_DONE;
    }

    if (index < ((rx_log.page) ? rx_log.num : EVENT_COUNTS_LINES)) {
        char s[EVENT_TEXT_LEN];
        if (rx_log.page) event_text(s, &rx_log.event[index]); else event_counts_text(s, index, &rx_log.counts);
        putsn(s);
        index++;
        return PRINT_MORE;
    }
    if (rx_log.page && rx_log.num < EVENT_LOG_PAGE_NUM) return PRINT_DONE;
    log_rx_get(rx_log.page + 1);
    return PRINT_LATER;
}


void tTxCli::history(void)
{
    if (!HISTORY_THERE || !link_history.SectorNum()) { putsn("err: this radio keeps none"); return; }
    if (!link_history.Last()) { putsn("  no session yet"); return; }
    history_wanted = (!number_there) ? 0 : (number < UINT16_MAX) ? number : UINT16_MAX;
    history_sector = link_history.SectorOldest();
    history_sectors_left = link_history.SectorNum();
    history_rec = 0;
    history_lines = 0;
    history_sum.Start(0);
    print(&tTxCli::print_history);
}


void tTxCli::history_print_sum(void)
{
    if (!history_sum.session) return;
    char s[EVENT_TEXT_LEN + 30];
    history_sum.Text(s);
    puts(s);
    putsn((history_sum.session == link_history.Now()) ? ", now" : "");
}


// without a wanted one a line for each session; the wanted one's records as CSV, what happened in between behind a #
tTxCli::PRINT_ENUM tTxCli::print_history(void)
{
    if (print_stopped()) { putsn("  stopped"); return PRINT_DONE; }

    if (!history_sectors_left) {
        if (!history_wanted) {
            history_print_sum();
        } else if (!history_sum.session) {
            putsn("err: no such session");
        } else {
            puts("  end, "); puts(utoBCD_s(history_lines)); putsn(" lines");
        }
        return PRINT_DONE;
    }

    if (history_sector_read()) return PRINT_MORE;
    history_sector = link_history.SectorNext(history_sector);
    history_sectors_left--;
    history_rec = 0;
    return PRINT_MORE;
}


bool tTxCli::history_sector_read(void) // the next records of the sector; false: there are no more
{
    if (!history_rec) {
        tHistoryHead head;
        if (!link_history.Head(history_sector, &head) || (history_wanted && head.session != history_wanted)) return false;
        if (head.session != history_sum.session) { // it begins
            if (!history_wanted) {
                history_print_sum();
            } else {
                char s[32];
                version_to_str(s, head.version);
                puts("  session "); puts(utoBCD_s(head.session)); puts(", " DEVICE_NAME ", "); putsn(s);
                putsn(HISTORY_COLUMNS);
            }
            history_sum.Start(head.session);
            if (history_wanted) return true; // that was a lot for the port
        }
    }

    tHistoryRec r[16];
    uint8_t num = (history_wanted) ? 1 : sizeof(r) / sizeof(r[0]);
    if (!link_history.Read(history_sector, history_rec, r, num)) return false;
    for (uint8_t i = 0; i < num; i++) {
        if (r[i].what == HISTORY_REC_BLANK) return false;
        if (!history_rec_ok(&r[i])) continue;
        if (!history_wanted) {
            if (r[i].what == HISTORY_REC_SECOND) history_sum.Add(&r[i].second);
            continue;
        }
        char s[EVENT_TEXT_LEN];
        if (r[i].what == HISTORY_REC_SECOND) {
            history_second_text(s, &r[i].second);
        } else if (r[i].what == HISTORY_REC_EVENT) {
            event_text(s, &r[i].event);
            s[0] = '#';
        } else {
            continue;
        }
        putsn(s);
        history_lines++;
    }
    history_rec += num;
    return (history_rec < HISTORY_REC_NUM);
}


//-- wireless module

#ifdef USE_ESP_WIFI_BRIDGE_CONFIGURE
void tTxCli::esp_name(void)
{
    puts("  "); putsn((txinfo.Wireless()[0]) ? txinfo.Wireless() : "unknown (restart tx module)");
}


void tTxCli::esp_password(void)
{
    uint8_t n = strlen(text);
    if (n && (n < 8 || n > 24)) { putsn("err: invalid string (min 8 chars, max 24 chars, or empty to clear)"); return; }
    puts("  esp pswd: "); putsn((n) ? text : "empty value -> clears pswd");
    tasks.SetStr(TASK_ESPBRIDGE_SET_PASSWORD, text);
}


void tTxCli::esp_network(void)
{
    if (strlen(text) > 24) { putsn("err: invalid string (max 24 chars, or empty to clear)"); return; }
    puts("  esp netssid: "); putsn((*text) ? text : "empty value -> clears ssid");
    tasks.SetStr(TASK_ESPBRIDGE_SET_NETWORK_SSID, text);
}
#endif


#ifdef USE_HC04_MODULE
void tTxCli::hc04_pin(void)
{
    if (number < 1000 || number > 9999) { putsn("err: invalid pin number"); return; }
    puts("  hc04 pin: "); putsn(utoBCD_s(number));
    tasks.Set(TASK_HC04BRIDGE_SETPIN, number);
}
#endif


#ifdef USE_SERIAL_ESCAPE
//-------------------------------------------------------
// The serial port shared with the data, and SiK's AT commands, see sik_at.h
//-------------------------------------------------------

void tTxCli::escape_exit(void)
{
    putsn("  back to data");
    serial_escape.ExitCommand();
}


uint16_t sik_mode_rate(uint8_t mode) // bytes a second each way, auto as its base
{
    const tMode* m = &mode_table[(mode < MODE_AUTO) ? mode : MODE_LONG];
    return FRAME_BYTES_S(m->half, m->period_ms);
}


uint32_t sik_freq_khz(bool highest)
{
    uint32_t khz = fhss.KHz(ANTENNA_1, 0);
    for (uint8_t i = 1; i < fhss.Cnt(ANTENNA_1); i++) {
        uint32_t f = fhss.KHz(ANTENNA_1, i);
        if ((highest) ? f > khz : f < khz) khz = f;
    }
    return khz;
}


// false: the receiver is needed but not there, SiK then stays silent
bool tTxCli::sik_get(uint8_t n, bool remote, uint32_t* const v)
{
    const tCommonSetup* const common = &Setup.Common[Config.ConfigId];
    if ((remote || n == SIK_S_MAVLINK) && !connected_and_rx_setup_available()) return false;

    switch (n) {
    case SIK_S_FORMAT: *v = 26; break;
    case SIK_S_SERIAL_SPEED: *v = ((remote) ? baudrate_of(Setup.Rx.SerialBaudrate) : Serials.baud) / 1000; break;
    case SIK_S_AIR_SPEED: *v = sik_air_speed_from_rate(sik_mode_rate(common->Mode)); break;
    case SIK_S_NETID: *v = sik_netid_from_bindphrase(common->BindPhrase); break;
    case SIK_S_TXPOWER: *v = (remote) ? SetupMetaData.rx_actual_power_dbm : rfpower_list[Setup.Tx[Config.ConfigId].Power].dbm; break;
    case SIK_S_MAVLINK: *v = Setup.Rx.SerialLinkMode; break;
    case SIK_S_MIN_FREQ: *v = sik_freq_khz(false); break;
    case SIK_S_MAX_FREQ: *v = sik_freq_khz(true); break;
    case SIK_S_NUM_CHANNELS: *v = fhss.Cnt(ANTENNA_1); break;
    case SIK_S_DUTY_CYCLE: *v = (Config.Region == REGION_EU && Config.Mode == MODE_XLONG_EU) ? 10 : 100; break;
    case SIK_S_LBT_RSSI: *v = (Config.Region == REGION_EU || (Config.Region == REGION_CUSTOM && Config.CustomLbt)); break;
    case SIK_S_MAX_WINDOW: *v = Config.frame_rate_ms; break;
    default: *v = 0; // ECC, OPPRESEND, MANCHESTER, RTSCTS
    }
    return true;
}


bool tTxCli::sik_set(uint8_t n, bool remote, uint32_t v) // false: ERROR
{
    uint32_t now;
    if (!sik_get(n, remote, &now)) return false;
    if (v == now) return true; // SiK programs write back all registers

    uint8_t idx;
    PARAM_SET_ENUM res = PARAM_REFUSED; // the others are fixed
    switch (n) {
    case SIK_S_SERIAL_SPEED: {
        int8_t baud = sik_serial_speed_to_idx(v);
        if (baud < 0) return false;
        idx = (remote) ? PARAM_OF(Rx.SerialBaudrate) : PARAM_OF(Tx[0].SerialBaudrate);
        res = params.Set(idx, baud);
        break; }
    case SIK_S_AIR_SPEED: {
        uint16_t rates[MODE_AUTO]; // a rate, never auto
        for (uint8_t m = 0; m < MODE_AUTO; m++) rates[m] = sik_mode_rate(m);
        int8_t mode = sik_pick_rate(v, rates, MODE_AUTO, SetupMetaData.Mode_allowed_mask);
        if (mode < 0) return false;
        idx = PARAM_OF(Common[0].Mode);
        res = params.Set(idx, mode); // it can be the one in use
        break; }
    case SIK_S_NETID: {
        if (v >= SIK_NETID_NUM) return false;
        char phrase[6 + 1];
        sik_bindphrase_from_netid(phrase, v);
        idx = PARAM_OF(Common[0].BindPhrase);
        res = params.SetText(idx, phrase);
        break; }
    case SIK_S_TXPOWER: {
        if (remote) return false; // it has its own setting, in mW
        uint8_t power = 0;
        for (uint8_t i = 0; i < RFPOWER_LIST_NUM; i++) if (rfpower_list[i].dbm <= (int32_t)v) power = i;
        idx = PARAM_OF(Tx[0].Power);
        res = params.Set(idx, power);
        break; }
    case SIK_S_MAVLINK:
        idx = PARAM_OF(Rx.SerialLinkMode);
        res = (v < 16) ? params.Set(idx, v) : PARAM_REFUSED;
        break;
    default:
        return false;
    }
    if (res == PARAM_CHANGED && !params.IsTx(idx)) tasks.Set(TASK_RX_PARAM_SET);
    return (res != PARAM_REFUSED);
}


void tTxCli::sik_at(const tSikAtCmd* const c)
{
    uint32_t v;

    if (c->remote && !connected_and_rx_setup_available()) return; // SiK without a link stays silent too

    switch (c->cmd) {
    case SIK_AT_OK: putsn("OK"); break;
    case SIK_AT_EXIT: serial_escape.ExitCommand(); break;
    case SIK_AT_WRITE: sik_store_pending = true; putsn("OK"); break; // stored at ATZ, both ends at once
    case SIK_AT_RESET:
        if (c->remote) break; // the receiver restarts with the Tx's store
        if (sik_store_pending) tasks.Set(TASK_PARAM_STORE); else serial_escape.ExitCommand(); // the store restarts, back in data mode
        sik_store_pending = false;
        break;
    case SIK_AT_INFO: sik_info(c->n, c->remote); break;
    case SIK_AT_GET: putsn((sik_get(c->n, c->remote, &v)) ? utoBCD_s(v) : "ERROR"); break;
    case SIK_AT_SET: putsn((sik_set(c->n, c->remote, c->value)) ? "OK" : "ERROR"); break;
    default: putsn("ERROR");
    }
}


void tTxCli::sik_info(uint8_t n, bool remote)
{
    switch (n) {
    case 0: puts("SiK 2.2 on TetherLRS "); putsn((remote) ? SetupMetaData.rx_device_name : DEVICE_NAME); break;
    case 1: putsn("TetherLRS " VERSIONONLYSTR); break;
    case 2: putsn("0"); break; // no SiK board id
    case 3: // SiK's board frequency codes
        switch (Config.FrequencyBand) {
        case SETUP_FREQUENCY_BAND_868_MHZ: putsn("134"); break; // 0x86
        case SETUP_FREQUENCY_BAND_915_MHZ_FCC: putsn("145"); break; // 0x91
        case SETUP_FREQUENCY_BAND_433_MHZ: putsn("67"); break; // 0x43
        default: putsn("240"); // 0xF0, none
        }
        break;
    case 4: putsn("0"); break;
    case 5:
        for (uint8_t i = 0; i < SIK_S_NUM; i++) {
            uint32_t v;
            if (!sik_get(i, remote, &v)) continue;
            putc('S'); puts(utoBCD_s(i)); putc(':'); puts(sik_s_names[i]); putc('='); putsn(utoBCD_s(v));
        }
        break;
    default: putsn("ERROR");
    }
}
#endif // USE_SERIAL_ESCAPE


#endif // TX_CLI_H
