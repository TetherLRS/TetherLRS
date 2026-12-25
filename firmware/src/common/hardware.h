//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What this hardware runs: its radios, its bands, the modes on each
//*******************************************************
// The setup's options come from here, and what one end tells the other about itself.
#ifndef HARDWARE_H
#define HARDWARE_H
#pragma once


#include <inttypes.h>
#include "hal/hal.h"
#include "setup_types.h"
#include "modes.h"


// two different radios, each with a band of its own
#if defined DEVICE_HAS_DUAL_SX126x_SX128x || defined DEVICE_HAS_DUAL_SX126x_SX126x
  #define DEVICE_HAS_RADIO_PER_BAND
#endif


// the EU region needs an instantaneous RSSI read for listen before talk, and one band at a time
#if !defined DEVICE_HAS_SX127x && !defined DEVICE_HAS_RADIO_PER_BAND
  #define USE_REGION_EU
#endif


//-- radios

// on one band, which two radios can share between them
#if defined USE_SX2 && !defined DEVICE_HAS_RADIO_PER_BAND
const uint8_t HW_RADIO_COUNT = 2;
#else
const uint8_t HW_RADIO_COUNT = 1;
#endif


#ifdef USE_SX2
inline tIfTwoRadios::operator bool() const { return on; }
#else
inline tIfTwoRadios::operator bool() const { return false; }
#endif


//-- bands, a bit per SETUP_FREQUENCY_BAND_ENUM

#define BAND_BIT(band)  (1 << SETUP_FREQUENCY_##band)

const uint8_t HW_RADIO_BANDS = 0 // what its radios run in
#ifdef FREQUENCY_BAND_2P4_GHZ
    | BAND_BIT(BAND_2P4_GHZ)
#endif
#ifdef FREQUENCY_BAND_915_MHZ_FCC
    | BAND_BIT(BAND_915_MHZ_FCC)
#endif
#ifdef FREQUENCY_BAND_868_MHZ
    | BAND_BIT(BAND_868_MHZ)
#endif
#ifdef FREQUENCY_BAND_433_MHZ
    | BAND_BIT(BAND_433_MHZ)
#endif
#ifdef FREQUENCY_BAND_70_CM_HAM
    | BAND_BIT(BAND_70_CM_HAM)
#endif
#ifdef FREQUENCY_BAND_866_MHZ_IN
    | BAND_BIT(BAND_866_MHZ_IN)
#endif
;
static_assert(HW_RADIO_BANDS != 0, "no frequency band");

// the EU's rules count the time on the air on 868 MHz only, see regulatory.h
#ifdef USE_REGION_EU
const bool HW_REGION_EU_868 = (HW_RADIO_BANDS & BAND_BIT(BAND_868_MHZ)) != 0;
#else
const bool HW_REGION_EU_868 = false;
#endif

// two radios can be on two bands at once: each has its own, or its chip runs both
#ifdef USE_SX2
const bool HW_HAS_2P4 = (HW_RADIO_BANDS & BAND_BIT(BAND_2P4_GHZ)) != 0;
const uint8_t HW_DUAL_BANDS =
    ((HW_HAS_2P4 && (HW_RADIO_BANDS & BAND_BIT(BAND_915_MHZ_FCC))) ? BAND_BIT(DUAL_BAND_915_MHZ_2P4_GHZ) : 0) |
    ((HW_HAS_2P4 && (HW_RADIO_BANDS & BAND_BIT(BAND_868_MHZ))) ? BAND_BIT(DUAL_BAND_868_MHZ_2P4_GHZ) : 0);
#else
const uint8_t HW_DUAL_BANDS = 0;
#endif

#if defined DEVICE_HAS_DUAL_SX126x_SX126x
const uint16_t HW_BANDS = HW_RADIO_BANDS & ~BAND_BIT(BAND_433_MHZ); // 433 MHz goes along with either
#else
const uint16_t HW_BANDS = HW_RADIO_BANDS | HW_DUAL_BANDS;
#endif

// where a new device starts: 868 MHz, else 433 MHz, else what it has
const uint8_t HW_BAND_DEFAULT = (HW_BANDS & BAND_BIT(BAND_868_MHZ)) ? SETUP_FREQUENCY_BAND_868_MHZ : SETUP_FREQUENCY_BAND_433_MHZ;


//-- modes, a bit per MODE_ENUM

#define MODE_BIT(mode)  (1 << MODE_##mode)

#if defined DEVICE_HAS_LR20xx
  #define HW_MODES_2P4      (MODE_BIT(TURBO_PLUS) | MODE_BIT(TURBO) | MODE_BIT(FAST_PLUS) | MODE_BIT(FAST) | MODE_BIT(MEDIUM) | MODE_BIT(LONG))
#elif defined DEVICE_HAS_SX128x || defined DEVICE_HAS_DUAL_SX126x_SX128x
  #define HW_MODES_2P4      (MODE_BIT(TURBO_PLUS) | MODE_BIT(TURBO) | MODE_BIT(FAST) | MODE_BIT(MEDIUM) | MODE_BIT(LONG))
#elif defined DEVICE_HAS_LR11xx
  #define HW_MODES_2P4      (MODE_BIT(FAST_PLUS) | MODE_BIT(FAST) | MODE_BIT(MEDIUM) | MODE_BIT(LONG))
#else
  #define HW_MODES_2P4      0
#endif

#if defined DEVICE_HAS_LR11xx || defined DEVICE_HAS_LR20xx
  #define HW_MODES_SUB_GHZ  (MODE_BIT(FAST_PLUS) | MODE_BIT(FAST_FSK) | MODE_BIT(MEDIUM) | MODE_BIT(LONG) | MODE_BIT(LONG_PLUS) | MODE_BIT(XLONG) | MODE_BIT(LONG_7X))
#elif defined DEVICE_HAS_SX126x || defined DEVICE_HAS_DUAL_SX126x_SX128x
  #define HW_MODES_SUB_GHZ  (MODE_BIT(FAST_PLUS) | MODE_BIT(FAST_FSK) | MODE_BIT(MEDIUM) | MODE_BIT(LONG) | MODE_BIT(LONG_PLUS) | MODE_BIT(XLONG))
#elif defined DEVICE_HAS_DUAL_SX126x_SX126x
  #define HW_MODES_SUB_GHZ  (MODE_BIT(MEDIUM) | MODE_BIT(LONG))
#elif defined DEVICE_HAS_SX127x
  #define HW_MODES_SUB_GHZ  MODE_BIT(LONG_7X)
#else
  #define HW_MODES_SUB_GHZ  0
#endif

// in the EU the 868 MHz on-time limits leave only Fast and the two modes made for them, which elsewhere have better
// ones beside them: the other Long and XLong carry more
#if defined DEVICE_HAS_LR11xx
  #define HW_MODES_EU_868   (MODE_BIT(FAST_FSK) | MODE_BIT(LONG_EU) | MODE_BIT(XLONG_EU))
#else
  #define HW_MODES_EU_868   (MODE_BIT(FAST_FSK) | MODE_BIT(LONG_EU))
#endif


// without auto, which is a choice among these; in a custom plan those it is wide enough for, or the narrowest
uint16_t mode_mask_for_band(uint8_t band, uint8_t region, uint16_t custom_span_khz = UINT16_MAX)
{
    if (band >= FREQUENCY_BAND_NUM) { // dual band: Fast is LoRa on 2.4 GHz and FSK below 1 GHz
        return MODE_BIT(MEDIUM) | MODE_BIT(LONG) | MODE_BIT(FAST_FSK) | (HW_MODES_2P4 & HW_MODES_SUB_GHZ & MODE_BIT(FAST_PLUS));
    }
    if (band == SETUP_FREQUENCY_BAND_868_MHZ && region == REGION_EU) return HW_MODES_EU_868;
    bool is_2p4 = (band == SETUP_FREQUENCY_BAND_2P4_GHZ);
    uint16_t modes = (is_2p4) ? HW_MODES_2P4 : HW_MODES_SUB_GHZ;
    if (region != REGION_CUSTOM) return modes;

    uint16_t limit = UINT16_MAX;
    for (uint8_t m = 0; m < MODE_AUTO; m++) if (modes & (1 << m)) limit = MIN(limit, mode_radio(m, is_2p4)->bw_khz);
    limit = MAX(limit, custom_span_khz);
    for (uint8_t m = 0; m < MODE_AUTO; m++) if (mode_radio(m, is_2p4)->bw_khz > limit) modes &= ~(1 << m);
    return modes;
}


// with auto, which needs two to choose from, and one receiver, as a change restarts the link
uint16_t mode_mask_for_setup(const tCommonSetup* const common)
{
    uint16_t modes = mode_mask_for_band(common->FrequencyBand, common->Region, common->CustomSpanKHz);
    return ((modes & (modes - 1)) && common->RxCount == 0) ? modes | MODE_BIT(AUTO) : modes;
}


//-- the other settings' options, a bit each; 0: not on this hardware, the setting is not shown

// a radio per band: the band says which
uint16_t hw_diversity_options(uint8_t band)
{
    if (band >= FREQUENCY_BAND_NUM) return (1 << DIVERSITY_DEFAULT);
#if defined DEVICE_HAS_DUAL_SX126x_SX126x
    return (1 << DIVERSITY_DEFAULT);
#elif defined DEVICE_HAS_DUAL_SX126x_SX128x
    return (band == SETUP_FREQUENCY_BAND_2P4_GHZ) ? (1 << DIVERSITY_ANTENNA2) : (1 << DIVERSITY_ANTENNA1);
#elif defined DEVICE_HAS_DIVERSITY
    return (1 << DIVERSITY_NUM) - 1;
#elif defined DEVICE_HAS_DIVERSITY_SINGLE_SPI
    return ((1 << DIVERSITY_NUM) - 1) & ~(1 << DIVERSITY_ANTENNA2);
#else
    return (1 << DIVERSITY_ANTENNA1);
#endif
}

// Ortho splits the channels in three, which the narrow bands have too few of
const uint8_t HW_BANDS_ORTHO = BAND_BIT(BAND_2P4_GHZ) | BAND_BIT(BAND_915_MHZ_FCC) | BAND_BIT(BAND_70_CM_HAM);

#if defined DEVICE_IS_TRANSMITTER && !(defined STM32G4 || defined ESP32) // it draws the keys' randoms
const uint16_t HW_PRIVACY = 0;
#else
const uint16_t HW_PRIVACY = (1 << PRIVACY_NUM) - 1;
#endif

#if defined DEVICE_HAS_NO_RELAY && defined DEVICE_IS_RECEIVER
#error a receiver has to know the frames of any Tx
#endif
#ifdef DEVICE_HAS_NO_RELAY
const uint16_t HW_RELAY = 0;
#else
const uint16_t HW_RELAY = 0x03; // off, auto
#endif

#if defined DEVICE_HAS_RADIO_PER_BAND
const uint16_t HW_RADIO_SCHEMES = (1 << RADIO_SCHEME_AUTO) | (1 << RADIO_SCHEME_SINGLE) | (1 << RADIO_SCHEME_DUAL_BAND);
#elif defined USE_SX2
const uint16_t HW_RADIO_SCHEMES = (1 << RADIO_SCHEME_AUTO) | (1 << RADIO_SCHEME_SINGLE) | (1 << RADIO_SCHEME_DUAL_REDUNDANT) | (1 << RADIO_SCHEME_DUAL_BONDED);
#else
const uint16_t HW_RADIO_SCHEMES = (1 << RADIO_SCHEME_AUTO) | (1 << RADIO_SCHEME_SINGLE);
#endif

const uint16_t HW_REGIONS = (1 << REGION_FREE)
#ifndef DEVICE_HAS_DUAL_SX126x_SX126x // its two bands are always on, and a plan is for one
    | (1 << REGION_CUSTOM)
#endif
#ifdef USE_REGION_EU // elsewhere a custom plan cannot listen before it talks
    | (1 << REGION_EU)
#endif
;

const uint16_t HW_TX_SERIAL_PORT = 0
#ifdef USE_SERIAL
    | (1 << TX_SERIAL_PORT_SERIAL)
#endif
#ifdef USE_WIRELESS_BRIDGE
    | (1 << TX_SERIAL_PORT_WIRELESS_BRIDGE)
#endif
#ifdef DEVICE_HAS_SERIAL2 // USE_SERIAL2 is that or the wireless bridge
    | (1 << TX_SERIAL_PORT_SERIAL2)
#endif
#ifdef USE_COM
    | (1 << TX_SERIAL_PORT_COM)
#endif
#ifdef DEVICE_HAS_USB_CDC
    | (1 << TX_SERIAL_PORT_USB)
#endif
;

#if (defined STM32G4 || defined ESP32) && defined USE_SERIAL && defined USE_SERIAL2 // a fast processor and two ports
const uint16_t HW_TX_SERIAL_PORT2 = (1 << TX_SERIAL_PORT2_NONE) | (1 << TX_SERIAL_PORT2_SERIAL)
#ifdef USE_WIRELESS_BRIDGE
    | (1 << TX_SERIAL_PORT2_WIRELESS_BRIDGE)
#endif
#ifdef DEVICE_HAS_SERIAL2
    | (1 << TX_SERIAL_PORT2_SERIAL2)
#endif
;
#else
const uint16_t HW_TX_SERIAL_PORT2 = 0;
#endif

#ifdef DEVICE_HAS_BUZZER
const uint16_t HW_TX_BUZZER = (1 << BUZZER_NUM) - 1;
#else
const uint16_t HW_TX_BUZZER = 0;
#endif

#if defined DEVICE_HAS_ESP_WIFI_BRIDGE_ESP8266
const uint16_t HW_TX_WIFI_PROTOCOL = ((1 << WIFI_PROTOCOL_NUM) - 1) & ~((1 << WIFI_PROTOCOL_BT) | (1 << WIFI_PROTOCOL_BLE));
#elif defined DEVICE_HAS_ESP_WIFI_BRIDGE_ESP32C3
const uint16_t HW_TX_WIFI_PROTOCOL = ((1 << WIFI_PROTOCOL_NUM) - 1) & ~(1 << WIFI_PROTOCOL_BT); // no classic Bluetooth
#else // ESP32
const uint16_t HW_TX_WIFI_PROTOCOL = (1 << WIFI_PROTOCOL_NUM) - 1;
#endif

const uint16_t HW_RX_SERIAL_PORT = 0
#ifdef USE_SERIAL
    | (1 << RX_SERIAL_PORT_SERIAL)
#endif
#if defined DEVICE_HAS_DRONECAN || defined DEVICE_HAS_DRONECAN_FD
    | (1 << RX_SERIAL_PORT_CAN)
#endif
#ifdef DEVICE_HAS_DRONECAN_FD
    | (1 << RX_SERIAL_PORT_CANFD)
#endif
#ifdef DEVICE_HAS_USB_CDC
    | (1 << RX_SERIAL_PORT_USB)
#endif
;

#if (defined ESP32 && defined USE_SERIAL) || defined USE_SERIAL_OUT2
const uint16_t HW_RX_SERIAL_OUT2 = (1 << RX_SERIAL_OUT2_OFF)
#if defined ESP32 && defined USE_SERIAL // any pin is a UART TX there
    | (1 << RX_SERIAL_OUT2_TX_ON_RX_PIN)
#endif
#ifdef USE_SERIAL_OUT2 // a pad, where the layout has one
    | (1 << RX_SERIAL_OUT2_SERIAL1)
#endif
;
#else
const uint16_t HW_RX_SERIAL_OUT2 = 0;
#endif


#endif // HARDWARE_H
