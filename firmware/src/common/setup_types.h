//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Setup and configuration types
//*******************************************************
#ifndef SETUP_TYPES_H
#define SETUP_TYPES_H
#pragma once


#include <stdint.h>


//-------------------------------------------------------
// Setup Enums
// ATTENTION: only extend/append, never change sequence
//-------------------------------------------------------

//-- common to Tx & Rx

// these are the frequency band options available to the user
typedef enum : uint8_t {
    SETUP_FREQUENCY_BAND_2P4_GHZ = 0,
    SETUP_FREQUENCY_BAND_915_MHZ_FCC,
    SETUP_FREQUENCY_BAND_868_MHZ,
    SETUP_FREQUENCY_BAND_433_MHZ,
    SETUP_FREQUENCY_BAND_70_CM_HAM,
    SETUP_FREQUENCY_BAND_866_MHZ_IN,
    FREQUENCY_BAND_NUM, // the ones above, what one radio runs in; the ones below are two radios'
    SETUP_FREQUENCY_DUAL_BAND_915_MHZ_2P4_GHZ = FREQUENCY_BAND_NUM,
    SETUP_FREQUENCY_DUAL_BAND_868_MHZ_2P4_GHZ,
    SETUP_FREQUENCY_BAND_NUM,
} SETUP_FREQUENCY_BAND_ENUM;


// channel plans replacing the band's default list, see fhss.h
typedef enum : uint8_t {
    FHSS_PLAN_DEFAULT = 0,
    FHSS_PLAN_868_EU_LORA,
    FHSS_PLAN_868_EU_FSK,
    FHSS_PLAN_869_LR,
    FHSS_PLAN_CUSTOM, // the user's own, fhss_custom_plan_set() fills it
} FHSS_PLAN_ENUM;


typedef enum {
    MODE_TURBO_PLUS = 0, // from the fastest to the one that reaches furthest; what each is, see mode_table
    MODE_TURBO,
    MODE_FAST_PLUS,
    MODE_FAST,
    MODE_FAST_FSK, // Fast below 1 GHz
    MODE_MEDIUM,
    MODE_LONG,
    MODE_LONG_7X, // Long as an SX127x has it
    MODE_LONG_EU, // Medium's radio settings with longer pauses: fits the EU 868 MHz on-time limits
    MODE_LONG_PLUS, // for narrow plans
    MODE_XLONG, // for the narrowest
    MODE_XLONG_EU, // one 125 kHz channel at 869.525 MHz, slow, 500 mW allowed in the EU
    MODE_AUTO, // the Tx picks among the modes above from the link's margin; Config.Mode is the one in use
    MODE_NUM,
} MODE_ENUM;


// regulatory rules applied at runtime, see regulatory.h
typedef enum {
    REGION_FREE = 0, // as mLRS, compliance left to the user
    REGION_EU,
    REGION_CUSTOM, // the user's own frequency plan, see Setup.Common.Custom*
    REGION_NUM,
} REGION_ENUM;


typedef enum {
    ORTHO_NONE = 0,
    ORTHO_1_3,
    ORTHO_2_3,
    ORTHO_3_3,
    ORTHO_NUM,
} ORTHO_ENUM;


typedef enum {
    PRIVACY_NONE = 0,
    PRIVACY_SIGNED,
    PRIVACY_LIGHT,
    PRIVACY_STRONG,
    PRIVACY_MAX,
    PRIVACY_NUM,
} PRIVACY_ENUM;


typedef enum {
    EXCEPT_NONE = 0,
    EXCEPT_2P4_GHZ_WIFIBAND_1,
    EXCEPT_2P4_GHZ_WIFIBAND_6,
    EXCEPT_2P4_GHZ_WIFIBAND_11,
    EXCEPT_2P4_GHZ_WIFIBAND_13,
    EXCEPT_NUM,
} EXCEPT_ENUM;


typedef enum {
    DIVERSITY_DEFAULT = 0, // diversity enabled, both receive and transmit
    DIVERSITY_ANTENNA1, // antenna 1
    DIVERSITY_ANTENNA2, // antenna 2
    DIVERSITY_R_ENABLED_T_ANTENNA1, // receive diversity enabled, transmit antenna 1
    DIVERSITY_R_ENABLED_T_ANTENNA2, // receive diversity enabled, transmit antenna 2
    DIVERSITY_NUM,
} DIVERSITY_ENUM;


typedef enum {
    SERIAL_BAUDRATE_57600 = 0,
    SERIAL_BAUDRATE_115200,
    SERIAL_BAUDRATE_230400,
    SERIAL_BAUDRATE_460800,
    SERIAL_BAUDRATE_921600,
    SERIAL_BAUDRATE_NUM,
    SERIAL_BAUDRATE_AUTO = SERIAL_BAUDRATE_NUM, // Tx Ser Baudrate only
    TX_SERIAL_BAUDRATE_NUM,
} SERIAL_BAUDRATE_ENUM;

typedef enum {
    SERIAL_LINK_MODE_TRANSPARENT = 0,
    SERIAL_LINK_MODE_MAVLINK,
    SERIAL_LINK_MODE_MAVLINK_X,
    SERIAL_LINK_MODE_MSP_X,
    SERIAL_LINK_MODE_NUM,
} SERIAL_LINK_MODE_ENUM;


#define SERIAL_LINK_MODE_IS_MAVLINK(x)  ((x) == SERIAL_LINK_MODE_MAVLINK || (x) == SERIAL_LINK_MODE_MAVLINK_X)
#define SERIAL_LINK_MODE_IS_MSP(x)      ((x) == SERIAL_LINK_MODE_MSP_X)


typedef enum {
    TX_SEND_RADIO_STATUS_OFF = 0,
    TX_SEND_RADIO_STATUS_1HZ,
    TX_SEND_RADIO_STATUS_NUM,
} TX_SEND_RADIO_STATUS_ENUM;


typedef enum {
    TX_MAVLINK_COMPONENT_OFF = 0,
    TX_MAVLINK_COMPONENT_ENABLED,
    TX_MAVLINK_COMPONENT_NUM,
} TX_MAVLINK_COMPONENT_ENUM;


typedef enum {
    RX_SEND_RADIO_STATUS_OFF = 0,
    RX_SEND_RADIO_STATUS_METHOD_ARDUPILOT_1,
    RX_SEND_RADIO_STATUS_METHOD_PX4,
    RX_SEND_RADIO_STATUS_AUTO, // the method of the autopilot that is heard
    RX_SEND_RADIO_STATUS_NUM,
} RX_SEND_RADIO_STATUS_ENUM;


//-- Tx only

typedef enum {
    TX_SERIAL_PORT_SERIAL = 0,
    TX_SERIAL_PORT_WIRELESS_BRIDGE,
    TX_SERIAL_PORT_SERIAL2,
    TX_SERIAL_PORT_COM,
    TX_SERIAL_PORT_USB, // the chip's own USB (CDC), where the board brings it out
    TX_SERIAL_PORT_NUM,
} TX_SERIAL_PORT_ENUM;


typedef enum {
    TX_SERIAL_PORT2_NONE = 0,
    TX_SERIAL_PORT2_SERIAL,
    TX_SERIAL_PORT2_WIRELESS_BRIDGE,
    TX_SERIAL_PORT2_SERIAL2,
    TX_SERIAL_PORT2_NUM,
} TX_SERIAL_PORT2_ENUM;


typedef enum {
    BUZZER_OFF = 0,
    BUZZER_LOST_PACKETS,
    BUZZER_RX_LQ,
    BUZZER_NUM,
} TX_BUZZER_END_ENUM;

typedef enum {
    TX_DOWNLINK_ON = 0,
    TX_DOWNLINK_OFF, // the receiver stays silent: data only to it, no telemetry, no link stats on the ground
    TX_DOWNLINK_NUM,
} TX_DOWNLINK_ENUM;


// what a pair with two radios on each side does with them
typedef enum {
    RADIO_SCHEME_AUTO = 0, // the best the pair can do
    RADIO_SCHEME_SINGLE, // one link, the second radio for diversity
    RADIO_SCHEME_DUAL_REDUNDANT, // the same frame on two channels at once
    RADIO_SCHEME_DUAL_BONDED, // two links in lock-step, twice the data
    RADIO_SCHEME_DUAL_BAND, // the same frame on both bands at once
    RADIO_SCHEME_NUM,
} RADIO_SCHEME_ENUM;


//-- Rx only

typedef enum {
    RX_DOWNLINK_AS_TX = 0, // transmits unless the Tx says not to
    RX_DOWNLINK_OFF, // never transmits: a second receiver beside one that answers
    RX_DOWNLINK_NUM,
} RX_DOWNLINK_ENUM;


typedef enum {
    RX_SERIAL_OUT2_OFF = 0,
    RX_SERIAL_OUT2_TX_ON_RX_PIN, // the link's data also out of the serial port's RX pin, which then receives nothing
    RX_SERIAL_OUT2_SERIAL1, // the board's second serial port, where the layout has one
    RX_SERIAL_OUT2_NUM,
} RX_SERIAL_OUT2_ENUM;


typedef enum {
    RX_TEST_OFF = 0,
    RX_TEST_LOOPBACK, // the link's data goes back up instead of out of the serial port, for the tool's benchmark
    RX_TEST_NUM,
} RX_TEST_ENUM;


typedef enum {
    WIFI_PROTOCOL_TCP = 0,
    WIFI_PROTOCOL_UDP,
    WIFI_PROTOCOL_BT,
    WIFI_PROTOCOL_UDPSTA,
    WIFI_PROTOCOL_BLE,
    WIFI_PROTOCOL_ESPNOW,
    WIFI_PROTOCOL_NUM,
} TX_WIFI_PROTOCOL_ENUM;


typedef enum {
    WIFI_CHANNEL_1 = 0,
    WIFI_CHANNEL_6,
    WIFI_CHANNEL_11,
    WIFI_CHANNEL_13,
    WIFI_CHANNEL_NUM,
} TX_WIFI_CHANNEL_ENUM;


typedef enum {
    WIFI_POWER_LOW = 0,
    WIFI_POWER_MED,
    WIFI_POWER_MAX,
    WIFI_POWER_NUM,
} TX_WIFI_POWER_ENUM;


//-- Rx only

typedef enum {
    RX_SERIAL_PORT_SERIAL = 0,
    RX_SERIAL_PORT_CAN,
    RX_SERIAL_PORT_CANFD,
    RX_SERIAL_PORT_USB, // the chip's own USB (CDC), e.g. towards a companion computer
    RX_SERIAL_PORT_NUM,
} RX_SERIAL_PORT_ENUM;

#define RX_SERIAL_PORT_IS_CAN(x)  ((x) == RX_SERIAL_PORT_CAN || (x) == RX_SERIAL_PORT_CANFD)


//-------------------------------------------------------
// Setup Types
// ATTENTION: only extend/append, never change sequence
//-------------------------------------------------------

typedef struct
{
    char BindPhrase[6+1];
    SETUP_FREQUENCY_BAND_ENUM FrequencyBand;
    uint8_t Mode;
    uint8_t Ortho;
    uint8_t Privacy;
    uint8_t Region;
    uint8_t DynPower;
    uint8_t RxNet; // the receivers pass each other's frames on, net.h
    uint8_t RadioScheme;
    uint8_t CustomLbt; // Region = custom: listen before every transmission
    uint32_t CustomFreqKHz; // centre of the custom plan
    uint16_t CustomSpanKHz; // its width, the channels come from span / the mode's bandwidth
    uint8_t CustomPowerMaxDbm;
    uint8_t PeerRadioCount; // what the other end said at bind: its radios, 1 or 2
    uint8_t PeerRadioBands; // bit per SETUP_FREQUENCY_BAND_ENUM it can run
    uint8_t RxCount; // receivers of this Tx minus one: the cycle has a reply slot for each
    uint8_t Band2; // Mode = auto may run the link on this band too: SETUP_FREQUENCY_BAND_ENUM + 1, 0 = off

    uint8_t spare[1];
} tCommonSetup; // 28 bytes


typedef struct
{
    uint8_t Power;
    uint8_t Diversity;
    uint8_t SerialPort;
    uint8_t SerialBaudrate;
    uint8_t SerialPort2;
    uint8_t SendRadioStatus;
    uint8_t Buzzer;
    uint8_t SerialBaudrate2;
    uint8_t MavlinkComponent;
    uint8_t WifiProtocol;
    uint8_t WifiChannel;
    uint8_t WifiPower;
    uint8_t Downlink;

    uint8_t spare[3];
} tTxSetup; // 16 bytes


typedef struct
{
    uint8_t Power;
    uint8_t Diversity;
    uint8_t SerialBaudrate;
    uint8_t SerialLinkMode;
    uint8_t SendRadioStatus;
    uint8_t SerialPort;
    uint8_t MavlinkSystemID;
    uint8_t MavCoalesce; // drop stale copies of state messages waiting for the link
    uint8_t Downlink; // RX_DOWNLINK_ENUM
    uint8_t SerialOut2; // RX_SERIAL_OUT2_ENUM
    uint8_t SerialBaudrate2;
    uint8_t Test; // RX_TEST_ENUM
    uint8_t Slot; // this receiver's reply slot, 0 .. RxCount
    uint8_t MavRound; // with the link full, telemetry's floats with fewer digits, see stream_round.h

    uint8_t spare[2];
} tRxSetup; // 16 bytes


#define SETUP_MARKER_RX_STR   "SetupStartStx4Rx"
#define SETUP_MARKER_TX_STR   "SetupStartStx4Tx"
#define SETUP_MARKER_OLD_STR  "SetupStartMarker"
#define SETUP_MARKEREND_STR   "!end!"

#define SETUP_CONFIG_NUM      10 // not more, so it's only one char '0'...'9'


// user setable parameter values, stored in EEPROM
typedef struct
{
    char MarkerStr[16];
    uint32_t Version;
    uint16_t Layout;

    // auxilliary
    uint8_t spare[5];
    uint8_t BindStamp[4]; // TetherLRS: the stamp of the image whose bind phrase was taken, see tlrs_bind.h

    uint8_t _ConfigId; // strange name to avoid mistake

    uint32_t OneWayCount; // of sessions with Downlink off and a privacy level: the Tx's last, or the last the Rx took

    uint8_t spare1[4]; // 4 keeps Common, with its uint32_t, 4-byte aligned without hidden padding

    // parameters specific to Rx, can be changed on the fly
    // for transmitters this is populated upon first connection, see SetupMetaData.rx_available mechanism
    tRxSetup Rx;

    // parameters specific to Tx, can be changed on the fly
    // not used by receivers
    tTxSetup Tx[SETUP_CONFIG_NUM];

    // parameters common to both Tx and Rx
    // cannot be changed on the fly, loss of connection will happen, needs restart/reconnect
    tCommonSetup Common[SETUP_CONFIG_NUM];

    // crypto
    uint8_t bind_key[SETUP_CONFIG_NUM][16]; // agreed on at bind, all zero or 0xFF = none
    uint8_t LinkKey[32]; // from the image's marker or the local CLI, never over the air; all zero = not set

    char MarkerEnd[6];
    uint16_t Crc; // the last: over everything before it, see setup_storage.h
} tSetup;


//-------------------------------------------------------
// MetaData and Config Types
//-------------------------------------------------------

#define POWER_OPTSTR_LEN      67 // without its end: eight of them
#define POWER_OPTION_LEN      8 // ",2000 mW"

typedef struct
{
    uint16_t FrequencyBand_allowed_mask;
    uint16_t Mode_allowed_mask;
    uint16_t Ortho_allowed_mask;
    uint16_t Privacy_allowed_mask;
    uint16_t Region_allowed_mask;
    uint16_t RadioScheme_allowed_mask;
    uint16_t RxNet_allowed_mask;
    uint16_t Band2_allowed_mask; // RF Band 2: bit 0 off, bit b+1 band b

    char Tx_Power_optstr[POWER_OPTSTR_LEN + 1];
    uint16_t Tx_Diversity_allowed_mask;
    uint16_t Tx_SerialPort_allowed_mask;
    uint16_t Tx_SerialPort2_allowed_mask;
    uint16_t Tx_SerialBaudrate2_allowed_mask;
    uint16_t Tx_Buzzer_allowed_mask;
    uint16_t Tx_WiFiProt_allowed_mask;

    char Rx_Power_optstr[POWER_OPTSTR_LEN + 1];
    uint16_t Rx_Diversity_allowed_mask;
    uint16_t Rx_SerialPort_allowed_mask;
    uint16_t Rx_SerialOut2_allowed_mask;

    bool rx_available;

    uint32_t rx_firmware_version; // 6.99.99 + enough head room
    uint32_t rx_setup_layout; // 6.99.99 + enough head room
    char rx_device_name[20+1];
    int8_t rx_actual_power_dbm;
    uint8_t rx_actual_diversity;
    uint8_t rx_radio_count; // radios the connected receiver has
    uint8_t rx_radio_bands; // bit per SETUP_FREQUENCY_BAND_ENUM it can run
    uint16_t rx_Mode_allowed_mask_band2; // the modes the receiver can run on RF Band 2
    int16_t rx_power_mw[8]; // the receiver's power levels, its Rx Power options
} tSetupMetaData;


// global configuration values, not stored in EEPROM
// can be/are derived from setup parameters, from defines, or otherwise
typedef struct
{
    uint8_t Modem; // MODEM_ENUM
    uint16_t Rate; // LoRa's spreading factor, or kb/s
    uint16_t Bw_khz; // LoRa's, 800 is 812.5
    uint16_t FskSyncWord;
    uint32_t FlrcSyncWord;
    int8_t Power_dbm;
    SETUP_FREQUENCY_BAND_ENUM FrequencyBand;
    uint8_t FrameLenMax; // the longest frame of the link
    bool FrameLenFixed; // all are that long, and go without a header that tells it
} tSxGlobalConfig;


typedef struct 
{
    uint8_t Num;
    uint32_t Seed;
    SETUP_FREQUENCY_BAND_ENUM FrequencyBand;
    uint8_t Ortho;
    uint8_t Except;
    uint16_t BindScan_mask;
    uint8_t Plan; // FHSS_PLAN_ENUM, regional channel plans
    uint8_t Offset; // not 0: the 2nd sequencer trails the 1st by half the hops, dual redundant and bonded on one band
} tFhssGlobalConfig;


// what only a board with two radios can be: without the 2nd one it is false for the compiler, which leaves out all that
// hangs on it, see hardware.h
class tIfTwoRadios
{
  public:
    bool operator=(bool b) { on = b; return b; }
    inline operator bool() const;

  private:
    bool on;
};


typedef struct
{
    uint8_t ConfigId; // we take a copy at startup to avoid confusion

    uint8_t FrequencyBand;
    uint8_t Mode;
    uint8_t Region;
    uint8_t PowerIdxMax; // highest rfpower_list index the region allows
    uint8_t PowerIdx; // the power set, capped by PowerIdxMax for the band and mode in use
    uint8_t CustomLbt; // Region = custom: listen before every transmission
    uint8_t CustomPowerMaxDbm; // its cap, centre and width
    uint32_t CustomFreqKHz;
    uint16_t CustomSpanKHz;
    uint8_t RadioSchemeSet; // Radio Scheme as set, RADIO_SCHEME_SINGLE when an end has one radio
    uint8_t RadioScheme; // RADIO_SCHEME_ENUM resolved for this pair, never auto
    tIfTwoRadios TransmitBoth; // the same frame goes out of both radios, dual band or dual redundant
    tIfTwoRadios Bonded; // two radios that can have a lane each: the same for all the modes and bands auto goes through
    tIfTwoRadios Lanes; // and in this one they have, a frame each: twice the data, one frame on both when a lane is poor
    bool ModeAuto; // Mode is auto: the mode in use is mode_auto_current, Long at start and when the link is lost
    uint8_t Band1; // RF Band as set; FrequencyBand is the band in use
    uint8_t Band2; // RF Band 2 as SETUP_FREQUENCY_BAND_ENUM, SETUP_FREQUENCY_BAND_NUM = off
    uint8_t RxCount; // receivers in the cycle, 1 .. RX_SLOT_NUM
    uint8_t RxSlot; // Rx: the slot it answers in; a slot beyond RxCount never answers
    uint16_t SlotPeriod_ms; // a receiver's reply slot: its frame's air time and a guard
    uint16_t FirstReplyEnd_ms; // Tx: when the slot 0 reply has ended, from the tick; the others follow SlotPeriod_ms apart
    bool Net; // the receivers pass each other's frames on, net.h
    bool LinkHeader; // the payload starts with the link header byte: more than one receiver, or bonded radios

    tSxGlobalConfig Sx;
    tSxGlobalConfig Sx2;
    uint8_t send_frame_tmo_ms;
    uint8_t FrameLenHalf; // the longest frame while both ends have data, see share.h
    uint8_t FrameLenCap; // the longest frame at all, no longer than half where the cycle cannot be shared
    bool FrameLenFixed; // the frames have no header that tells their length: all of them are FrameLenHalf long
    bool ReplyNominal; // the answer waits for the end of a half frame, whatever came: several receivers, or two radios with frames of their own

    uint16_t FrameSyncWord;

    uint8_t FhssExcept2p4; // the WiFi band the bind phrase leaves out, on 2.4 GHz
    tFhssGlobalConfig Fhss;
    tFhssGlobalConfig Fhss2;


    uint32_t SerialBaudrate;
    uint32_t SerialBaudrate2;

    uint16_t frame_rate_ms;
    uint16_t frame_rate_hz;
    uint16_t connect_tmo_systicks;
    uint16_t connect_listen_hop_cnt;
    uint8_t connect_sync_cnt_max;

    uint8_t Diversity; // snapshot of Setup's Diversity at startup
    bool ReceiveUseAntenna1;
    bool ReceiveUseAntenna2;
    bool TransmitUseAntenna1;
    bool TransmitUseAntenna2;
    tIfTwoRadios IsDualBand;


    // crypto
    uint8_t Uid[12];
    uint64_t SessionRandom;
    uint64_t StartupRandom;
} tGlobalConfig;


//-------------------------------------------------------
// Defines
//-------------------------------------------------------

#define SEND_FRAME_TMO_MS         Config.send_frame_tmo_ms

#define CONNECT_TMO_SYSTICKS      Config.connect_tmo_systicks
#define CONNECT_LISTEN_HOP_CNT    Config.connect_listen_hop_cnt


#endif // SETUP_TYPES_H
