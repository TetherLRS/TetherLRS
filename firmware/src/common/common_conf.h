//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// common config
//*******************************************************
#ifndef COMMON_CONFIG_H
#define COMMON_CONFIG_H
#pragma once


// TetherLRS: major * 10000 + minor * 100 + patch; a patch of 51 to 63 is release candidate 1 to 13 of major.minor
// (version_to_str), so the 6 bits the link carries it in show it as such on the other end too
#define VERSION             20000 // leading zero makes it octal!
#define VERSIONONLYSTR      "v2.0-dev"
#define SETUPLAYOUT         20000 // this should be changed then Setup struct and/or serial changes

// Note: The setup layout version does not need to be changed when parameter option lists
// are merely extended. This is handled gracefully by sanitize.


//-------------------------------------------------------
// Selectable System Configs
//-------------------------------------------------------
// user can modify them to their liking

// un-comment to enable Rx module to go into bind mode after power up
//#define RX_BIND_MODE_AFTER_POWERUP


// Development features. Note: They are offered for testing, but they are not for production
//currently none


//-------------------------------------------------------
// Setup
//-------------------------------------------------------
// these defines determine the default values for the setup parameters
// user can modify them to their liking

// un-comment to force setup to the below defines, else setup is taken from EEPROM
//#define SETUP_FORCE_COMMON_CONF


#define CPOWER                          RFPOWER_DEFAULT
//#define CPOWER                          0 // 0: minimum power, 255: maximum power

#define DIVERSITY                       0


#define SETUP_TX_SERIAL_PORT            0 // 0: serial port, 1: wbridge (BT/ESP) port, 2: serial2, 3: com
#define SETUP_TX_SERIAL_PORT2           0 // 0: none, 1: serial port, 2: wbridge (BT/ESP) port, 3: serial2


#define SETUP_TX_SERIAL_BAUDRATE        3 // 0: 57600, 1: 115200, 2: 230400, 3: auto

#define SETUP_TX_POWER                  CPOWER

#define SETUP_TX_DIVERSITY              DIVERSITY // 0: default, 1: ANTENNA 1 if diversity available, 2: ANTENNA 2 if diversity available

#define SETUP_TX_SEND_RADIO_STATUS      1 // 0: off, 1: 1 Hz
#define SETUP_TX_MAV_COMPONENT          1 // 0: off, 1: enabled

#define SETUP_TX_BUZZER                 0 // 0: off, 1: LP, 2: rxLQ


#define SETUP_RX_SERIAL_PORT            0 // 0: serial, 1: can, 2: canfd

#define SETUP_RX_SERIAL_BAUDRATE        1 // 0: 57600, 1: 115200, 2: 230400 (TetherLRS: 115200 carries every mode)

#define SETUP_RX_POWER                  CPOWER

#define SETUP_RX_DIVERSITY              DIVERSITY // 0: default, 1: ANTENNA 1 if diversity available, 2: ANTENNA 2 if diversity available

#define SETUP_RX_SERIAL_LINK_MODE       0 // 0: transparent, 1: mavlink, 2: mavlinkX, 3: mspX

#define SETUP_RX_MAVLINK_SYSTEM_ID      0 // 0: 51, 1: 52, 2: 53, 3: 54, 4: 55  // SiK uses 51, 68
#define SETUP_RX_SEND_RADIO_STATUS      3 // 0: off, 1: ardu_1, 2: px4 aka "brad", 3: auto


#define BIND_PHRASE                     "tlrs.0" // string of 6 characters, allowed are 'a'-'z','0'-'9','_','-','#','.'

#define SETUP_MODE                      MODE_AUTO // where the board has two to choose from, or the one it has

#define SETUP_RF_BAND                   SETUP_FREQUENCY_BAND_868_MHZ // where the board has it, or the first it has

#define SETUP_RF_ORTHO                  0 // 0: off, 1: 1/3, 2: 2/3, 3: 3/3
#define SETUP_PRIVACY                   0 // PRIVACY_ENUM
#define SETUP_REGION                    0 // 0: free, 1: EU
#define SETUP_DYN_POWER                 1 // 0: off, 1: on, the power setting is then the ceiling


//-------------------------------------------------------
// User-adjustable System Configs
//-------------------------------------------------------

#define RX_DRONECAN_PREFERRED_NODE_ID   68


//-------------------------------------------------------
// System Configs
//-------------------------------------------------------
// sets various internal values
// user must not modify

#define FRAME_TX_RX_LEN                 91 // half a cycle: the longest frame while both ends have data; every bind frame
#ifdef DEVICE_HAS_SX127x // every frame of its mode has the same length
#define FRAME_LEN_MAX                   FRAME_TX_RX_LEN
#else
#define FRAME_LEN_MAX                   173 // a cycle's 182 bytes less an answer without data
#endif
#define FRAME_HALF_LEN_MAX              127 // the fastest mode's half, see mode_table
#define RX_SLOT_NUM                     4 // receivers one Tx can serve, a reply slot each
#define BIND_SLOT_KEEP                  0xFF // a bind that leaves the receiver its own slot
#define RX_ANSWER_US                    500 // from the end of a frame until the answer goes, which is made meanwhile: the Tx listens by then
#define RX_LATE_US                      500 // with those, how late a frame may end before the receiver takes it for missed
#define TX_JITTER_US                    2000 // the Tx may send so much late, else it holds the frame back
#define RX_SLOT_GUARD_US                2000 // between one reply and the next: the Tx re-arms, the Rx listens before talk
#define BOND_LANE_LQ_MIN                70 // bonded radios: a lane under this for BOND_SINGLE_AFTER_S puts one frame on both
#define BOND_SINGLE_AFTER_S             2
#define BOND_LOST_MS                    200 // a lane that brings nothing for so long, and for BOND_LOST_CYCLES, does it at once
#define BOND_LOST_CYCLES                8
#define BOND_WELL_CYCLES                8 // at the start so many good ones in a row are enough for two lanes
#define BOND_LANES_LQ_MIN               95 // both antennas above this for BOND_LANES_AFTER_S bring the two lanes back
#define BOND_LANES_AFTER_S              10
#define BOND_GRACE_S                    3 // seconds after a connect before the lanes are judged
#define MODE_AUTO_TURN_S                3 // Mode = auto without a link: so long at the meeting point, then elsewhere, see link_move.h
#define MODE_AUTO_TURN_FRAMES           20 // and at least so many frames, in the EU's XLong 11 s: time to connect in each

#define CONNECT_TMO_MS                  1250 // time to disconnect

#define CONNECT_SYNC_CNT                5 // number of packets to connect

#define ONE_WAY_TRIES                   3 // Downlink off: the last data goes out so often while there is no newer data
#define ONE_WAY_STARTUP_CYCLES          16 // and with a privacy level the keys, for a receiver that has just been switched on; also where it waits for them


#define TX_SERIAL_BAUDRATE              115200 // will be overwritten by setup
#ifdef STM32F1 // the RAM is short
  #define TX_SERIAL_TXBUFSIZE           512
#else
  #define TX_SERIAL_TXBUFSIZE           1024 // the longest MSP message has to fit, see putmsg()
#endif
#define TX_SERIAL_RXBUFSIZE             2048 // MissionPlanner is really rude

#define RX_SERIAL_BAUDRATE              57600 // will be overwritten by setup
#define RX_SERIAL_TXBUFSIZE             1024
#define RX_SERIAL_RXBUFSIZE             2048 // ArduPilot also can be rude

#define TX_COM_BAUDRATE                 115200
#define TX_COM_TXBUFSIZE                1024 // the same
#define TX_COM_TXBUFSIZE_SMALL          256 // 512 // we don't have enough RAM
#define TX_COM_TXBUFSIZE_LARGE          2048 // we have plenty and can easily afford
#define TX_COM_RXBUFSIZE                512


#define RX_BIND_MODE_AFTER_POWERUP_TIME_SEC   60


#endif // COMMON_CONFIG_H

