//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Setup: the settings as stored, their options on this hardware, their defaults
// What the link makes of them is in config.h.
//*******************************************************
#ifndef SETUP_H
#define SETUP_H
#pragma once


#include "hal/hal.h"
#include "setup_types.h"
#include "hardware.h"
#include "auto_ladder.h"
#include "setup_storage.h"
#include "safe_start.h"


tSetupMetaData SetupMetaData;
tSetup Setup;
tGlobalConfig Config;


//-------------------------------------------------------
// Options
//-------------------------------------------------------
// The ones which depend on other settings are worked out in setup_sanitize_config().

void setup_configure_metadata(void)
{
    SetupMetaData = {};

    SetupMetaData.Privacy_allowed_mask = HW_PRIVACY;
    SetupMetaData.RadioScheme_allowed_mask = HW_RADIO_SCHEMES;
    SetupMetaData.Region_allowed_mask = HW_REGIONS;

    power_optstr_from_rfpower_list(SetupMetaData.Tx_Power_optstr, rfpower_list, RFPOWER_LIST_NUM);
    SetupMetaData.Tx_SerialPort_allowed_mask = HW_TX_SERIAL_PORT;
    SetupMetaData.Tx_SerialPort2_allowed_mask = HW_TX_SERIAL_PORT2;
    SetupMetaData.Tx_SerialBaudrate2_allowed_mask = (HW_TX_SERIAL_PORT2) ? UINT16_MAX : 0;
    SetupMetaData.Tx_Buzzer_allowed_mask = HW_TX_BUZZER;
    SetupMetaData.Tx_WiFiProt_allowed_mask = HW_TX_WIFI_PROTOCOL;

    power_optstr_from_rfpower_list(SetupMetaData.Rx_Power_optstr, rfpower_list, RFPOWER_LIST_NUM);
    SetupMetaData.Rx_SerialPort_allowed_mask = HW_RX_SERIAL_PORT;
    SetupMetaData.Rx_SerialOut2_allowed_mask = HW_RX_SERIAL_OUT2;

    // Tx: the receiver's come with its setup data
    SetupMetaData.rx_actual_power_dbm = INT8_MAX;
    SetupMetaData.rx_actual_diversity = DIVERSITY_NUM;
}


//-------------------------------------------------------
// Defaults
//-------------------------------------------------------

// each config has a phrase of its own, a sort of model match without doing anything for it. The last character also
// picks the WiFi channel the 2.4 GHz hops leave out: none with the first eight of these
void setup_default_bindphrase(char* const s, uint8_t config_id, const char* bindphrase_default)
{
    static const char last[] = "05afkpuz12";
    strcpy(s, bindphrase_default);
    if (config_id == 0 || config_id >= sizeof(last) - 1) return;
    s[5] = last[config_id];
    if (s[5] == bindphrase_default[5]) s[5] = bindphrase_char_step(s[5], 1);
}


void setup_default_tx(uint8_t config_id)
{
    tTxSetup* const tx = &Setup.Tx[config_id];
    tx->Power = SETUP_TX_POWER;
    tx->Diversity = SETUP_TX_DIVERSITY;
    tx->SerialPort = SETUP_TX_SERIAL_PORT;
    tx->SerialPort2 = SETUP_TX_SERIAL_PORT2;
    tx->SerialBaudrate = SETUP_TX_SERIAL_BAUDRATE;
    tx->SerialBaudrate2 = SERIAL_BAUDRATE_115200;
    tx->SendRadioStatus = SETUP_TX_SEND_RADIO_STATUS;
    tx->Buzzer = SETUP_TX_BUZZER;
    tx->MavlinkComponent = SETUP_TX_MAV_COMPONENT;
    tx->Downlink = TX_DOWNLINK_ON;
    tx->WifiProtocol = WIFI_PROTOCOL_UDP;
    tx->WifiChannel = WIFI_CHANNEL_6;
    tx->WifiPower = WIFI_POWER_MED;
}


void setup_default_rx(void)
{
    Setup.Rx.Power = SETUP_RX_POWER;
    Setup.Rx.Diversity = SETUP_RX_DIVERSITY;
    Setup.Rx.SerialPort = SETUP_RX_SERIAL_PORT;
    Setup.Rx.SerialBaudrate = SETUP_RX_SERIAL_BAUDRATE;
    Setup.Rx.SerialLinkMode = SETUP_RX_SERIAL_LINK_MODE;
    Setup.Rx.SendRadioStatus = SETUP_RX_SEND_RADIO_STATUS;
    Setup.Rx.MavlinkSystemID = SETUP_RX_MAVLINK_SYSTEM_ID;
    Setup.Rx.MavCoalesce = 1; // it drops nothing while the link keeps up
    Setup.Rx.Downlink = RX_DOWNLINK_AS_TX;
    Setup.Rx.SerialOut2 = RX_SERIAL_OUT2_OFF;
    Setup.Rx.SerialBaudrate2 = SERIAL_BAUDRATE_115200;
    Setup.Rx.Test = RX_TEST_OFF;
    Setup.Rx.Slot = 0;
    Setup.Rx.MavRound = 1; // only while the link is full, and by less than the sensors' noise
}


// after bad starts in a row: what may hang a start goes to its default, what the link or the other end of the serial
// needs to be found again stays
void setup_default_serial_side(uint8_t config_id)
{
#ifdef DEVICE_IS_TRANSMITTER
    tTxSetup tx = Setup.Tx[config_id];
    setup_default_tx(config_id);
    Setup.Tx[config_id].Power = tx.Power;
    Setup.Tx[config_id].SerialBaudrate = tx.SerialBaudrate;
    Setup.Tx[config_id].Downlink = tx.Downlink;
#else
    tRxSetup rx = Setup.Rx;
    setup_default_rx();
    Setup.Rx.Power = rx.Power;
    Setup.Rx.SerialBaudrate = rx.SerialBaudrate;
    Setup.Rx.Downlink = rx.Downlink;
    Setup.Rx.Slot = rx.Slot;
#endif
}


void setup_default(uint8_t config_id)
{
    tCommonSetup* const common = &Setup.Common[config_id];
    setup_default_bindphrase(common->BindPhrase, config_id, BIND_PHRASE);
    common->FrequencyBand = SETUP_RF_BAND;
    common->Mode = SETUP_MODE;
    common->Ortho = SETUP_RF_ORTHO;
    common->Privacy = SETUP_PRIVACY;
    common->Region = SETUP_REGION;
    common->DynPower = SETUP_DYN_POWER;
    common->RadioScheme = RADIO_SCHEME_AUTO;
    common->CustomFreqKHz = 869525; // the EU 500 mW channel, as its XLong
    common->CustomSpanKHz = 250;
    common->CustomLbt = 1;
    common->CustomPowerMaxDbm = 27;
    common->PeerRadioCount = 1;
    common->PeerRadioBands = 0;
    common->RxCount = 0; // one receiver
    common->RxNet = 0;
    common->Band2 = 0; // off

    setup_default_tx(config_id);
    setup_default_rx();
}


//-------------------------------------------------------
// Sanitize
//-------------------------------------------------------

// an option out of the range, or not among the allowed ones, becomes the default, or the first there is
uint8_t setup_option(uint8_t v, uint8_t num, uint8_t def, uint16_t allowed_mask)
{
    if (v < num && (allowed_mask & (1 << v))) return v;
    if (!allowed_mask || (allowed_mask & (1 << def))) return def;
    v = 0;
    while (!(allowed_mask & (1 << v))) v++;
    return v;
}

uint8_t setup_option(uint8_t v, uint8_t num, uint8_t def) { return (v < num) ? v : def; }

template<typename T> void setup_limit(T* const v, uint32_t min, uint32_t max, T def) { if (*v < min || *v > max) *v = def; }


// The modes and the antennas depend on the band, the bands on the region, and so on, so the order counts
void setup_sanitize_common(uint8_t config_id)
{
    tCommonSetup* const common = &Setup.Common[config_id];

    char bind_phrase[6+1];
    setup_default_bindphrase(bind_phrase, config_id, BIND_PHRASE);
    sanitize_bindphrase(common->BindPhrase, bind_phrase);

    common->DynPower = setup_option(common->DynPower, 2, SETUP_DYN_POWER);
    common->RadioScheme = setup_option(common->RadioScheme, RADIO_SCHEME_NUM, RADIO_SCHEME_AUTO, HW_RADIO_SCHEMES);
    common->RxCount = setup_option(common->RxCount, RX_SLOT_NUM, 0);
    common->RxNet = setup_option(common->RxNet, 2, 0);
    common->CustomLbt = setup_option(common->CustomLbt, 2, 1);
    setup_limit<uint8_t>(&common->PeerRadioCount, 1, 2, 1);
    setup_limit<uint32_t>(&common->CustomFreqKHz, 100000, 2500000, 869525);
    setup_limit<uint16_t>(&common->CustomSpanKHz, 25, UINT16_MAX, 250);
    setup_limit<uint8_t>(&common->CustomPowerMaxDbm, 0, 33, 27);

    //-- region, band

    common->Region = setup_option(common->Region, REGION_NUM, REGION_FREE, HW_REGIONS);
    if (common->Region == REGION_CUSTOM && common->FrequencyBand >= FREQUENCY_BAND_NUM) common->Region = REGION_FREE; // one plan, one band

    uint16_t bands = HW_BANDS;
    if (common->Region == REGION_EU) bands &= BAND_BIT(BAND_2P4_GHZ) | BAND_BIT(BAND_868_MHZ);
    common->FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)setup_option(common->FrequencyBand, SETUP_FREQUENCY_BAND_NUM, HW_BAND_DEFAULT, bands);
    SetupMetaData.FrequencyBand_allowed_mask = bands;

    uint32_t min_khz, max_khz;
    if (common->Region == REGION_CUSTOM && band_edges(common->FrequencyBand, &min_khz, &max_khz)) {
        if (plan_room(common->CustomFreqKHz, min_khz, max_khz) < 25 / 2) { // the plan is another band's: all of this one
            common->CustomFreqKHz = (min_khz + max_khz) / 2;
            common->CustomSpanKHz = UINT16_MAX;
        }
        uint32_t span_max = 2 * plan_room(common->CustomFreqKHz, min_khz, max_khz);
        if (common->CustomSpanKHz > span_max) common->CustomSpanKHz = span_max;
    }

    //-- mode: instead of one it cannot run the one auto starts from, which both ends pick alike

    uint16_t modes = mode_mask_for_setup(common);
    if (common->Mode < MODE_AUTO && !(modes & (1 << common->Mode)) && common->Mode != MODE_XLONG) { // not every chip has the EU's XLong
        common->Mode = mode_same_name(common->Mode);
    }
    common->Mode = setup_option(common->Mode, MODE_NUM, mode_auto_base(modes), modes);
    SetupMetaData.Mode_allowed_mask = modes;

    //-- ortho, privacy, diversity

    bool can_ortho = (common->FrequencyBand < FREQUENCY_BAND_NUM) && (HW_BANDS_ORTHO & (1 << common->FrequencyBand));
    SetupMetaData.Ortho_allowed_mask = (can_ortho) ? (1 << ORTHO_NUM) - 1 : 0;
    common->Ortho = setup_option(common->Ortho, ORTHO_NUM, ORTHO_NONE, SetupMetaData.Ortho_allowed_mask);
    common->Privacy = setup_option(common->Privacy, PRIVACY_NUM, PRIVACY_NONE, HW_PRIVACY);

    SetupMetaData.Tx_Diversity_allowed_mask = SetupMetaData.Rx_Diversity_allowed_mask = hw_diversity_options(common->FrequencyBand);

    // RF Band 2: Mode = auto may move the link to a second band, on radios that run both, with one receiver, a plan
    // of the region's own and no ortho (the plans and the ortho split are per band); only a band above RF Band, so the
    // link starts and meets again on RF Band, which a receiver that cannot run RF Band 2 is on too
    uint16_t bands2 = 0;
#if defined DEVICE_HAS_LR11xx || defined DEVICE_HAS_LR20xx
    bands2 = 0x01; // off
    if (common->Mode == MODE_AUTO && common->Region != REGION_CUSTOM && common->Ortho == ORTHO_NONE) {
        for (uint8_t b = 0; b < FREQUENCY_BAND_NUM; b++) {
            if ((bands & (1 << b)) && band_mhz(b) > band_mhz(common->FrequencyBand)) bands2 |= (1 << (b + 1));
        }
    }
#endif
    common->Band2 = setup_option(common->Band2, FREQUENCY_BAND_NUM + 1, 0, bands2);
    SetupMetaData.Band2_allowed_mask = bands2;

    memset(common->spare, 0xFF, sizeof(common->spare));
}


void setup_sanitize_tx(uint8_t config_id)
{
    tTxSetup* const tx = &Setup.Tx[config_id];

    tx->Power = setup_option(tx->Power, RFPOWER_LIST_NUM, (SETUP_TX_POWER < RFPOWER_LIST_NUM) ? SETUP_TX_POWER : RFPOWER_LIST_NUM - 1);
    tx->Diversity = setup_option(tx->Diversity, DIVERSITY_NUM, SETUP_TX_DIVERSITY, SetupMetaData.Tx_Diversity_allowed_mask);
    tx->SerialPort = setup_option(tx->SerialPort, TX_SERIAL_PORT_NUM, TX_SERIAL_PORT_SERIAL, HW_TX_SERIAL_PORT);
    tx->SerialPort2 = setup_option(tx->SerialPort2, TX_SERIAL_PORT2_NUM, TX_SERIAL_PORT2_NONE, HW_TX_SERIAL_PORT2);
    tx->SerialBaudrate = setup_option(tx->SerialBaudrate, TX_SERIAL_BAUDRATE_NUM, SETUP_TX_SERIAL_BAUDRATE);
    tx->SerialBaudrate2 = setup_option(tx->SerialBaudrate2, SERIAL_BAUDRATE_NUM, SERIAL_BAUDRATE_115200);
    tx->SendRadioStatus = setup_option(tx->SendRadioStatus, TX_SEND_RADIO_STATUS_NUM, SETUP_TX_SEND_RADIO_STATUS);
    tx->MavlinkComponent = setup_option(tx->MavlinkComponent, TX_MAVLINK_COMPONENT_NUM, SETUP_TX_MAV_COMPONENT);
    tx->Buzzer = setup_option(tx->Buzzer, BUZZER_NUM, BUZZER_OFF, HW_TX_BUZZER);
    tx->Downlink = setup_option(tx->Downlink, TX_DOWNLINK_NUM, TX_DOWNLINK_ON);

    // the two ports are never the same one, and with "com" or "usb" the CLI is on the serial port
    uint8_t taken = TX_SERIAL_PORT2_SERIAL;
    if (tx->SerialPort == TX_SERIAL_PORT_WIRELESS_BRIDGE) taken = TX_SERIAL_PORT2_WIRELESS_BRIDGE;
    if (tx->SerialPort == TX_SERIAL_PORT_SERIAL2) taken = TX_SERIAL_PORT2_SERIAL2;
    if (tx->SerialPort2 == taken) tx->SerialPort2 = TX_SERIAL_PORT2_NONE;

#ifdef USE_ESP_WIFI_BRIDGE_CONFIGURE
    tx->WifiProtocol = setup_option(tx->WifiProtocol, WIFI_PROTOCOL_NUM, WIFI_PROTOCOL_UDP, HW_TX_WIFI_PROTOCOL);
    tx->WifiChannel = setup_option(tx->WifiChannel, WIFI_CHANNEL_NUM, WIFI_CHANNEL_6);
    tx->WifiPower = setup_option(tx->WifiPower, WIFI_POWER_NUM, WIFI_POWER_MED);
#else
    tx->WifiProtocol = WIFI_PROTOCOL_UDP;
    tx->WifiChannel = WIFI_CHANNEL_6;
    tx->WifiPower = WIFI_POWER_MED;
#endif

    memset(tx->spare, 0xFF, sizeof(tx->spare));
}


void setup_sanitize_rx(void)
{
    tRxSetup* const rx = &Setup.Rx;

    rx->Power = setup_option(rx->Power, RFPOWER_LIST_NUM, (SETUP_RX_POWER < RFPOWER_LIST_NUM) ? SETUP_RX_POWER : RFPOWER_LIST_NUM - 1);
    rx->Diversity = setup_option(rx->Diversity, DIVERSITY_NUM, SETUP_RX_DIVERSITY, SetupMetaData.Rx_Diversity_allowed_mask);
    rx->SerialPort = setup_option(rx->SerialPort, RX_SERIAL_PORT_NUM, RX_SERIAL_PORT_SERIAL, HW_RX_SERIAL_PORT);
    rx->SerialBaudrate = setup_option(rx->SerialBaudrate, SERIAL_BAUDRATE_NUM, SETUP_RX_SERIAL_BAUDRATE);
    rx->SerialLinkMode = setup_option(rx->SerialLinkMode, SERIAL_LINK_MODE_NUM, SETUP_RX_SERIAL_LINK_MODE);
    if (SERIAL_LINK_MODE_IS_MSP(rx->SerialLinkMode) && RX_SERIAL_PORT_IS_CAN(rx->SerialPort)) rx->SerialPort = RX_SERIAL_PORT_SERIAL;
    rx->SendRadioStatus = setup_option(rx->SendRadioStatus, RX_SEND_RADIO_STATUS_NUM, SETUP_RX_SEND_RADIO_STATUS);
    rx->MavlinkSystemID = setup_option(rx->MavlinkSystemID, 5, SETUP_RX_MAVLINK_SYSTEM_ID);
    rx->MavCoalesce = setup_option(rx->MavCoalesce, 2, 1);
    rx->Downlink = setup_option(rx->Downlink, RX_DOWNLINK_NUM, RX_DOWNLINK_AS_TX);
    rx->SerialOut2 = setup_option(rx->SerialOut2, RX_SERIAL_OUT2_NUM, RX_SERIAL_OUT2_OFF, HW_RX_SERIAL_OUT2);
    // on the RX pin only with a transparent link: MAVLink and MSP need to hear the autopilot
    if (rx->SerialOut2 == RX_SERIAL_OUT2_TX_ON_RX_PIN && rx->SerialLinkMode != SERIAL_LINK_MODE_TRANSPARENT) rx->SerialOut2 = RX_SERIAL_OUT2_OFF;
    rx->SerialBaudrate2 = setup_option(rx->SerialBaudrate2, SERIAL_BAUDRATE_NUM, SERIAL_BAUDRATE_115200);
    rx->Test = setup_option(rx->Test, RX_TEST_NUM, RX_TEST_OFF);
    rx->Slot = setup_option(rx->Slot, RX_SLOT_NUM, 0);
    rx->MavRound = setup_option(rx->MavRound, 2, 1);

    memset(rx->spare, 0xFF, sizeof(rx->spare));
}


void setup_sanitize_config(uint8_t config_id)
{
    setup_sanitize_common(config_id);
    setup_sanitize_tx(config_id);
    setup_sanitize_rx();
    memset(Setup.spare, 0xFF, sizeof(Setup.spare));
    memset(Setup.spare1, 0xFF, sizeof(Setup.spare1));
}


// what a receiver takes over from the Tx
void setup_sanitize_rx_config(void)
{
    setup_sanitize_common(0);
    setup_sanitize_rx();
}


//-------------------------------------------------------
// Store
//-------------------------------------------------------

bool setup_store(void)
{
    return setup_storage_write(&Setup, sizeof(tSetup));
}


void setup_reload(void)
{
    if (!setup_storage_read(&Setup, sizeof(tSetup))) return;
    setup_sanitize_config(Config.ConfigId);
}


#include "tlrs_bind.h"

#ifdef DEVICE_IS_TRANSMITTER
#define SETUP_MARKER_NEW_STR  SETUP_MARKER_TX_STR
#else // DEVICE_IS_RECEIVER
#define SETUP_MARKER_NEW_STR  SETUP_MARKER_RX_STR
#endif


// from the storage, or the defaults where that has nothing of this layout; true: it has to be stored
bool setup_load(void)
{
    bool valid = setup_storage_read(&Setup, sizeof(tSetup)) && Setup.Layout == SETUPLAYOUT &&
                 (strncmp(Setup.MarkerStr, SETUP_MARKER_NEW_STR, 16) == 0 || strncmp(Setup.MarkerStr, SETUP_MARKER_OLD_STR, 16) == 0);
#ifdef SETUP_FORCE_COMMON_CONF
    valid = false;
#endif

    bool do_store = false;
    if (!valid) {
        // the 2.0 layout shares nothing with the 1.0 one; the bind phrase and the link key come from the image again
        memset((uint8_t*)&Setup, 0xFF, sizeof(tSetup));
        for (uint8_t id = 0; id < SETUP_CONFIG_NUM; id++) setup_default(id);
        Setup._ConfigId = 0;
        memset(Setup.LinkKey, 0, sizeof(Setup.LinkKey));
        Setup.OneWayCount = 0;
        Setup.Layout = SETUPLAYOUT;
        do_store = true;
    }
    if (Setup.Version != VERSION) {
        Setup.Version = VERSION;
        do_store = true;
    }
    if (strncmp(Setup.MarkerStr, SETUP_MARKER_NEW_STR, 16) != 0) {
        strbufstrcpy((char*)Setup.MarkerStr, SETUP_MARKER_NEW_STR, 16);
        strbufstrcpy((char*)Setup.MarkerEnd, SETUP_MARKEREND_STR, 6);
        do_store = true;
    }
    if (tlrs_bind_apply()) do_store = true;
#ifdef DEVICE_IS_TRANSMITTER
    if (Setup._ConfigId >= SETUP_CONFIG_NUM) Setup._ConfigId = 0;
#else
    Setup._ConfigId = 0;
#endif
    return do_store;
}


#endif // SETUP_H
