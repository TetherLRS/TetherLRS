//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The parameters as one sees them: their names, their options, and what this radio can do of them
//*******************************************************
// The command lines of both ends, the Tx's display and its MAVLink component set them here, by the same rules. What a
// value does is in setup.h, where it is also made sure that a stored one fits the board.
#ifndef PARAMS_H
#define PARAMS_H
#pragma once


#include <ctype.h>
#include <stddef.h>
#include <string.h>
#include "setup_types.h"
#include "common_types.h"

extern tSetup Setup;
extern tSetupMetaData SetupMetaData;
extern tGlobalConfig Config;
uint8_t mode_auto_base(uint16_t modes);


//-------------------------------------------------------
// The list
//-------------------------------------------------------
// X( field of tSetup, kind, name, name for MAVLink, options, options in the CLI, on the display, which of them are allowed )
//
// names: 16 characters at most, Tx's begin with "Tx ", Rx's with "Rx ". Rx Count is common all the same, named after what
//   it counts: see tParams::IsRx() and the tool's paramGroup()
// options: 16 at most, PARAM_OPTION_LEN - 1 characters at most, on the display 7. "" is: as the others
// allowed: a mask, 0: the board has nothing of this, one bit: nothing to choose. nullptr: all of them

#define PARAMS_ALLOWED(mask)  &SetupMetaData.mask##_allowed_mask

// in the order of MODE_ENUM; two share a name where no band and region offers both: 2.4 GHz has its Fast and the bands
// below 1 GHz theirs, the EU has its own Long and XLong
#define PARAMS_MODES          "Turbo+,Turbo,Fast+,Fast,Fast,Medium,Long,Long 7x,Long,Long+,XLong,XLong,Auto"
#define PARAMS_MODES_SHORT    "Turbo+,Turbo,Fast+,Fast,Fast,Medium,Long,Long7x,Long,Long+,XLong,XLong,Auto"
#define PARAMS_BANDS          "2.4,915 US,868,433,430 ham,866 IN,915+2.4,868+2.4"
#define PARAMS_BANDS_CLI      "2.4 GHz,915 MHz US,868 MHz,433 MHz,430 MHz ham,866 MHz India,915 MHz + 2.4 GHz,868 MHz + 2.4 GHz"
#define PARAMS_BANDS_SHORT    "2.4 GHz,915 US,868 MHz,433 MHz,430 ham,866 IN,915+2.4,868+2.4"
#define PARAMS_DIV            "enabled,antenna1,antenna2,r:en t:ant1,r:en t:ant2"
#define PARAMS_DIV_CLI        "enabled,antenna1,antenna2,r:en. t:ant1,r:en. t:ant2"
#define PARAMS_DIV_SHORT      "enabled,antenna1,antenna2,ren ta1,ren ta2"
#define PARAMS_BAUDS          "57600,115200,230400,460800,921600"

#define PARAMS_COMMON(X) \
  X( Common[0].BindPhrase,     PHRASE, "Bind Phrase",      "BIND_PHRASE",      "", "", "", nullptr )\
  X( Common[0].Mode,           LIST,   "Mode",             "MODE",             PARAMS_MODES, "", PARAMS_MODES_SHORT, PARAMS_ALLOWED(Mode) )\
  X( Common[0].FrequencyBand,  LIST,   "RF Band",          "RF_BAND",          PARAMS_BANDS, PARAMS_BANDS_CLI, PARAMS_BANDS_SHORT, PARAMS_ALLOWED(FrequencyBand) )\
  X( Common[0].Ortho,          LIST,   "RF Ortho",         "RF_ORTHO",         "off,1/3,2/3,3/3", "", "", PARAMS_ALLOWED(Ortho) )\
  X( Common[0].Privacy,        LIST,   "Privacy",          "PRIVACY",          "off,signed,light,strong,max", "", "", PARAMS_ALLOWED(Privacy) )\
  X( Common[0].Region,         LIST,   "Region",           "REGION",           "free,EU,custom", "", "", PARAMS_ALLOWED(Region) )\
  X( Common[0].DynPower,       LIST,   "Dyn Power",        "DYN_POWER",        "off,on", "", "", nullptr )\
  X( Common[0].RadioScheme,    LIST,   "Radio Scheme",     "RADIO_SCHEME",     "auto,single,dual redund,dual bonded,dual band", "", "auto,single,redund,bonded,bands", PARAMS_ALLOWED(RadioScheme) )\
  X( Common[0].RxCount,        LIST,   "Rx Count",         "RX_COUNT",         "1,2,3,4", "", "", nullptr )\
  X( Common[0].RxNet,          LIST,   "Relay",            "RELAY",            "off,auto", "", "", nullptr )\
  X( Common[0].Band2,          LIST,   "RF Band 2",        "RF_BAND_2",        "off,2.4,915 US,868,433,430 ham,866 IN", "", "", PARAMS_ALLOWED(Band2) )

#define PARAMS_TX_MAIN(X) \
  X( Tx[0].Power,              LIST,   "Tx Power",         "TX_POWER",         SetupMetaData.Tx_Power_optstr, "", "", nullptr )\
  X( Tx[0].Diversity,          LIST,   "Tx Diversity",     "TX_DIVERSITY",     PARAMS_DIV, PARAMS_DIV_CLI, PARAMS_DIV_SHORT, PARAMS_ALLOWED(Tx_Diversity) )\
  X( Tx[0].SerialPort,         LIST,   "Tx Ser Port",      "TX_SER_PORT",      "serial,wbridge,serial2,com,usb", "", "", PARAMS_ALLOWED(Tx_SerialPort) )\
  X( Tx[0].SerialBaudrate,     LIST,   "Tx Ser Baudrate",  "TX_SER_BAUD",      PARAMS_BAUDS ",auto", "", "", nullptr )\
  X( Tx[0].SerialPort2,        LIST,   "Tx Ser Port2",     "TX_SER_PORT2",     "none,serial,wbridge,serial2", "", "", PARAMS_ALLOWED(Tx_SerialPort2) )\
  X( Tx[0].SerialBaudrate2,    LIST,   "Tx Ser Baudrate2", "TX_SER_BAUD2",     PARAMS_BAUDS, "", "", PARAMS_ALLOWED(Tx_SerialBaudrate2) )\
  X( Tx[0].SendRadioStatus,    LIST,   "Tx Snd RadioStat", "TX_SND_RADIOSTAT", "off,1 Hz", "", "", nullptr )\
  X( Tx[0].MavlinkComponent,   LIST,   "Tx Mav Component", "TX_MAV_COMPONENT", "off,enabled", "", "", nullptr )\
  X( Tx[0].Buzzer,             LIST,   "Tx Buzzer",        "TX_BUZZER",        "off,LP,rxLQ", "", "", PARAMS_ALLOWED(Tx_Buzzer) )\
  X( Tx[0].Downlink,           LIST,   "Tx Downlink",      "TX_DOWNLINK",      "on,off", "", "", nullptr )

#define PARAMS_TX_WIFI(X) \
  X( Tx[0].WifiProtocol,       LIST,   "Tx Wifi Protocol", "TX_WIFI_PROT",     "TCP,UDP,BT,UDP STA,BLE,ESPNOW", "", "", PARAMS_ALLOWED(Tx_WiFiProt) )\
  X( Tx[0].WifiChannel,        LIST,   "Tx Wifi Channel",  "TX_WIFI_CHANNEL",  "1,6,11,13", "", "", nullptr )\
  X( Tx[0].WifiPower,          LIST,   "Tx Wifi Power",    "TX_WIFI_POWER",    "low,med,max", "", "", nullptr )

#define PARAMS_RX(X) \
  X( Rx.Power,                 LIST,   "Rx Power",         "RX_POWER",         SetupMetaData.Rx_Power_optstr, "", "", nullptr )\
  X( Rx.Diversity,             LIST,   "Rx Diversity",     "RX_DIVERSITY",     PARAMS_DIV, PARAMS_DIV_CLI, PARAMS_DIV_SHORT, PARAMS_ALLOWED(Rx_Diversity) )\
  X( Rx.SerialPort,            LIST,   "Rx Ser Port",      "RX_SER_PORT",      "serial,can,canfd,usb", "", "", PARAMS_ALLOWED(Rx_SerialPort) )\
  X( Rx.SerialBaudrate,        LIST,   "Rx Ser Baudrate",  "RX_SER_BAUD",      PARAMS_BAUDS, "", "", nullptr )\
  X( Rx.SerialLinkMode,        LIST,   "Rx Ser Link Mode", "RX_SER_LNK_MODE",  "transp.,mavlink,mavlinkX,mspX", "", "transp.,mavlink,mavlnkX,mspX", nullptr )\
  X( Rx.MavlinkSystemID,       LIST,   "Rx Mav System ID", "RX_MAV_SYSTEM_ID", "51,52,53,54,55", "", "", nullptr )\
  X( Rx.SendRadioStatus,       LIST,   "Rx Snd RadioStat", "RX_SND_RADIOSTAT", "off,ardu_1,meth_b,auto", "", "", nullptr )\
  X( Rx.MavCoalesce,           LIST,   "Rx Mav Coalesce",  "RX_MAV_COALESCE",  "off,auto", "", "", nullptr )\
  X( Rx.MavRound,              LIST,   "Rx Mav Round",     "RX_MAV_ROUND",     "off,auto", "", "", nullptr )\
  X( Rx.Downlink,              LIST,   "Rx Downlink",      "RX_DOWNLINK",      "as Tx,off", "", "", nullptr )\
  X( Rx.SerialOut2,            LIST,   "Rx Ser Out2",      "RX_SER_OUT2",      "off,tx on rx pin,serial 1", "", "off,rx pin,serial1", PARAMS_ALLOWED(Rx_SerialOut2) )\
  X( Rx.SerialBaudrate2,       LIST,   "Rx Ser Baudrate2", "RX_SER_BAUD2",     PARAMS_BAUDS, "", "", PARAMS_ALLOWED(Rx_SerialOut2) )\
  X( Rx.Test,                  LIST,   "Rx Test",          "RX_TEST",          "off,loopback", "", "off,loop", nullptr )\
  X( Rx.Slot,                  LIST,   "Rx Slot",          "RX_SLOT",          "0,1,2,3", "", "", nullptr )

#ifndef DEVICE_IS_TRANSMITTER
  #define PARAMS_TX(X)
#elif defined USE_ESP_WIFI_BRIDGE_CONFIGURE
  #define PARAMS_TX(X)  PARAMS_TX_MAIN(X) PARAMS_TX_WIFI(X)
#else
  #define PARAMS_TX(X)  PARAMS_TX_MAIN(X)
#endif
#define PARAMS_ALL(X)  PARAMS_COMMON(X) PARAMS_TX(X) PARAMS_RX(X)


typedef enum : uint8_t {
    PARAM_LIST = 0, // a byte, the number of the option
    PARAM_PHRASE, // six characters
} PARAM_KIND_ENUM;


typedef struct {
    const char* name;
#ifdef DEVICE_IS_TRANSMITTER
    const char* mav_name;
    const char* options_short;
#endif
    const char* options; // with commas between them
    const char* options_cli;
    uint16_t* allowed;
    uint16_t at; // in tSetup, of the first config
    PARAM_KIND_ENUM kind;
} tParam;


constexpr tParam param_table[] = {
#ifdef DEVICE_IS_TRANSMITTER
  #define X(field, kind, name, mav_name, options, options_cli, options_short, allowed) \
    { name, mav_name, options_short, options, options_cli, allowed, offsetof(tSetup, field), PARAM_##kind },
#else
  #define X(field, kind, name, mav_name, options, options_cli, options_short, allowed) \
    { name, options, options_cli, allowed, offsetof(tSetup, field), PARAM_##kind },
#endif
    PARAMS_ALL(X)
#undef X
};

#define PARAMS_NUM        (sizeof(param_table) / sizeof(param_table[0]))
#define PARAM_OPTION_LEN  24 // with the end


// the parameter of a field of tSetup: PARAM_OF(Common[0].Mode)
#define PARAM_OF(field)  (tParamOf<offsetof(tSetup, field)>::idx)

constexpr uint8_t param_at(uint16_t at, uint8_t idx = 0)
{
    return (idx >= PARAMS_NUM || param_table[idx].at == at) ? idx : param_at(at, idx + 1);
}

template <uint16_t at>
struct tParamOf
{
    static constexpr uint8_t idx = param_at(at);
    static_assert(idx < PARAMS_NUM, "no such parameter");
};


//-------------------------------------------------------
// What is done with them
//-------------------------------------------------------

typedef enum : uint8_t {
    PARAM_TEXT_CLI = 0,
    PARAM_TEXT_PLAIN,
    PARAM_TEXT_SHORT, // the Tx's display
} PARAM_TEXT_ENUM;


typedef enum : uint8_t {
    PARAM_REFUSED = 0,
    PARAM_AS_IT_WAS,
    PARAM_CHANGED,
} PARAM_SET_ENUM;


#ifdef DEVICE_IS_TRANSMITTER
extern bool key_shared(void); // tx_slots.h
extern bool setup_storing(void); // tx_commands.h
extern void receivers_can(uint16_t* const bands, uint16_t* const modes, uint16_t* const regions);
#else
bool key_shared(void) { return true; } // nobody is connected while a receiver is set up
bool setup_storing(void) { return false; }
void receivers_can(uint16_t* const, uint16_t* const, uint16_t* const) {}
#endif


class tParams
{
  public:
    tSetup* setup = &Setup; // or a copy of it

    uint8_t* Value(uint8_t idx) const
    {
        uint8_t* const value = (uint8_t*)setup + param_table[idx].at;
        if (IsRx(idx)) return value;
        return value + Config.ConfigId * ((IsTx(idx)) ? sizeof(tTxSetup) : sizeof(tCommonSetup));
    }

    // by where the value is, not by the name
    bool IsTx(uint8_t idx) const { return param_table[idx].at >= offsetof(tSetup, Tx) && param_table[idx].at < offsetof(tSetup, Tx) + sizeof(tTxSetup); }
    bool IsRx(uint8_t idx) const { return param_table[idx].at >= offsetof(tSetup, Rx) && param_table[idx].at < offsetof(tSetup, Rx) + sizeof(tRxSetup); }

    uint16_t Allowed(uint8_t idx) const; // a bit for each option
    uint8_t Choices(uint8_t idx) const; // how many of a list's are allowed

    // a list's option, "" and false: there is none
    bool Option(char* const text, uint8_t idx, uint8_t option, PARAM_TEXT_ENUM as = PARAM_TEXT_CLI) const;
    void Text(char* const text, uint8_t idx, PARAM_TEXT_ENUM as = PARAM_TEXT_CLI) const; // the value

    bool Find(uint8_t* const idx, const char* const name) const; // Tx Power, tx_power, TX_POWER

    PARAM_SET_ENUM Set(uint8_t idx, uint8_t option) const;
    PARAM_SET_ENUM SetText(uint8_t idx, const char* const text) const; // an option by its name or its number, or a phrase

    bool KeyWanting(uint8_t idx) const; // it is Privacy, on, and there is no key yet
};

uint16_t tParams::Allowed(uint8_t idx) const
{
    const uint16_t* const allowed = param_table[idx].allowed;
    uint16_t mask = (allowed) ? *allowed : UINT16_MAX;

    // of the bands, modes and regions only those the receivers there can take as well: anything else would be sent to them, refused, and
    // the link lost until a bind. Without one the Tx cannot know which one comes
    uint16_t bands = UINT16_MAX, modes = UINT16_MAX, regions = UINT16_MAX;
    receivers_can(&bands, &modes, &regions);
    if (idx == PARAM_OF(Common[0].Region)) mask &= regions;
    if (idx == PARAM_OF(Common[0].FrequencyBand)) mask &= bands;
    if (idx == PARAM_OF(Common[0].Mode)) mask &= modes;
    if (idx == PARAM_OF(Common[0].Band2)) mask &= (bands << 1) | 0x01; // option b+1 is band b
    // Mode = auto takes one receiver
    if (idx == PARAM_OF(Common[0].Mode) && *Value(PARAM_OF(Common[0].RxCount))) mask &= ~(1 << MODE_AUTO);

    if (param_table[idx].kind != PARAM_LIST) return mask;
    uint8_t num = 1;
    for (const char* c = param_table[idx].options; *c; c++) num += (*c == ',');
    return (num < 16) ? mask & ((1 << num) - 1) : mask;
}


uint8_t tParams::Choices(uint8_t idx) const
{
    uint8_t num = 0;
    for (uint16_t mask = Allowed(idx); mask; mask &= mask - 1) num++;
    return num;
}


bool tParams::Option(char* const text, uint8_t idx, uint8_t option, PARAM_TEXT_ENUM as) const
{
    const char* c = (as == PARAM_TEXT_CLI) ? param_table[idx].options_cli : "";
#ifdef DEVICE_IS_TRANSMITTER
    if (as == PARAM_TEXT_SHORT) c = param_table[idx].options_short;
#endif
    if (!*c) c = param_table[idx].options;

    uint8_t len = 0;
    for (; option; option--) {
        c = strchr(c, ',');
        if (!c) break;
        c++;
    }
    if (c) for (; *c && *c != ',' && len < PARAM_OPTION_LEN - 1; c++) text[len++] = *c;
    text[len] = '\0';
    return len;
}


void tParams::Text(char* const text, uint8_t idx, PARAM_TEXT_ENUM as) const
{
    if (param_table[idx].kind == PARAM_PHRASE) {
        strstrbufcpy(text, (char*)Value(idx), 6);
    } else {
        Option(text, idx, *Value(idx), as);
    }
}


bool tParams::Find(uint8_t* const idx, const char* const name) const
{
    for (*idx = 0; *idx < PARAMS_NUM; (*idx)++) if (same_text(param_table[*idx].name, name)) return true;
    return false;
}


PARAM_SET_ENUM tParams::Set(uint8_t idx, uint8_t option) const
{
    if (setup_storing() || param_table[idx].kind != PARAM_LIST || option > 15 || !(Allowed(idx) & (1 << option))) return PARAM_REFUSED;
    if (idx == PARAM_OF(Common[0].Privacy) && option && !key_shared()) return PARAM_REFUSED; // the link would be lost until a bind

    uint8_t* const value = Value(idx);
    if (*value == option) return PARAM_AS_IT_WAS;
    *value = option;

    // several receivers: Mode = auto gives way to the mode it starts from, as setup_sanitize_common() has it
    if (idx == PARAM_OF(Common[0].RxCount) && option) {
        uint8_t* const mode = Value(PARAM_OF(Common[0].Mode));
        if (*mode == MODE_AUTO) *mode = mode_auto_base(SetupMetaData.Mode_allowed_mask & ~(1 << MODE_AUTO));
    }
    return PARAM_CHANGED;
}


PARAM_SET_ENUM tParams::SetText(uint8_t idx, const char* const text) const
{
    if (param_table[idx].kind == PARAM_PHRASE) {
        uint8_t len = strlen(text);
        for (uint8_t i = 0; i < len; i++) if (!is_valid_bindphrase_char(text[i])) len = 0;
        if (len != 6 || setup_storing()) return PARAM_REFUSED;
        if (!memcmp(Value(idx), text, 6)) return PARAM_AS_IT_WAS;
        memcpy(Value(idx), text, 6);
        return PARAM_CHANGED;
    }

    char option[PARAM_OPTION_LEN];
    uint16_t allowed = Allowed(idx);
    for (uint8_t i = 0; Option(option, idx, i); i++) {
        // the name first, as Rx Count's 3 is a name and not option 3. Two can have one, only one of them is allowed
        if (!(allowed & (1 << i))) continue;
        if (same_text(option, text)) return Set(idx, i);
        Option(option, idx, i, PARAM_TEXT_PLAIN);
        if (same_text(option, text)) return Set(idx, i);
    }
    uint32_t number;
    return (text_to_number(&number, text) && number < 16) ? Set(idx, number) : PARAM_REFUSED;
}


bool tParams::KeyWanting(uint8_t idx) const
{
    return idx == PARAM_OF(Common[0].Privacy) && *Value(idx) && !crypto_key_tag(setup->bind_key[Config.ConfigId], setup->LinkKey);
}


#endif // PARAMS_H
