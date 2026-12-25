//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Setup and configuration list
//*******************************************************
#ifndef SETUP_LIST_H
#define SETUP_LIST_H
#pragma once


#include <stdint.h>
#include "hal/device_conf.h"
#include "setup.h"


//-------------------------------------------------------
// Setup parameter list
//-------------------------------------------------------
// allowed mask:
// 0           = option not available (do not display)
// one bit set = option not selectable (displayed, but maybe grayed out)
// this is not totally satisfying, since non-LIST options cannot be hidden

// common to Tx,Rx
#define SETUP_MSK_MODE                &SetupMetaData.Mode_allowed_mask // inferred from the hal
#define SETUP_MSK_RFBAND              &SetupMetaData.FrequencyBand_allowed_mask // inferred from the hal
#define SETUP_MSK_RFORTHO             &SetupMetaData.Ortho_allowed_mask // inferred from the hal
#define SETUP_MSK_PRIVACY             &SetupMetaData.Privacy_allowed_mask // inferred from the hal
#define SETUP_MSK_REGION              &SetupMetaData.Region_allowed_mask // inferred from the hal
#define SETUP_MSK_RADIO_SCHEME        &SetupMetaData.RadioScheme_allowed_mask // inferred from the hal
#define SETUP_MSK_BAND2               &SetupMetaData.Band2_allowed_mask // inferred from the hal and the other settings

// for Tx,Rx, options limited depending on hardware, implementation
#define SETUP_MSK_TX_DIVERSITY        &SetupMetaData.Tx_Diversity_allowed_mask // generated from the hal
#define SETUP_MSK_RX_DIVERSITY        &SetupMetaData.Rx_Diversity_allowed_mask // obtained from the receiver

// Tx only
#define SETUP_MSK_TX_SER_PORT         &SetupMetaData.Tx_SerialPort_allowed_mask // generated from the hal
#define SETUP_MSK_TX_SER_PORT2        &SetupMetaData.Tx_SerialPort2_allowed_mask // generated from the hal
#define SETUP_MSK_TX_SER_BAUDRATE2    &SetupMetaData.Tx_SerialBaudrate2_allowed_mask // generated from the hal
#define SETUP_MSK_TX_BUZZER           &SetupMetaData.Tx_Buzzer_allowed_mask // generated from the hal
#define SETUP_MSK_TX_WIFIPROT         &SetupMetaData.Tx_WiFiProt_allowed_mask // generated from the hal

// Rx only
#define SETUP_MSK_RX_SER_PORT         &SetupMetaData.Rx_SerialPort_allowed_mask // obtained from the receiver
#define SETUP_MSK_RX_SER_OUT2         &SetupMetaData.Rx_SerialOut2_allowed_mask // obtained from the receiver

// for Tx,Rx, option strings
#define SETUP_OPT_TX_POWER            SetupMetaData.Tx_Power_optstr // generated from the hal
#define SETUP_OPT_RX_POWER            SetupMetaData.Rx_Power_optstr // obtained from the receiver

#define SETUP_OPT_DIVERSITY           "enabled,antenna1,antenna2,r:en t:ant1,r:en t:ant2"
#define SETUP_OPT_DIVERSITY_CLI       "enabled,antenna1,antenna2,r:en. t:ant1,r:en. t:ant2" // used in cli
#define SETUP_OPT_DIVERSITY_DISP      "enabled,antenna1,antenna2,ren ta1,ren ta2" // used in display, 7 chars max

#define SETUP_OPT_TX_SERIAL_BAUDRATE  "57600,115200,230400,auto"
#define SETUP_OPT_TX_SERIAL_BAUDRATE2 "57600,115200,230400"
#define SETUP_OPT_RX_SERIAL_BAUDRATE  "57600,115200,230400"

#define SETUP_OPT_SERIAL_LINK_MODE       "transp.,mavlink,mavlinkX,mspX"
#define SETUP_OPT_SERIAL_LINK_MODE_DISP  "transp.,mavlink,mavlnkX,mspX"

// in the order of MODE_ENUM; two share a name where no band and region offers both: 2.4 GHz has its Fast and the bands
// below 1 GHz theirs, the EU has its own Long and XLong
#define SETUP_OPT_MODE                "Turbo+,Turbo,Fast+,Fast,Fast,Medium,Long,Long 7x,Long,Long+,XLong,XLong,Auto" // used below in LIST_COMMON, also in cli
#define SETUP_OPT_MODE_DISP           "Turbo+,Turbo,Fast+,Fast,Fast,Medium,Long,Long7x,Long,Long+,XLong,XLong,Auto" // used in display, 7 chars max, better 6 chars

#define SETUP_OPT_RFBAND              "2.4,915 US,868,433,430 ham,866 IN,915+2.4,868+2.4" // used below in LIST_COMMON
#define SETUP_OPT_RF_BAND_CLI         "2.4 GHz,915 MHz US,868 MHz,433 MHz,430 MHz ham,866 MHz India,915 MHz + 2.4 GHz,868 MHz + 2.4 GHz" // used in cli
#define SETUP_OPT_RF_BAND_DISP        "2.4 GHz,915 US,868 MHz,433 MHz,430 ham,866 IN,915+2.4,868+2.4" // used in display, 7 chars max

#define SETUP_OPT_RADIO_SCHEME        "auto,single,dual redund,dual bonded,dual band"
#define SETUP_OPT_RADIO_SCHEME_DISP   "auto,single,redund,bonded,bands" // used in display, 7 chars max

#define SETUP_OPT_TX_SER_PORT         "serial,wbridge,serial2,com,usb"
#define SETUP_OPT_TX_SER_PORT_DISP    "serial,wbridge,serial2,com,usb"
#define SETUP_OPT_TX_SER_PORT2        "none,serial,wbridge,serial2"
#define SETUP_OPT_TX_SER_PORT2_DISP   "none,serial,wbridge,serial2"

#define SETUP_OPT_RX_SER_OUT2         "off,tx on rx pin,serial 1"
#define SETUP_OPT_RX_SER_OUT2_DISP    "off,rx pin,serial1"
#define SETUP_OPT_RX_TEST             "off,loopback"
#define SETUP_OPT_RX_TEST_DISP        "off,loop"

#define MSK_ALL                       nullptr // is converted to UINT16_MAX



#define PARAM_INDEX_MODE              1 // needed for display


// Tx parameters must begin with "Tx "
// Rx parameters must begin with "Rx "; Rx Count is common all the same: see setup_param_is_rx() and the tool's paramGroup()
// a parameter name is limited to 16 chars max
// a LIST can have only 16 options at most
// a LIST option string list is limited to 67 chars max
// a LIST option string should not exceed 10 chars
#define SETUP_PARAMETER_LIST_COMMON_BINDPHRASE \
  X( Setup.Common[0].BindPhrase[0], STR6, "Bind Phrase",      "BIND_PHRASE",      0,0,0,"", "", 0)

#define SETUP_PARAMETER_LIST_COMMON_FURTHER \
  X( Setup.Common[0].Mode,          LIST, "Mode",             "MODE",             0,0,0,"", SETUP_OPT_MODE, SETUP_MSK_MODE )\
  X( Setup.Common[0].FrequencyBand, LIST, "RF Band",          "RF_BAND",          0,0,0,"", SETUP_OPT_RFBAND, SETUP_MSK_RFBAND )\
  X( Setup.Common[0].Ortho,         LIST, "RF Ortho",         "RF_ORTHO",         0,0,0,"", "off,1/3,2/3,3/3", SETUP_MSK_RFORTHO ) \
  X( Setup.Common[0].Privacy,       LIST, "Privacy",          "PRIVACY",          0,0,0,"", "off,signed,light,strong,max", SETUP_MSK_PRIVACY )\
  X( Setup.Common[0].Region,        LIST, "Region",           "REGION",           0,0,0,"", "free,EU,custom", SETUP_MSK_REGION )\
  X( Setup.Common[0].DynPower,      LIST, "Dyn Power",        "DYN_POWER",        0,0,0,"", "off,on", MSK_ALL )\
  X( Setup.Common[0].RadioScheme,   LIST, "Radio Scheme",     "RADIO_SCHEME",     0,0,0,"", SETUP_OPT_RADIO_SCHEME, SETUP_MSK_RADIO_SCHEME )\
  X( Setup.Common[0].RxCount,       LIST, "Rx Count",         "RX_COUNT",         0,0,0,"", "1,2,3,4", MSK_ALL )\
  X( Setup.Common[0].Band2,         LIST, "RF Band 2",        "RF_BAND_2",        0,0,0,"", "off,2.4,915 US,868,433,430 ham,866 IN", SETUP_MSK_BAND2 )

#define SETUP_PARAMETER_LIST_TX_MAIN \
  X( Setup.Tx[0].Power,             LIST, "Tx Power",         "TX_POWER",         0,0,0,"", SETUP_OPT_TX_POWER, MSK_ALL )\
  X( Setup.Tx[0].Diversity,         LIST, "Tx Diversity",     "TX_DIVERSITY",     0,0,0,"", SETUP_OPT_DIVERSITY, SETUP_MSK_TX_DIVERSITY )\
  X( Setup.Tx[0].SerialPort,        LIST, "Tx Ser Port",      "TX_SER_PORT",      0,0,0,"", SETUP_OPT_TX_SER_PORT, SETUP_MSK_TX_SER_PORT )\
  X( Setup.Tx[0].SerialBaudrate,    LIST, "Tx Ser Baudrate",  "TX_SER_BAUD",      0,0,0,"", SETUP_OPT_TX_SERIAL_BAUDRATE, MSK_ALL )\
  X( Setup.Tx[0].SerialPort2,       LIST, "Tx Ser Port2",     "TX_SER_PORT2",     0,0,0,"", SETUP_OPT_TX_SER_PORT2, SETUP_MSK_TX_SER_PORT2 )\
  X( Setup.Tx[0].SerialBaudrate2,   LIST, "Tx Ser Baudrate2", "TX_SER_BAUD2",     0,0,0,"", SETUP_OPT_TX_SERIAL_BAUDRATE2, SETUP_MSK_TX_SER_BAUDRATE2 )\
  X( Setup.Tx[0].SendRadioStatus,   LIST, "Tx Snd RadioStat", "TX_SND_RADIOSTAT", 0,0,0,"", "off,1 Hz", MSK_ALL )\
  X( Setup.Tx[0].MavlinkComponent,  LIST, "Tx Mav Component", "TX_MAV_COMPONENT", 0,0,0,"", "off,enabled", MSK_ALL )\
  X( Setup.Tx[0].Buzzer,            LIST, "Tx Buzzer",        "TX_BUZZER",        0,0,0,"", "off,LP,rxLQ", SETUP_MSK_TX_BUZZER )\
  X( Setup.Tx[0].Downlink,          LIST, "Tx Downlink",      "TX_DOWNLINK",      0,0,0,"", "on,off", MSK_ALL )

#define SETUP_PARAMETER_LIST_TX_ESP_WIFI_BRIDGE \
  X( Setup.Tx[0].WifiProtocol,      LIST, "Tx Wifi Protocol", "TX_WIFI_PROT",     0,0,0,"", "TCP,UDP,BT,UDP STA,BLE,ESPNOW", SETUP_MSK_TX_WIFIPROT )\
  X( Setup.Tx[0].WifiChannel,       LIST, "Tx Wifi Channel",  "TX_WIFI_CHANNEL",  0,0,0,"", "1,6,11,13", MSK_ALL )\
  X( Setup.Tx[0].WifiPower,         LIST, "Tx Wifi Power",    "TX_WIFI_POWER",    0,0,0,"", "low,med,max", MSK_ALL )

#if defined USE_ESP_WIFI_BRIDGE_CONFIGURE
#define SETUP_PARAMETER_LIST_TX  SETUP_PARAMETER_LIST_TX_MAIN  SETUP_PARAMETER_LIST_TX_ESP_WIFI_BRIDGE
#else
#define SETUP_PARAMETER_LIST_TX  SETUP_PARAMETER_LIST_TX_MAIN
#endif

#define SETUP_PARAMETER_LIST_RX \
  X( Setup.Rx.Power,                LIST, "Rx Power",         "RX_POWER",         0,0,0,"", SETUP_OPT_RX_POWER, MSK_ALL )\
  X( Setup.Rx.Diversity,            LIST, "Rx Diversity",     "RX_DIVERSITY",     0,0,0,"", SETUP_OPT_DIVERSITY, SETUP_MSK_RX_DIVERSITY )\
  X( Setup.Rx.SerialPort,           LIST, "Rx Ser Port",      "RX_SER_PORT",      0,0,0,"", "serial,can,canfd,usb", SETUP_MSK_RX_SER_PORT )\
  X( Setup.Rx.SerialBaudrate,       LIST, "Rx Ser Baudrate",  "RX_SER_BAUD",      0,0,0,"", SETUP_OPT_RX_SERIAL_BAUDRATE, MSK_ALL )\
  X( Setup.Rx.SerialLinkMode,       LIST, "Rx Ser Link Mode", "RX_SER_LNK_MODE",  0,0,0,"", SETUP_OPT_SERIAL_LINK_MODE, MSK_ALL )\
  X( Setup.Rx.MavlinkSystemID,      LIST, "Rx Mav System ID", "RX_MAV_SYSTEM_ID", 0,0,0,"", "51,52,53,54,55", MSK_ALL )\
  X( Setup.Rx.SendRadioStatus,      LIST, "Rx Snd RadioStat", "RX_SND_RADIOSTAT", 0,0,0,"", "off,ardu_1,meth_b,auto", MSK_ALL )\
  X( Setup.Rx.MavCoalesce,          LIST, "Rx Mav Coalesce",  "RX_MAV_COALESCE",  0,0,0,"", "off,auto", MSK_ALL )\
  X( Setup.Rx.Downlink,             LIST, "Rx Downlink",      "RX_DOWNLINK",      0,0,0,"", "as Tx,off", MSK_ALL )\
  X( Setup.Rx.SerialOut2,           LIST, "Rx Ser Out2",      "RX_SER_OUT2",      0,0,0,"", SETUP_OPT_RX_SER_OUT2, SETUP_MSK_RX_SER_OUT2 )\
  X( Setup.Rx.SerialBaudrate2,      LIST, "Rx Ser Baudrate2", "RX_SER_BAUD2",     0,0,0,"", SETUP_OPT_RX_SERIAL_BAUDRATE, SETUP_MSK_RX_SER_OUT2 )\
  X( Setup.Rx.Test,                 LIST, "Rx Test",          "RX_TEST",          0,0,0,"", SETUP_OPT_RX_TEST, MSK_ALL )\
  X( Setup.Rx.Slot,                 LIST, "Rx Slot",          "RX_SLOT",          0,0,0,"", "0,1,2,3", MSK_ALL )


#endif // SETUP_LIST_H
