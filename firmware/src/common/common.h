//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// common
//*******************************************************
#ifndef COMMON_H
#define COMMON_H
#pragma once


#include "common_conf.h"
#include "sx-drivers/sx12xx_driver.h"
#include "fhss.h"
#include "frames.h"
#include "frame_types.h"
#include "link_types.h"
#include "link_stats.h"
#include "bind.h"
#include "fail.h"
#include "event_log.h"
#include "buzzer.h"
#include "fan.h"
#include "leds.h"
#include "rf_power.h"
#include "setup_types.h"
#include "serial_ports.h"


//-------------------------------------------------------
// Common Variables
//-------------------------------------------------------

tFrame outFrame[LINK_LANE_NUM]; // what goes out, one on both radios or a lane out of each
tFrame inFrame[LINK_LANE_NUM]; // what the radios brought

tRadio1 sx;
tRadio2 sx2;

tStats stats;
tFhss fhss;
tBind bind;

#ifdef DEVICE_IS_TRANSMITTER
tBuzzer buzzer;
#endif
tFan fan;
tLEDs leds;
tRfPower rfpower;


//-------------------------------------------------------
//-- the radios
//-------------------------------------------------------

#include "radios.h"


//-------------------------------------------------------
//-- check some sizes
//-------------------------------------------------------

STATIC_ASSERT(sizeof(tTxFrameStatus) == FRAME_STATUS_LEN, "tTxFrameStatus len missmatch")
STATIC_ASSERT(sizeof(tRxFrameStatus) == FRAME_STATUS_LEN, "tRxFrameStatus len missmatch")
STATIC_ASSERT(sizeof(tFrameStatus) == FRAME_STATUS_LEN, "tFrameStatus len missmatch")
STATIC_ASSERT(sizeof(tFrame) == FRAME_LEN_MAX + 2, "tFrame len missmatch")
STATIC_ASSERT(FRAME_HALF_LEN_MAX <= FRAME_LEN_MAX || FRAME_LEN_MAX == FRAME_TX_RX_LEN, "the fastest mode's frame does not fit")

STATIC_ASSERT(sizeof(tTxBindFrame) == FRAME_TX_RX_LEN, "tTxBindFrame len missmatch")
STATIC_ASSERT(REGION_NUM <= 3 && DIVERSITY_NUM <= 8, "tRxCmdFrameRxSetupData has no more bits for them")
STATIC_ASSERT(sizeof(tRxBindFrame) == FRAME_TX_RX_LEN, "tRxBindFrame len missmatch")

STATIC_ASSERT(sizeof(tTxCmdFrameRxParams) <= FRAME_CMD_PAYLOAD_LEN, "tTxCmdFrameRxParams len missmatch")
STATIC_ASSERT(sizeof(tRxCmdFrameRxSetupData) == FRAME_CMD_PAYLOAD_LEN, "tRxCmdFrameRxSetupData len missmatch")

STATIC_ASSERT(sizeof(tRxCmdFrameRxLog) <= FRAME_CMD_PAYLOAD_LEN, "tRxCmdFrameRxLog len missmatch")

STATIC_ASSERT(sizeof(tRxSetup) == 16, "tRxSetup len missmatch")
STATIC_ASSERT(sizeof(tTxSetup) == 16, "tTxSetup len missmatch")
STATIC_ASSERT(sizeof(tCommonSetup) == 28, "tCommonSetup len missmatch")
STATIC_ASSERT(RX_SLOT_NUM <= CRYPTO_SLOT_NUM, "more receiver slots than crypto keys")
STATIC_ASSERT(RX_SLOT_NUM <= 4, "the link header has two bits for the slot")
STATIC_ASSERT(FRAME_HEADER_LEN + 1 + 3 + NET_LEN + 1 + CRYPTO_MAC_MAX_LEN + FRAME_CMD_PAYLOAD_LEN + FRAME_CRC_LEN <= FRAME_TX_RX_LEN, "a command has to fit half a cycle")
STATIC_ASSERT(sizeof(tSetup) == 22+18+16+(16+28+CRYPTO_BIND_KEY_LEN)*SETUP_CONFIG_NUM+32+8, "tSetup len missmatch")
STATIC_ASSERT(sizeof(((tTxBindFrame*)0)->key) == BIND_KEY_FIELD_LEN && sizeof(((tRxBindFrame*)0)->key) == BIND_KEY_FIELD_LEN, "bind key len missmatch")

STATIC_ASSERT(RFPOWER_LIST_NUM <= sizeof(((tRxCmdFrameRxSetupData *)0)->Power_list)/sizeof(tCmdFramePowers)*2, "too many power options")

#endif // COMMON_H
