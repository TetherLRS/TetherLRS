//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// CLI Interface Header
//********************************************************
#ifndef TX_CLI_H
#define TX_CLI_H
#pragma once


#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include "../common/hal/hal.h"
#include "tasks.h"
#include "setup_tx.h"
#include "../common/tlrs_key.h"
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
extern tSetup Setup;
extern tGlobalConfig Config;
extern tSetupMetaData SetupMetaData;
extern tSerialPorts Serials;
extern tStats stats;
extern tTxInfo txinfo;
extern tTxTasks tasks;
extern tTxScan scan;

#include "tx_update.h"


//-------------------------------------------------------
// param helper routines
//-------------------------------------------------------

typedef enum {
    PARAM_FORMAT_DEFAULT = 0,
    PARAM_FORMAT_CLI,
    PARAM_FORMAT_DISPLAY,
} PARAM_FORMAT_ENUM;


// helper, extracts value as string from optstr for parameters of type LIST
// "Fast,Medium,Long" etc
bool _param_get_listval_fromoptstr(char* const s, uint8_t param_idx, uint8_t value, uint8_t format)
{
int8_t seps[24];
uint8_t nr, n;

    const char* optstr = SetupParameter[param_idx].optstr;

    if (format == PARAM_FORMAT_CLI) {
         if (SetupParameter[param_idx].ptr == &(Setup.Common[0].FrequencyBand)) { // RF Band
             optstr = SETUP_OPT_RF_BAND_CLI;
         }
         if ((SetupParameter[param_idx].ptr == &(Setup.Tx[0].Diversity)) ||
             (SetupParameter[param_idx].ptr == &(Setup.Rx.Diversity))) {
             optstr = SETUP_OPT_DIVERSITY_CLI;
         }
    } else
    if (format == PARAM_FORMAT_DISPLAY) {
        if (SetupParameter[param_idx].ptr == &(Setup.Common[0].FrequencyBand)) { // RF Band
            optstr = SETUP_OPT_RF_BAND_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Common[0].Mode)) { // Mode
            optstr = SETUP_OPT_MODE_DISP;
        }
        if ((SetupParameter[param_idx].ptr == &(Setup.Tx[0].Diversity)) ||
            (SetupParameter[param_idx].ptr == &(Setup.Rx.Diversity))) {
            optstr = SETUP_OPT_DIVERSITY_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Tx[0].SerialPort)) {
            optstr = SETUP_OPT_TX_SER_PORT_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Tx[0].SerialPort2)) {
            optstr = SETUP_OPT_TX_SER_PORT2_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Rx.SerialLinkMode)) {
            optstr = SETUP_OPT_SERIAL_LINK_MODE_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Common[0].RadioScheme)) {
            optstr = SETUP_OPT_RADIO_SCHEME_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Rx.SerialOut2)) {
            optstr = SETUP_OPT_RX_SER_OUT2_DISP;
        }
        if (SetupParameter[param_idx].ptr == &(Setup.Rx.Test)) {
            optstr = SETUP_OPT_RX_TEST_DISP;
        }
    }

    seps[0] = -1;
    nr = 1;
    for (n = 0; n < strlen(optstr); n++) {
        if (optstr[n] == ',') { seps[nr] = n; nr++; }
    }
    seps[nr] = n;

    // we have now: -1, 5, 11, 17, and nr = 3

    if (value >= nr) { s[0] = '\0'; return false; }

    n = 0;
    for (uint8_t i = seps[value] + 1; i < seps[value + 1]; i++) s[n++] = optstr[i];
    s[n] = '\0';

    return true;
}


// helper, returns allowed mask for LIST
uint16_t param_get_allowed_mask(uint8_t param_idx)
{
    uint16_t* ptr = SetupParameter[param_idx].allowed_mask_ptr;
    uint16_t mask = (ptr) ? *ptr : UINT16_MAX;

    // TetherLRS: with a receiver connected, only the bands and modes it can take as well; anything else would be
    // sent to it, refused, and the link lost until a bind. Without a receiver the Tx cannot know which one comes
    if (SetupMetaData.rx_available) {
        if (ptr == &SetupMetaData.FrequencyBand_allowed_mask && SetupMetaData.rx_FrequencyBand_allowed_mask) {
            mask &= SetupMetaData.rx_FrequencyBand_allowed_mask;
        }
        if (ptr == &SetupMetaData.Mode_allowed_mask && SetupMetaData.rx_Mode_allowed_mask) {
            mask &= SetupMetaData.rx_Mode_allowed_mask;
        }
        if (ptr == &SetupMetaData.Band2_allowed_mask && SetupMetaData.rx_FrequencyBand_allowed_mask) {
            mask &= (SetupMetaData.rx_FrequencyBand_allowed_mask << 1) | 0x01; // option b+1 is band b
        }
    }
    // Mode = auto takes one receiver, since its changes restart the link
    void* value_ptr = SetupParameter[param_idx].ptr;
    if (value_ptr == &Setup.Common[0].Mode && Setup.Common[Config.ConfigId].RxCount > 0) mask &= ~(1 << MODE_AUTO);
    return mask;
}


// helper, determines number of options in optstr (= maximal number of options)
uint8_t param_get_opt_num(uint8_t param_idx)
{
    const char* optstr = SetupParameter[param_idx].optstr;

    uint8_t num = 0;
    for (uint8_t n = 0; n < strlen(optstr); n++) {
        if (optstr[n] == ',') num++;
    }
    return num + 1;
}


// helper, determines number of allowed options in optstr
uint8_t param_get_allowed_opt_num(uint8_t param_idx)
{
    if (SetupParameter[param_idx].type != SETUP_PARAM_TYPE_LIST) return UINT8_MAX;

    uint32_t allowed_mask = param_get_allowed_mask(param_idx);

    uint8_t num = 0;
    for (uint8_t i = 0; i < param_get_opt_num(param_idx); i++) {
        if (allowed_mask & (1 << i)) num++;
    }
    return num;
}


// helper, finds index from name
bool param_get_idx_fromname(uint8_t* const param_idx, char* const name)
{
char s[64];

    for (uint8_t idx = 0; idx < SETUP_PARAMETER_NUM; idx++) {
        uint8_t n = 0;
        for (uint8_t i = 0; i < strlen(SetupParameter[idx].name); i++) {
            s[n] = toupper(SetupParameter[idx].name[i]);
            if (s[n] == ' ') s[n] = '_';
            n++;
        }
        s[n] = '\0';

        if (strcmp(s, name) == 0) { *param_idx = idx; return true; }
    }

    *param_idx = 0;
    return false;
}


// helper, gets parameter value as formatted string, different formats can be specified
bool param_get_val_formattedstr(char* const s, uint8_t param_idx, uint8_t format = PARAM_FORMAT_DEFAULT)
{
    switch (SetupParameter[param_idx].type) {
    case SETUP_PARAM_TYPE_INT8:{
        int8_t i8 = *(int8_t*)(SetupParameterPtr(param_idx));
        stoBCDstr(i8, s);
        if (SetupParameter[param_idx].unit[0] != '\0') {
            strcat(s, " ");
            strcat(s, SetupParameter[param_idx].unit);
        }
        return true;
        }break;
    case SETUP_PARAM_TYPE_LIST:{
        uint8_t u8 = *(uint8_t*)(SetupParameterPtr(param_idx));
        return _param_get_listval_fromoptstr(s, param_idx, u8, format);
        }break;
    case SETUP_PARAM_TYPE_STR6:
        strstrbufcpy(s, (char*)SetupParameterPtr(param_idx), 6);
        return true;
    }
    s[0] = '\0';
    return false;
}


// helper, sets parameter value for integer-valued parameters
bool param_set_val_fromint(bool* const rx_param_changed, int32_t value, uint8_t param_idx)
{
    *rx_param_changed = false;

    switch (SetupParameter[param_idx].type) {
    case SETUP_PARAM_TYPE_INT8:{
        // check
        int32_t i8 = SetupParameter[param_idx].min.INT8_value;
        if (value < i8) return false;
        i8 = SetupParameter[param_idx].max.INT8_value;
        if (value > i8) return false;
        // set
        tParamValue vv;
        vv.i8 = value;
        *rx_param_changed = setup_set_param(param_idx, vv);
        return true;
        }break;
    case SETUP_PARAM_TYPE_LIST:{
        // check
        if (value < 0) return false;
        if (value >= param_get_opt_num(param_idx)) return false;
        if ((param_get_allowed_mask(param_idx) & (1 << value)) == 0) return false;
        // set
        tParamValue vv;
        vv.u8 = value;
        *rx_param_changed = setup_set_param(param_idx, vv);
        return true;
        }break;
    case SETUP_PARAM_TYPE_STR6:
        // not an integer-valued parameter, so return false
        break;
    }

    return false;
}


// helper, sets parameter value from an input string
bool param_set_str6val(bool* const rx_param_changed, char* const svalue, uint8_t param_idx)
{
    *rx_param_changed = false;

    switch (SetupParameter[param_idx].type) {
    case SETUP_PARAM_TYPE_INT8:
    case SETUP_PARAM_TYPE_LIST:
        // not a str6-valued parameter, so return false
        break;
    case SETUP_PARAM_TYPE_STR6:
        // check
        if (strlen(svalue) != 6) return false;
        for (uint8_t i = 0; i < 6; i++) {
            if (!is_valid_bindphrase_char(svalue[i])) return false;
        }
        // set
        *rx_param_changed = setup_set_param_str6(param_idx, svalue);
        return true;
        break;
    }

    return false;
}


// helper, the option of a list with that name; -1 when there is none
int8_t param_get_opt_fromname(const char* const name, uint8_t param_idx)
{
char s[32];

    if (SetupParameter[param_idx].type != SETUP_PARAM_TYPE_LIST) return -1;
    for (uint8_t i = 0; _param_get_listval_fromoptstr(s, param_idx, i, PARAM_FORMAT_CLI); i++) {
        if (optstr_is(s, name)) return i;
    }
    return -1;
}


// helper, sets parameter value from an input string
bool param_set_val_fromstr(bool* const rx_param_changed, char* const svalue, uint8_t param_idx)
{
    *rx_param_changed = false;

    switch (SetupParameter[param_idx].type) {
    case SETUP_PARAM_TYPE_INT8:
    case SETUP_PARAM_TYPE_LIST:{
        int32_t value = param_get_opt_fromname(svalue, param_idx); // first, as Rx Count's 3 is a name and not option 3
        if (value < 0) {
            if (!isdigit(svalue[0]) && svalue[0] != '-') return false; // a word that is no option must not become option 0
            value = atoi(svalue);
        }
        return param_set_val_fromint(rx_param_changed, value, param_idx);
        }break;
    case SETUP_PARAM_TYPE_STR6:
        return param_set_str6val(rx_param_changed, svalue, param_idx);
    }

    return false;
}


bool except_str_from_bindphrase(char* const ext, char* const bind_phrase, uint8_t frequency_band)
{
    if (frequency_band != SETUP_FREQUENCY_BAND_2P4_GHZ) return false;

    switch (except_from_bindphrase(bind_phrase)) {
        case 0: strcpy(ext, " /--"); return true;
        case 1: strcpy(ext, " /e1"); return true;
        case 2: strcpy(ext, " /e6"); return true;
        case 3: strcpy(ext, " /e11"); return true;
        case 4: strcpy(ext, " /e13"); return true;
    }

    return false; // should not happen
}


//-------------------------------------------------------
// CLI class
//-------------------------------------------------------

#define CLI_LINEND  "\r\n"
#define CLI_BUF_SIZE  128


#ifdef DEVICE_HAS_COM_ON_USB
  #if USB_TXBUFSIZE >= 2048
    #define CLI_PRINT_CHUNKS_CNT_MAX  200
  #else // we assume 512
    #define CLI_PRINT_CHUNKS_CNT_MAX  8
  #endif
#elif UARTC_TXBUFSIZE >= 2048
  #define CLI_PRINT_CHUNKS_CNT_MAX  200
#elif UARTC_TXBUFSIZE >= 512
  #define CLI_PRINT_CHUNKS_CNT_MAX  8
#elif UARTC_TXBUFSIZE >= 256
  #define CLI_PRINT_CHUNKS_CNT_MAX  4
#else // esp tx: TXBUFSIZE = 0, which corresponds to 128 fifo
  #define CLI_PRINT_CHUNKS_CNT_MAX  2 // only 2 chunks fit into 128 fifo
#endif


class tTxCli
{
  public:
    void Init(void);
    void ModeChanged(void); // the frame rate too: as many lines per cycle as fit
    void Do(void);

  private:
    void addc(uint8_t c);
    void clear(void);
    void print_help_do(void); // printed in chunks
    void print_param(uint8_t idx);
    void print_param_list_do(void); // printed in chunks
    void print_param_opt_list(uint8_t idx);
    void print_device_version(void);
    void print_frequencies_do(void); // printed in chunks
    void print_log_do(void); // printed in chunks
    void get_rx_log(uint8_t page);
    void print_rx_log_do(void); // a page at a time, as the receiver sends them
    void print_scan_do(void); // a line per pass, until a character comes or the scan ends
    void print_history(uint16_t session);
    void print_timing(void);
    void print_history_do(void); // as much as there is time and room for, until a character comes
    void print_history_sum(void);
    void stream(void);

    bool is_cmd(const char* const cmd);
    bool is_cmd_param_set(char* const name, char* const svalue);
    bool is_cmd_set_value(const char* const cmd, int32_t* const value);
    bool is_cmd_set_str(const char* const cmd, char* const str);
    bool cmd_linkkey(void);
    void print_linkkey_use(void);
    bool cmd_customplan(void);
    void print_customplan(tCommonSetup* const c);
    void print_rx_list(void);

    void putc(char c) { com->putc(c); }
    void putnum(uint8_t n) { if (n >= 10) putc('0' + n / 10); putc('0' + n % 10); } // of an option
    void puts(const char* s) { com->puts(s); }
    void putsn(const char* s) { com->puts(s); com->puts(CLI_LINEND); }

    void print_layout_version_warning(void);
    void print_config_id(void);

    tSerialBase* com;

    bool initialized;

    char buf[CLI_BUF_SIZE];
    uint8_t pos;
    uint32_t tlast_ms;

    // variables needed for print state machine to print in junks
    typedef enum {
        CLI_STATE_NORMAL = 0,
        CLI_STATE_STATS,
        CLI_STATE_PRINT_HELP,
        CLI_STATE_PRINT_PARAM_LIST,
        CLI_STATE_PRINT_LISTFREQS,
        CLI_STATE_PRINT_LOG,
        CLI_STATE_PRINT_RX_LOG,
        CLI_STATE_PRINT_SCAN,
        CLI_STATE_PRINT_HISTORY,
        CLI_STATE_UPDATE_RX,
    } CLI_STATE_ENUM;

    void print_it(uint8_t _state) { state = _state; print_index = 0; }
    void print_it_reset(void) { state = CLI_STATE_NORMAL; }

    uint8_t state;
    uint8_t print_chunks_max;
    uint8_t print_index;

    typedef enum {
        PL_ALL = 0,
        PL_C,
        PL_TX,
        PL_RX,
    } CLI_PL_ENUM;
    uint8_t print_pl_flag;

    uint16_t history_wanted; // 0: all, a line each
    uint16_t history_sector;
    uint16_t history_sectors_left;
    uint16_t history_rec; // in the sector
    uint32_t history_lines;
    tHistorySum history_sum;

#ifdef USE_SERIAL_ESCAPE
    void sik_at(tSikAtCmd* const c);
    bool sik_get(uint8_t n, bool remote, uint32_t* const v);
    bool sik_set(uint8_t n, bool remote, uint32_t v);
    bool sik_store_pending; // AT&W, stored at ATZ
#endif
};


void tTxCli::Init(void)
{
    com = Serials.com;

    initialized = (com != nullptr) ? true : false;
    rx_update.Init(com);

    pos = 0;
    buf[pos] = '\0';
    tlast_ms = 0;

    state = CLI_STATE_NORMAL;
#ifdef USE_SERIAL_ESCAPE
    sik_store_pending = false;
#endif

    ModeChanged();

    print_index = 0;
    print_pl_flag = 0;
}


void tTxCli::ModeChanged(void)
{
    // 9 ms, 20 ms, 32 ms, 53 ms
    if (Config.frame_rate_ms < 19) {
        print_chunks_max = 1;
    } else if (Config.frame_rate_ms < 30) {
        print_chunks_max = 3;
    } else if (Config.frame_rate_ms < 50) {
        print_chunks_max = 5;
    } else {
        print_chunks_max = 8;
    }
    if (print_chunks_max > CLI_PRINT_CHUNKS_CNT_MAX) print_chunks_max = CLI_PRINT_CHUNKS_CNT_MAX;
}


void tTxCli::addc(uint8_t c)
{
    if (pos > (CLI_BUF_SIZE-24)) return; // not full buffer size, play it safe

    buf[pos] = c;
    pos++;
    buf[pos] = '\0';
}


void tTxCli::clear(void)
{
    pos = 0;
    buf[pos] = '\0';
}


// cmd;
bool tTxCli::is_cmd(const char* const cmd)
{
    return (strcmp(buf, cmd) == 0) ? true : false;
}


// name = value or p name
bool tTxCli::is_cmd_set_value(const char* const cmd, int32_t* const value)
{
char s[64];
uint8_t n;

    uint8_t cmd_len = strlen(cmd);
    uint8_t buf_len = strlen(buf);
    if (buf_len < cmd_len + 2) return false;
    if (strncmp(buf, cmd, cmd_len) != 0) return false;

    // cleanify: extract '=number'
    n = 0;
    for (uint8_t i = cmd_len; i < buf_len; i++) {
        if (buf[i] != ' ') s[n++] = buf[i];
    }
    s[n] = '\0';

    if (n < 1) return false;
    if (s[0] != '=') return false;

    // cleanify: extract 'number'
    s[0] = '0'; // trick to make it easy
    for (uint8_t i = 0; i < strlen(s); i++) if (!isdigit(s[i])) return false;

    *value = atoi(s);

    return true;
}


// name = str value
bool tTxCli::is_cmd_set_str(const char* const cmd, char* const str)
{
char s[64];
uint8_t n;

    uint8_t cmd_len = strlen(cmd);
    uint8_t buf_len = strlen(buf);
    if (buf_len < cmd_len + 2) return false;
    if (strncmp(buf, cmd, cmd_len) != 0) return false;

    // cleanify: extract '=string' // ATTENTION: it removes all blanks!
    n = 0;
    for (uint8_t i = cmd_len; i < buf_len; i++) {
        if (buf[i] != ' ') s[n++] = buf[i];
    }
    s[n] = '\0';

    if (n < 1) return false;
    if (s[0] != '=') return false;

    strcpy(str, &s[1]); // remove the '='

    return true;
}


// linkkey, linkkey = <64 hex digits>, linkkey = none: the key stays on this radio, pstore keeps it
bool tTxCli::cmd_linkkey(void)
{
    if (strncmp(buf, "linkkey", 7) != 0) return false;
    const char* s = buf + 7;
    while (*s == ' ') s++;
    if (*s == '\0') {
        putsn(tlrs_key_is_set(Setup.LinkKey) ? "  link key: set" : "  link key: not set");
        print_linkkey_use();
        return true;
    }
    if (*s != '=') return false;
    s++;
    while (*s == ' ') s++;
    if (!tlrs_key_from_text(s, Setup.LinkKey)) { putsn("err: 64 hex digits, or none"); return true; }
    putsn(tlrs_key_is_set(Setup.LinkKey) ? "  link key: set, pstore keeps it, the receiver needs the same" : "  link key: cleared, pstore keeps it");
    print_linkkey_use();
    return true;
}


// the key is the encryption's: without that a link comes up whatever the other radio's key
void tTxCli::print_linkkey_use(void)
{
    if (!tlrs_key_is_set(Setup.LinkKey) || Setup.Common[Config.ConfigId].Privacy != PRIVACY_NONE) return;
    putsn((SetupMetaData.Privacy_allowed_mask) ? "  warn: not used while Privacy is off" : "  warn: not used, this radio cannot encrypt");
}


// the edges of a band, for a custom plan to stay inside
void band_range_khz(uint8_t setup_band, uint32_t* const fmin, uint32_t* const fmax)
{
    switch (setup_band) {
    case SETUP_FREQUENCY_BAND_2P4_GHZ: *fmin = 2400000; *fmax = 2483500; break;
    case SETUP_FREQUENCY_BAND_915_MHZ_FCC: *fmin = 902000; *fmax = 928000; break;
    case SETUP_FREQUENCY_BAND_868_MHZ: *fmin = 863000; *fmax = 870000; break;
    case SETUP_FREQUENCY_BAND_866_MHZ_IN: *fmin = 865000; *fmax = 867000; break;
    case SETUP_FREQUENCY_BAND_433_MHZ: *fmin = 433050; *fmax = 434790; break;
    case SETUP_FREQUENCY_BAND_70_CM_HAM: *fmin = 430000; *fmax = 440000; break;
    default: *fmin = 0; *fmax = 0; // a dual band pair has no custom plan
    }
}


void tTxCli::print_customplan(tCommonSetup* const c)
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
    puts("  "); puts(utoBCD_s(n)); puts(" channel(s) of "); puts(utoBCD_s(bw)); puts(" kHz at ");
    char s[16];
    _param_get_listval_fromoptstr(s, PARAM_INDEX_MODE, mode, PARAM_FORMAT_CLI);
    putsn(s);
    if (bw > c->CustomSpanKHz) putsn("  warn: no speed of this radio is as narrow as the plan");
#ifndef USE_REGION_EU
    if (c->CustomLbt) putsn("  warn: this radio cannot listen before talk, it sends anyway");
#endif
}


// customplan, customplan = <centre kHz>/<span kHz>/<lbt 0 or 1>/<max dBm>: the plan Region = custom runs, pstore keeps it
bool tTxCli::cmd_customplan(void)
{
    if (strncmp(buf, "customplan", 10) != 0) return false;
    tCommonSetup* c = &Setup.Common[Config.ConfigId];
    const char* s = buf + 10;
    while (*s == ' ') s++;
    if (*s == '\0') { print_customplan(c); return true; }
    if (*s != '=') return false;
    s++;
    uint32_t v[4];
    uint8_t n = 0;
    while (n < 4) {
        while (*s == ' ') s++;
        if (!isdigit((uint8_t)*s)) break;
        v[n] = 0;
        while (isdigit((uint8_t)*s) && v[n] < 10000000) { v[n] = v[n] * 10 + (*s - '0'); s++; }
        n++;
        while (*s == ' ') s++;
        if (*s != '/') break; // the CLI ends a line at a comma
        s++;
    }
    if (n != 4 || *s != '\0') { putsn("err: customplan = <centre kHz>/<span kHz>/<lbt 0 or 1>/<max dBm>"); return true; }
    uint32_t fmin, fmax;
    band_range_khz(c->FrequencyBand, &fmin, &fmax);
    if (fmax == 0) { putsn("err: a dual band pair has no custom plan"); return true; }
    if (v[0] < fmin || v[0] > fmax) { puts("err: the centre is outside the band, "); puts(utoBCD_s(fmin)); puts(" to "); puts(utoBCD_s(fmax)); putsn(" kHz"); return true; }
    if (v[1] < 25 || v[1] > fmax - fmin) { putsn("err: the span is 25 kHz up to the band's width"); return true; }
    if (v[2] > 1) { putsn("err: lbt is 0 or 1"); return true; }
    if (v[3] > 33) { putsn("err: the power cap is 0 to 33 dBm"); return true; }
    c->CustomFreqKHz = v[0];
    c->CustomSpanKHz = v[1];
    c->CustomLbt = v[2];
    c->CustomPowerMaxDbm = v[3];
    print_customplan(c);
    putsn("  pstore keeps it, Region = custom runs it");
    return true;
}


void tTxCli::print_layout_version_warning(void)
{
    if (!connected_and_rx_setup_available()) return;
    if (SetupMetaData.rx_setup_layout < SETUPLAYOUT) {
        putsn("!! Rx param version smaller than Tx param version. !!");
        putsn("!! Please upgrade receiver.                        !!");
    } else
    if (SETUPLAYOUT < SetupMetaData.rx_setup_layout) {
        putsn("!! Tx param version smaller than Rx param version. !!");
        putsn("!! Please upgrade Tx module.                       !!");
    }
}


void tTxCli::print_config_id(void)
{
    print_layout_version_warning();

    puts("ConfigId:");
    putc('0' + Config.ConfigId);
    putsn("");
}


// p name = value or p name
bool tTxCli::is_cmd_param_set(char* const name, char* const svalue)
{
char s[64];
uint8_t sep, n;

    if (buf[0] != 'p') return false;
    if (buf[1] != ' ') return false;
    if (!isalpha(buf[2])) return false;

    // cleanify: remove p, remove blanks, find '='
    n = 0;
    sep = 0;
    for (uint8_t i = 2; i < strlen(buf); i++) {
        if (buf[i] == '=') sep = n;
        if (buf[i] != ' ') s[n++] = buf[i];
    }
    s[n] = '\0';

   if (sep == 0) {
       n = 0;
       for (uint8_t i = 0; i < strlen(s); i++) name[n++] = toupper(s[i]);
       name[n] = '\0';
       strcpy(svalue, "?");
   } else {
       n = 0;
       for (uint8_t i = 0; i < sep; i++) name[n++] = toupper(s[i]);
       name[n] = '\0';
       n = 0;
       for (uint8_t i = sep + 1; i < strlen(s); i++) svalue[n++] = s[i]; // we must not modify it, e.g. bind phrase
       svalue[n] = '\0';
   }

   return true;
}


void tTxCli::print_param_opt_list(uint8_t idx)
{
char s[32];

    switch (SetupParameter[idx].type) {
    case SETUP_PARAM_TYPE_INT8:{
        int8_t i8 = SetupParameter[idx].min.INT8_value;
        puts("  min: ");
        stoBCDstr(i8, s); putsn(s);
        i8 = SetupParameter[idx].max.INT8_value;
        puts("  max: ");
        stoBCDstr(i8, s); putsn(s);
        }break;
    case SETUP_PARAM_TYPE_LIST:{
        uint16_t i = 0;
        uint16_t allowed_mask = param_get_allowed_mask(idx);
        while (_param_get_listval_fromoptstr(s, idx, i, PARAM_FORMAT_CLI)) {
            if (allowed_mask & (1 << i)) {
                puts("  "); putnum(i); puts(" = "); putsn(s);
            }
            i++;
        }
        }break;
    case SETUP_PARAM_TYPE_STR6:
        putsn("  [a-z0-9#-._]");
        break;
    }
}


void tTxCli::print_param(uint8_t idx)
{
    uint8_t allowed_num = param_get_allowed_opt_num(idx);

    puts("  ");
    puts(SetupParameter[idx].name);
    puts(" = ");
    if (allowed_num == 0) {
        putsn("- (unavailable)"); // this parameter is not available on this device
        return;
    }
    char s[32];
    param_get_val_formattedstr(s, idx, PARAM_FORMAT_CLI);
    puts(s);
    switch (SetupParameter[idx].type) {
    case SETUP_PARAM_TYPE_INT8:
        break;
    case SETUP_PARAM_TYPE_LIST: {
        uint8_t u8 = *(uint8_t*)(SetupParameterPtr(idx));
        puts(" ["); putnum(u8); puts("]");
        if (allowed_num == 1) puts("(unchangeable)"); // unmodifiable unalterable immutable unchangeable
        }break;
    case SETUP_PARAM_TYPE_STR6: {
        char except_str[8];
        if (except_str_from_bindphrase(except_str, s, Config.FrequencyBand)) puts(except_str);
        }break;
    }
    putsn("");
}


// is chunk-ed by state
void tTxCli::print_param_list_do(void)
{
    if (print_index == 0) {
        if ((print_pl_flag == PL_ALL || print_pl_flag == PL_C || print_pl_flag == PL_RX) &&
            !connected_and_rx_setup_available()) {
            putsn("warn: receiver not connected");
        }
    }

    uint8_t count = 0;
    while (print_index < SETUP_PARAMETER_NUM) {
        uint8_t param_index = print_index;
        print_index++;

        if ((print_pl_flag == PL_C) && (setup_param_is_tx(param_index) || setup_param_is_rx(param_index))) continue;
        if ((print_pl_flag == PL_TX) && !setup_param_is_tx(param_index)) continue;
        if ((print_pl_flag == PL_RX) && !setup_param_is_rx(param_index)) continue;

        if ((print_pl_flag == PL_ALL || print_pl_flag == PL_RX) && setup_param_is_rx(param_index) &&
            !connected_and_rx_setup_available()) continue;

        print_param(param_index);

        count++;
        if (count > print_chunks_max) return; // only as many lines fit into tx buffer
    }

    print_it_reset();
}


void tTxCli::stream(void)
{
    uint32_t tnow_ms = millis32();

    if (state == CLI_STATE_STATS) {
        if (tnow_ms - tlast_ms >= 500) {
            tlast_ms = tnow_ms;

            puts(u8toBCD_s(stats.GetLQ_serial()));
            puts("(");
            puts(u8toBCD_s(stats.valid_frames_received.GetLQ()));
            puts("),");
            puts(u8toBCD_s(stats.received_LQ_serial));
            puts(", ");

            puts(s8toBCD_s(stats.last_rssi1));
            puts("/");
            puts(s8toBCD_s(stats.last_rssi2));
            puts(",");
            puts(s8toBCD_s(stats.received_rssi));
            puts(", ");
            puts(s8toBCD_s(stats.last_snr1));
            puts("/");
            puts(s8toBCD_s(stats.last_snr2));
            puts("; ");

            puts(u16toBCD_s(stats.bytes_transmitted.GetBytesPerSec()));
            puts(", ");
            puts(u16toBCD_s(stats.bytes_received.GetBytesPerSec()));
            puts(";");
            if (Config.Region == REGION_EU) { // Tx frames the region held back: channel busy, time limits
                char s[16];
                puts(" cca ");
                u32toBCDstr(regulatory.cca_busy_cnt, s);
                puts(s);
                puts(", lim ");
                u32toBCDstr(regulatory.blocked_cnt, s);
                puts(s);
                puts(";");
            }
            puts(" pwr "); // what the Tx transmits with now, below the setting with Dyn Power
            puts(s8toBCD_s(rfpower.Current_dbm()));
            puts("; rxp "); // the Rx's power now, named as its Rx Power option; - when it does not tell (mLRS)
            {
                char s[16] = "-";
                const char* p = (stats.received_power_code) ? SetupMetaData.Rx_Power_optstr : nullptr;
                for (uint8_t n = 1; p && n < stats.received_power_code; n++) {
                    p = strchr(p, ',');
                    if (p) p++;
                }
                if (p && *p) {
                    uint8_t i = 0;
                    for (; p[i] && p[i] != ',' && i < sizeof(s) - 1; i++) s[i] = p[i];
                    s[i] = '\0';
                }
                puts(s);
            }
            puts("; sch "); // what the pair runs, RADIO_SCHEME_ENUM
            putc('0' + Config.RadioScheme);
            puts(";");
            if (Config.ModeAuto) { // the mode in use, MODE_ENUM, and with RF Band 2 the band in use
                puts(" mode ");
                puts(u8toBCD_s(tx_mode_current()));
                puts(";");
                if (Config.Band2 < SETUP_FREQUENCY_BAND_NUM) {
                    puts(" band ");
                    putc('0' + Config.FrequencyBand);
                    puts(";");
                }
            }
            if (Config.Bonded) { // 2: a lane out of each radio, 1: one frame on both while a channel is poor
                puts(" lanes ");
                putc('0' + tx_bond_lanes());
                puts(";");
            }
            if (USE_ANTENNA1 && USE_ANTENNA2) { // valid frames on each antenna, a channel's health
                puts(" ant ");
                puts(u8toBCD_s(tx_antenna_lq(ANTENNA_1)));
                putc('/');
                puts(u8toBCD_s(tx_antenna_lq(ANTENNA_2)));
                puts(";");
            }
            if (Config.RxCount > 1) { // the receivers: slot:LQ/RSSI, - when not connected, * the selected one
                puts(" mp");
                for (uint8_t slot = 0; slot < Config.RxCount; slot++) {
                    char name[21];
                    uint32_t version;
                    uint8_t lq;
                    int8_t rssi;
                    bool up = tx_rx_slot_info(slot, name, &version, &lq, &rssi);
                    putc(' ');
                    putc('0' + slot);
                    putc((slot == tx_rx_selected()) ? '*' : ':');
                    if (up) { puts(u8toBCD_s(lq)); putc('/'); puts(s8toBCD_s(rssi)); } else { putc('-'); }
                }
                puts(";");
            }
            putsn("");
        }
    }
}


// the receivers of this Tx: one line each, the selected one marked
void tTxCli::print_rx_list(void)
{
char name[21];
char s[32];
uint32_t version;
uint8_t lq;
int8_t rssi;

    for (uint8_t slot = 0; slot < Config.RxCount; slot++) {
        bool up = tx_rx_slot_info(slot, name, &version, &lq, &rssi);
        puts((slot == tx_rx_selected()) ? "  *" : "   ");
        putc('0' + slot);
        puts(": ");
        if (!up) { putsn("not connected"); continue; }
        if (name[0]) { puts(name); puts(", "); version_to_str(s, version); puts(s); } else { puts("setup pending"); }
        puts(", LQ ");
        puts(u8toBCD_s(lq));
        puts(" %, RSSI ");
        puts(s8toBCD_s(rssi));
        putsn(" dBm");
    }
}


void tTxCli::print_device_version(void)
{
    print_layout_version_warning();

    puts("  Tx: " DEVICE_NAME ", " VERSIONONLYSTR);
    if (txinfo.Wireless()[0]) {
        puts(", ");
        puts(txinfo.Wireless());
    }
    putsn("");

    puts("  Rx: ");
    if (connected()) {
        if (SetupMetaData.rx_available) { // is always true when connected, except when some link task is going on or in bind
            puts(SetupMetaData.rx_device_name);
            puts(", ");
            char s[32];
            version_to_str(s, SetupMetaData.rx_firmware_version);
            putsn(s);
        } else {
            putsn("- (unexpected error)");
        }
    } else {
        putsn("receiver not connected");
    }
}


void tTxCli::print_frequencies_do(void)
{
    bool two_bands = Config.IsDualBand;
    uint8_t cnt1 = fhss.Cnt(ANTENNA_1); // on one band both radios have the same list
    uint8_t cnt_max = (two_bands) ? cnt1 + fhss.Cnt(ANTENNA_2) : cnt1;

    for (uint8_t count = 0; count < print_chunks_max; count++) { // only as many lines fit into tx buffer
        if (print_index >= cnt_max) {
            print_it_reset();
            return;
        }

        uint8_t antenna = (print_index < cnt1) ? ANTENNA_1 : ANTENNA_2;
        uint8_t i = (antenna == ANTENNA_1) ? print_index : print_index - cnt1;
        if (i == 0) {
            puts((antenna == ANTENNA_1) ? "fhss1 (" : "fhss2 (");
            puts(u8toBCD_s(fhss.Cnt(antenna)));
            putsn(")");
        }
        puts(u8toBCD_s(i));
        puts("  ch: ");
        puts(u8toBCD_s(fhss.Channel(antenna, i)));
        puts("  f: ");
        puts(utoBCD_s(fhss.KHz(antenna, i)));
        puts(" kHz  ");
        puts(u8toBCD_s(channel_watch.Quality(fhss.List(antenna), fhss.Channel(antenna, i))));
        putsn((channel_watch.Swapped(fhss.List(antenna), i)) ? " %, in place of a disturbed one" : " %");

        print_index++;
    }
}


void tTxCli::print_log_do(void)
{
    char s[EVENT_TEXT_LEN];
    tEventCounts* counts = event_log.Counts();

    for (uint8_t count = 0; count < print_chunks_max; count++) { // only as many lines fit into tx buffer
        if (print_index >= EVENT_COUNTS_LINES + counts->num) { print_it_reset(); return; }
        if (print_index < EVENT_COUNTS_LINES) {
            event_counts_text(s, print_index, counts);
        } else {
            event_text(s, event_log.Get(print_index - EVENT_COUNTS_LINES));
        }
        putsn(s);
        print_index++;
    }
}


void tTxCli::print_rx_log_do(void)
{
    char s[EVENT_TEXT_LEN];

    if (!rx_log_here) {
        if (millis32() - tlast_ms > 3000) { putsn("err: the receiver does not answer"); print_it_reset(); }
        return;
    }

    for (uint8_t count = 0; count < print_chunks_max; count++) {
        if (print_index < ((rx_log.page) ? rx_log.num : EVENT_COUNTS_LINES)) {
            if (rx_log.page) event_text(s, &rx_log.event[print_index]); else event_counts_text(s, print_index, &rx_log.counts);
            putsn(s);
            print_index++;
            continue;
        }
        if (rx_log.page && rx_log.num < EVENT_LOG_PAGE_NUM) { print_it_reset(); return; } // the last one
        get_rx_log(rx_log.page + 1);
        return;
    }
}


// scan <the first channel's kHz>+<the step>: how loud it was on each one, in dBm without the minus
void tTxCli::print_scan_do(void)
{
    if (com->available()) { com->getc(); scan.Stop(); }
    if (!scan.Running()) { putsn("  scan stopped, the link starts again"); print_it_reset(); return; }
    if (!scan.PassDone()) return;

    if (!print_index) {
        puts("scan ");
        puts(utoBCD_s(scan.KHz(0)));
        putc('+');
        puts(utoBCD_s(scan.KHz(1) - scan.KHz(0)));
        putc(':');
    } else if (millis32() - tlast_ms < 25) { // only as many fit into the smallest tx buffer at once
        return;
    }
    tlast_ms = millis32();
    for (uint8_t n = 0; n < 27 && print_index < scan.Num(); n++) {
        putc(' ');
        puts(utoBCD_s(-(int16_t)scan.Level_dbm(print_index++)));
    }
    if (print_index < scan.Num()) return;
    putsn("");
    print_index = 0;
    scan.PassNext();
}


void tTxCli::print_timing(void)
{
    const tCycleTimes* t = &cycle_times;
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


void tTxCli::print_history(uint16_t session)
{
    if (!link_history.SectorNum()) { putsn("err: this radio keeps none"); return; }
    if (!link_history.Last()) { putsn("  no session yet"); return; }
    history_wanted = session;
    history_sector = link_history.SectorOldest();
    history_sectors_left = link_history.SectorNum();
    history_rec = 0;
    history_lines = 0;
    history_sum.Start(0);
    print_it(CLI_STATE_PRINT_HISTORY);
}


void tTxCli::print_history_sum(void)
{
    char s[EVENT_TEXT_LEN + 30];
    if (!history_sum.session) return;
    history_sum.Text(s);
    puts(s);
    putsn((history_sum.session == link_history.Now()) ? ", now" : "");
}


// without a wanted one a line for each session; the wanted one's records as CSV, what happened in between behind a #
void tTxCli::print_history_do(void)
{
    if (com->available()) { com->getc(); putsn("  stopped"); print_it_reset(); return; }

    uint16_t tstart_us = micros16();
    while ((uint16_t)(micros16() - tstart_us) < 1000 && com->tx_room() > EVENT_TEXT_LEN + 30) {
        if (!history_sectors_left) {
            if (!history_wanted) {
                print_history_sum();
            } else if (!history_sum.session) {
                putsn("err: no such session");
            } else {
                puts("  end, "); puts(utoBCD_s(history_lines)); putsn(" lines");
            }
            print_it_reset();
            return;
        }

        tHistoryRec r[16];
        uint8_t num = (history_wanted) ? 1 : 16;
        tHistoryHead head;
        bool done = false;
        if (!history_rec) {
            done = !link_history.Head(history_sector, &head) || (history_wanted && head.session != history_wanted);
            if (!done && head.session != history_sum.session) {
                if (!history_wanted) {
                    print_history_sum();
                } else {
                    version_to_str((char*)r, head.version);
                    puts("  session "); puts(utoBCD_s(head.session)); puts(", " DEVICE_NAME ", "); putsn((char*)r);
                    putsn(HISTORY_COLUMNS);
                }
                history_sum.Start(head.session);
            }
        }
        if (!done) {
            done = !link_history.Read(history_sector, history_rec, r, num);
            for (uint8_t i = 0; i < num && !done; i++) {
                char s[EVENT_TEXT_LEN];
                if (r[i].what == HISTORY_REC_BLANK) { done = true; break; }
                if (!history_rec_ok(&r[i])) continue;
                if (!history_wanted) {
                    if (r[i].what == HISTORY_REC_SECOND) history_sum.Add(&r[i].second);
                    continue;
                }
                if (r[i].what == HISTORY_REC_SECOND) {
                    history_second_text(s, &r[i].second);
                    putsn(s);
                    history_lines++;
                } else if (r[i].what == HISTORY_REC_EVENT) {
                    event_text(s, &r[i].event);
                    s[0] = '#';
                    putsn(s);
                    history_lines++;
                }
            }
            history_rec += num;
            if (history_rec >= HISTORY_REC_NUM) done = true;
        }
        if (done) {
            history_sector = link_history.SectorNext(history_sector);
            history_sectors_left--;
            history_rec = 0;
        }
    }
}


void tTxCli::get_rx_log(uint8_t page)
{
    rx_log_wanted = page;
    rx_log_here = false;
    tasks.Set(TASK_GET_RX_LOG);
    tlast_ms = millis32();
    print_it(CLI_STATE_PRINT_RX_LOG);
}


void tTxCli::print_help_do(void)
{
    for (uint8_t count = 0; count < print_chunks_max; count++) { // only as many lines fit into tx buffer
        switch (print_index) {
        case 0:  print_layout_version_warning(); break;
        case 1:  putsn("  help, h, ?      -> this help page"); break;
        case 2:  putsn("  v               -> print device and version"); break;
        case 3:  putsn("  pl              -> list all parameters"); break;
        case 4:  putsn("  pl c            -> list common parameters"); break;
        case 5:  putsn("  pl tx           -> list Tx parameters"); break;
        case 6:  putsn("  pl rx           -> list Rx parameters"); break;
        case 7:  putsn("  p name          -> get parameter value"); break;
        case 8:  putsn("  p name = value  -> set parameter value"); break;
        case 9:  putsn("  p name = ?      -> get parameter value and list of allowed values"); break;
        case 10: putsn("  pstore          -> store parameters"); break;
        case 11: putsn("  setconfigid     -> select config id"); break;
        case 12: putsn("  bind [= slot]   -> start binding, the receiver gets that reply slot"); break;
        case 13: putsn("  reload          -> reload all parameter settings"); break;
        case 14:
            putsn("  stats           -> starts streaming statistics");
            putsn("  log, log rx     -> what happened to this radio, to the receiver");
            putsn("  history         -> the last times the link was up, a line each");
            putsn("  history number  -> how the link was in that session, second by second (CSV)");
            putsn("  scan            -> how loud it is on each channel, the link stops meanwhile");
            putsn("  timing          -> how long the steps of a cycle took at most, since it was last asked");
            putsn("  update rx       -> for the app: a new firmware for the receiver, over the link");
            break;
        case 15:
            putsn("  linkkey [= hex] -> show, set (64 hex digits) or clear (none) the link key");
            putsn("  customplan [= kHz/span/lbt/dBm] -> show or set the plan of Region = custom");
            putsn("  setrx = slot    -> the receiver the parameters and stats are of (Rx Count > 1)");
            putsn("  rxlist          -> the receivers: slot, state, name, version, LQ, RSSI");
            break;
        case 16:
            putsn("  listfreqs       -> lists frequencies used in fhss scheme");
#ifdef USE_SERIAL_ESCAPE
            putsn("  exit, ato       -> back to data on the serial port");
            putsn("  ATI5, ATSn=v... -> SiK AT commands, RT... for the receiver");
#endif
            break;
#if !defined ESP32 || defined CONFIG_IDF_TARGET_ESP32C3 || defined CONFIG_IDF_TARGET_ESP32S3 // ESP8266, C3 and S3 can, in software
        case 17: putsn("  systemboot      -> call system bootloader"); break;
#else
        case 17: break;
#endif
#ifdef USE_ESP_WIFI_BRIDGE
        case 18: putsn("  esppt           -> enter serial passthrough"); break;
        case 19: putsn("  espboot         -> reboot ESP and enter serial passthrough"); break;
  #ifdef USE_ESP_WIFI_BRIDGE_RST_GPIO0
        case 20: putsn("  espname         -> get current name (TCP/UDP/UDPSTA/BT/BLE)"); break;
        case 21: putsn("  esp get pswd          -> get current password (TCP/UDP/UDPSTA)"); break;
        case 22: putsn("  esp set pswd = str    -> set password (24 chars max)"); break;
        case 23: putsn("  esp get netssid       -> get network SSID (UDPSTA)"); break;
        case 24: putsn("  esp set netssid = str -> set network SSID (24 chars max)"); break;
  #endif
#elif defined USE_HC04_MODULE // let's assume that not both ESP and HC04 can be true
        case 18: putsn("  hc04 pt               -> enter serial passthrough"); break;
        case 19: putsn("  hc04 getpin           -> get pin of HC04"); break;
        case 20: putsn("  hc04 setpin = value   -> set pin of HC04"); break;
#endif
        default:
            // last chunk, reset
            print_it_reset();
            return;
        }

        print_index++; // do next chunk
    }
}


void tTxCli::Do(void)
{
char sname[32], svalue[32];
int32_t value;
uint8_t param_idx;
bool rx_param_changed;

    if (!initialized) return;

    // we are in a print state
    switch (state) {
    case CLI_STATE_STATS:
        if (com->available()) { com->getc(); print_it_reset(); putsn("  streaming stats stopped"); return; }
        stream();
        break;
    case CLI_STATE_PRINT_HELP:
        print_help_do();
        return;
    case CLI_STATE_PRINT_PARAM_LIST:
        print_param_list_do();
        return;
    case CLI_STATE_PRINT_LISTFREQS:
        print_frequencies_do();
        return;
    case CLI_STATE_PRINT_LOG:
        print_log_do();
        return;
    case CLI_STATE_PRINT_RX_LOG:
        print_rx_log_do();
        return;
    case CLI_STATE_PRINT_SCAN:
        print_scan_do();
        return;
    case CLI_STATE_PRINT_HISTORY:
        print_history_do();
        return;
    case CLI_STATE_UPDATE_RX:
        if (!rx_update.Do()) { putsn("  update rx: over, nothing came for 3 s"); print_it_reset(); }
        return;
    }

    uint32_t tnow_ms = millis32();
    if (pos && (tnow_ms - tlast_ms > 2000)) { putsn(">"); putsn("  timeout"); clear(); }

    while (com->available()) {
        char c = com->getc();
        tlast_ms = tnow_ms;

        if (c != '\n' && c != '\r' && c != ',' && c != ';') {
            putc(c);
            addc(c);
            continue;
        }
#ifdef USE_SERIAL_ESCAPE
        // SiK programs send bare line ends around their commands, and AT/RT lines get SiK's answers
        if (!pos) continue;
        tSikAtCmd sik_cmd;
        if (sik_at_parse(buf, &sik_cmd)) { putsn(""); sik_at(&sik_cmd); clear(); continue; }
#endif
        putsn(">");

        //-- basic commands
        if (is_cmd("h"))     { print_it(CLI_STATE_PRINT_HELP); } else
        if (is_cmd("help"))  { print_it(CLI_STATE_PRINT_HELP); } else
        if (is_cmd("?"))     { print_it(CLI_STATE_PRINT_HELP); } else
        if (is_cmd("v"))     { print_device_version(); } else
        if (is_cmd("pl"))    { print_config_id(); print_pl_flag = PL_ALL; print_it(CLI_STATE_PRINT_PARAM_LIST); } else
        if (is_cmd("pl c"))  { print_config_id(); print_pl_flag = PL_C; print_it(CLI_STATE_PRINT_PARAM_LIST); } else
        if (is_cmd("pl tx")) { print_config_id(); print_pl_flag = PL_TX; print_it(CLI_STATE_PRINT_PARAM_LIST); } else
        if (is_cmd("pl rx")) { print_config_id(); print_pl_flag = PL_RX; print_it(CLI_STATE_PRINT_PARAM_LIST);

        } else
        if (is_cmd_param_set(sname, svalue)) { // p name, p name = value
            if (!param_get_idx_fromname(&param_idx, sname)) {
                putsn("err: invalid parameter name");
            } else if (setup_param_is_rx(param_idx) && !connected_and_rx_setup_available()) {
                putsn("warn: receiver not connected");
            } else if (svalue[0] == '?') {
                print_config_id();
                print_param(param_idx);
                print_param_opt_list(param_idx);
            } else if (svalue[0] == '\0') {
                putsn("err: no value specified");
            } else if (!param_set_val_fromstr(&rx_param_changed, svalue, param_idx)) {
                putsn("err: invalid value");
            } else {
                print_config_id();
                print_param(param_idx);
                if (rx_param_changed) tasks.Set(TASK_RX_PARAM_SET);
            }

        } else
        if (is_cmd("pstore")) {
            tasks.Set(TASK_PARAM_STORE);
            print_config_id();
            if (!connected()) {
                putsn("warn: receiver not connected");
                putsn("  Tx parameters stored");
            } else {
                putsn("  parameters stored");
            }

        } else
        if (is_cmd("bind")) {
            tasks.Set(TASK_BIND_START, BIND_SLOT_KEEP);
            putsn("  Tx entered bind mode");

        } else
        if (is_cmd_set_value("bind", &value)) { // bind = slot
            if (value < 0 || value >= Config.RxCount) {
                putsn("err: the slot is 0 up to Rx Count - 1");
            } else {
                tasks.Set(TASK_BIND_START, value);
                puts("  Tx entered bind mode, the receiver gets slot ");putc('0'+value);putsn("");
            }

        } else
        if (is_cmd_set_value("setrx", &value)) { // setrx = slot
            if (value < 0 || value >= Config.RxCount) {
                putsn("err: the slot is 0 up to Rx Count - 1");
            } else {
                tasks.Set(TASK_SELECT_RX, value);
                puts("  receiver ");putc('0'+value);putsn(" selected, its parameters follow once it answers");
            }

        } else
        if (is_cmd("rxlist")) {
            print_rx_list();

        } else
        if (is_cmd("reload")) {
            tasks.Set(TASK_PARAM_RELOAD);
            print_config_id();
            if (!connected()) {
                putsn("warn: receiver not connected");
                putsn("  Tx parameters reloaded");
            } else {
                putsn("  parameters reloaded");
            }

        } else
        if (is_cmd_set_value("setconfigid", &value)) { // setconfigid = value
            if (value < 0 || value > 9) {
                putsn("err: invalid config id number (0-9)");
            } else {
            print_config_id();
            if (value == Config.ConfigId) {
                putsn("  no change required");
            } else {
                tasks.Set(TASK_CHANGE_CONFIG_ID, value);
                puts("  change ConfigId to ");putc('0'+value);putsn("");
            }
            }

        } else
        if (cmd_linkkey()) {

        } else
        if (cmd_customplan()) {

        } else
        if (is_cmd("stats")) {
            state = CLI_STATE_STATS;
            putsn("  starts streaming stats");
            putsn("  send any character to stop");

        //-- miscellaneous
        } else
        if (is_cmd("log")) {
            print_it(CLI_STATE_PRINT_LOG);
        } else
        if (is_cmd("log rx")) {
            if (connected()) get_rx_log(0); else putsn("err: receiver not connected");
        } else
        if (is_cmd("history")) {
            print_history(0);
        } else
        if (!strncmp(buf, "history ", 8) && isdigit((uint8_t)buf[8])) {
            print_history(atoi(buf + 8));
        } else
        if (is_cmd("timing")) {
            print_timing();
        } else
        if (is_cmd("listfreqs")) {
            print_it(CLI_STATE_PRINT_LISTFREQS);
        } else
        if (is_cmd("scan")) {
            if (bind.IsInBind()) {
                putsn("err: binding");
            } else {
                putsn("  scans the channels, the link stops meanwhile: -dBm by channel, for a minute");
                putsn("  send any character to stop");
                scan.Start();
                print_it(CLI_STATE_PRINT_SCAN);
            }
        } else
        if (is_cmd("update rx")) {
            if (!connected()) {
                putsn("err: receiver not connected");
            } else if (Setup.Tx[Config.ConfigId].Downlink == TX_DOWNLINK_OFF) {
                putsn("err: not without the downlink");
            } else {
                putsn("  the app sends the receiver a firmware");
                rx_update.Start();
                print_it(CLI_STATE_UPDATE_RX);
            }

        //-- Serial escape, SiK's ATO too
#ifdef USE_SERIAL_ESCAPE
        } else
        if (is_cmd("exit") || is_cmd("ato")) {
            putsn("  back to data");
            serial_escape.ExitCommand();
#endif

        //-- System Bootloader
#if !defined ESP32 || defined CONFIG_IDF_TARGET_ESP32C3 || defined CONFIG_IDF_TARGET_ESP32S3 // ESP8266, C3 and S3 can, in software
        } else
        if (is_cmd("systemboot")) {
            tasks.Set(TASK_SYSTEM_BOOT);
#endif

        //-- ESP wireless bridge handling
#ifdef USE_ESP_WIFI_BRIDGE
        } else
        if (is_cmd("esppt")) {
            // enter esp passthrough, can only be exited by re-powering
            tasks.Set(TASK_ESPBRIDGE_PASSTHROUGH);
        } else
        if (is_cmd("espboot")) {
            // enter esp flashing, can only be exited by re-powering
            tasks.Set(TASK_ESPBRIDGE_FLASH);
#ifdef USE_ESP_WIFI_BRIDGE_CONFIGURE
        } else
        if (is_cmd("espname")) {
            if (txinfo.Wireless()[0]) {
                puts("  ");putsn(txinfo.Wireless());
            } else {
                putsn("  unknown (restart tx module)");
            }
        } else
        if (is_cmd("esp get pswd")) {
            tasks.Set(TASK_ESPBRIDGE_GET_PASSWORD);
        } else
        if (is_cmd_set_str("esp set pswd", svalue)) {
            if (strlen(svalue) != 0 && (strlen(svalue) < 8 || strlen(svalue) > 24)) {
                putsn("err: invalid string (min 8 chars, max 24 chars, or empty to clear)");
            } else {
                puts("  esp pswd: ");
                putsn((svalue[0] != '\0') ? svalue : "empty value -> clears pswd");
                tasks.SetStr(TASK_ESPBRIDGE_SET_PASSWORD, svalue);
            }
        } else
        if (is_cmd("esp get netssid")) {
            tasks.Set(TASK_ESPBRIDGE_GET_NETWORK_SSID);
        } else
        if (is_cmd_set_str("esp set netssid", svalue)) {
            if (strlen(svalue) > 24) {
                putsn("err: invalid string (max 24 chars, or empty to clear)");
            } else {
                puts("  esp netssid: ");
                putsn((svalue[0] != '\0') ? svalue : "empty value -> clears ssid");
                tasks.SetStr(TASK_ESPBRIDGE_SET_NETWORK_SSID, svalue);
            }
#endif
#endif

        //-- HC04 module handling
#ifdef USE_HC04_MODULE
        } else
        if (is_cmd("hc04 pt")) {
            // enter hc04 passthrough, can only be exited by re-powering
            tasks.Set(TASK_HC04BRIDGE_PASSTHROUGH);
        } else
        if (is_cmd("hc04 getpin")) { // getpin
            tasks.Set(TASK_HC04BRIDGE_GETPIN);
        } else
        if (is_cmd_set_value("hc04 setpin", &value)) { // setpin = value
            if (value < 1000 || value > 9999) {
                putsn("err: invalid pin number");
            } else {
                char pin_str[32];
                u16toBCDstr(value, pin_str);
                remove_leading_zeros(pin_str);
                puts("  hc04 pin: ");putsn(pin_str);
                tasks.Set(TASK_HC04BRIDGE_SETPIN, value);
            }
#endif

        //-- invalid command
        } else {
            putsn((!pos) ? "  empty cmd" : "  invalid cmd");
        }

        clear();
    }
}


#ifdef USE_SERIAL_ESCAPE
//-------------------------------------------------------
// SiK AT commands, see sik_at.h
//-------------------------------------------------------

uint16_t sik_mode_rate(uint8_t mode) // bytes a second each way, auto as its base
{
    const tMode* m = &mode_table[(mode < MODE_AUTO) ? mode : MODE_LONG];
    return FRAME_BYTES_S(m->half, m->period_ms);
}


uint8_t sik_param_idx(const char* const name)
{
    char s[24];
    strcpy(s, name);
    uint8_t idx;
    if (!param_get_idx_fromname(&idx, s)) while(1){} // must not happen, the names are fixed
    return idx;
}


void sik_freq_range_khz(uint32_t* const fmin, uint32_t* const fmax)
{
    *fmin = UINT32_MAX;
    *fmax = 0;
    for (uint8_t i = 0; i < fhss.Cnt(ANTENNA_1); i++) {
        uint32_t f = fhss.KHz(ANTENNA_1, i);
        if (f < *fmin) *fmin = f;
        if (f > *fmax) *fmax = f;
    }
}


// false: the receiver is needed but not there, SiK then stays silent
bool tTxCli::sik_get(uint8_t n, bool remote, uint32_t* const v)
{
    uint8_t cid = Config.ConfigId;
    if (remote && !connected_and_rx_setup_available()) return false;

    switch (n) {
    case SIK_S_FORMAT: *v = 26; break;
    case SIK_S_SERIAL_SPEED:
        *v = ((remote) ? baudrate_of(Setup.Rx.SerialBaudrate) : Serials.baud) / 1000;
        break;
    case SIK_S_AIR_SPEED: *v = sik_air_speed_from_rate(sik_mode_rate(Setup.Common[cid].Mode)); break;
    case SIK_S_NETID: *v = sik_netid_from_bindphrase(Setup.Common[cid].BindPhrase); break;
    case SIK_S_TXPOWER:
        *v = (remote) ? SetupMetaData.rx_actual_power_dbm : rfpower_list[Setup.Tx[cid].Power].dbm;
        break;
    case SIK_S_MAVLINK:
        if (!connected_and_rx_setup_available()) return false; // a receiver setting
        *v = Setup.Rx.SerialLinkMode;
        break;
    case SIK_S_MIN_FREQ: { uint32_t fmax; sik_freq_range_khz(v, &fmax); } break;
    case SIK_S_MAX_FREQ: { uint32_t fmin; sik_freq_range_khz(&fmin, v); } break;
    case SIK_S_NUM_CHANNELS: *v = fhss.Cnt(ANTENNA_1); break;
    case SIK_S_DUTY_CYCLE: *v = (Config.Region == REGION_EU && Config.Mode == MODE_XLONG_EU) ? 10 : 100; break;
    case SIK_S_LBT_RSSI: *v = (Config.Region == REGION_EU || (Config.Region == REGION_CUSTOM && Config.CustomLbt)) ? 1 : 0; break;
    case SIK_S_MAX_WINDOW: *v = Config.frame_rate_ms; break;
    default: *v = 0; // ECC, OPPRESEND, MANCHESTER, RTSCTS
    }
    return true;
}


// false = ERROR
bool tTxCli::sik_set(uint8_t n, bool remote, uint32_t v)
{
    uint8_t cid = Config.ConfigId;
    uint32_t now;
    if (!sik_get(n, remote, &now)) return false;
    if (v == now) return true; // SiK programs write back all registers

    bool rx_param_changed = false;
    bool ok = false;
    switch (n) {
    case SIK_S_SERIAL_SPEED: {
        int8_t idx = sik_serial_speed_to_idx(v);
        if (idx < 0) return false;
        ok = param_set_val_fromint(&rx_param_changed, idx, sik_param_idx((remote) ? "RX_SER_BAUDRATE" : "TX_SER_BAUDRATE"));
        }break;
    case SIK_S_AIR_SPEED: {
        uint16_t rates[MODE_AUTO]; // a rate, never auto
        for (uint8_t m = 0; m < MODE_AUTO; m++) rates[m] = sik_mode_rate(m);
        int8_t mode = sik_pick_rate(v, rates, MODE_AUTO, SetupMetaData.Mode_allowed_mask);
        if (mode < 0) return false;
        if (mode == Setup.Common[cid].Mode) return true; // the closest is the one in use
        ok = param_set_val_fromint(&rx_param_changed, mode, sik_param_idx("MODE"));
        }break;
    case SIK_S_NETID: {
        if (v >= SIK_NETID_NUM) return false;
        char bp[6+1];
        sik_bindphrase_from_netid(bp, v);
        ok = param_set_str6val(&rx_param_changed, bp, sik_param_idx("BIND_PHRASE"));
        }break;
    case SIK_S_TXPOWER: {
        if (remote) return false; // the receiver's power list is not known here, use its own setting
        uint8_t idx = 0;
        for (uint8_t i = 0; i < RFPOWER_LIST_NUM; i++) if (rfpower_list[i].dbm <= (int32_t)v) idx = i;
        ok = param_set_val_fromint(&rx_param_changed, idx, sik_param_idx("TX_POWER"));
        }break;
    case SIK_S_MAVLINK:
        ok = param_set_val_fromint(&rx_param_changed, v, sik_param_idx("RX_SER_LINK_MODE"));
        break;
    default:
        return false; // fixed registers
    }
    if (ok && rx_param_changed) tasks.Set(TASK_RX_PARAM_SET);
    return ok;
}


void tTxCli::sik_at(tSikAtCmd* const c)
{
    char s[16];
    uint32_t v;

    if (c->remote && !connected_and_rx_setup_available()) return; // SiK without a link stays silent too

    switch (c->cmd) {
    case SIK_AT_OK: putsn("OK"); break;
    case SIK_AT_EXIT: serial_escape.ExitCommand(); break;
    case SIK_AT_WRITE: sik_store_pending = true; putsn("OK"); break; // stored at ATZ, both ends at once
    case SIK_AT_RESET:
        if (c->remote) break; // the receiver restarts with the Tx's store
        if (sik_store_pending) {
            sik_store_pending = false;
            tasks.Set(TASK_PARAM_STORE); // restarts, back in data mode
        } else {
            serial_escape.ExitCommand();
        }
        break;
    case SIK_AT_INFO:
        switch (c->n) {
        case 0:
            puts("SiK 2.2 on TetherLRS ");
            putsn((c->remote) ? SetupMetaData.rx_device_name : DEVICE_NAME);
            break;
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
            for (uint8_t n = 0; n < SIK_S_NUM; n++) {
                if (!sik_get(n, c->remote, &v)) continue;
                puts("S");
                puts(sik_utoa(n, s));
                puts(":");
                puts(sik_s_names[n]);
                puts("=");
                putsn(sik_utoa(v, s));
            }
            break;
        default: putsn("ERROR");
        }
        break;
    case SIK_AT_GET:
        if (sik_get(c->n, c->remote, &v)) { putsn(sik_utoa(v, s)); } else { putsn("ERROR"); }
        break;
    case SIK_AT_SET:
        putsn(sik_set(c->n, c->remote, c->value) ? "OK" : "ERROR");
        break;
    default:
        putsn("ERROR");
    }
}
#endif // USE_SERIAL_ESCAPE


#endif // TX_CLI_H



