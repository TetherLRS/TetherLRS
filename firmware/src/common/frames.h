//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// frames
//*******************************************************
#ifndef FRAMES_H
#define FRAMES_H
#pragma once


#include "frame_types.h"
#include "share.h"
#include "port_hold.h"
#include "link_sender.h"
#include "crypto.h"
#include "fhss.h"
#include "hal/hal.h"


extern volatile uint32_t millis32(void);
extern tSetupMetaData SetupMetaData;
extern tSetup Setup;
extern tGlobalConfig Config;
extern tCrypto crypto;
extern tFhss fhss;
int8_t radios_power_dbm(void);

#include "net.h"


//-------------------------------------------------------
// Building and reading frames
//-------------------------------------------------------

typedef enum {
    FRAME_OPEN_BAD = 0, // not from the other end, or one of its old ones
    FRAME_OPEN_PLAIN, // of the key exchange, from one that has the static key: maybe an old one
    FRAME_OPEN_OK,
} FRAME_OPEN_ENUM;


// where the parts of a frame are: the same in every frame of a link
typedef struct
{
    uint8_t plain; // bytes of the body the MAC covers with the status: the fixed frames' data length, the cycle, the link header
    uint8_t cycle_at; // the upper bytes of the cycle's number,
    bool has_cycle; // where the frames have them
    uint8_t net_at; // what the network needs, NET_LEN bytes in front of the link header, where there is one
    uint8_t data_at; // the data comes after the plain bytes and the MAC
    uint8_t empty; // the length on air of a frame without data
} tFrameLayout;

tFrameLayout frame_layout;


// needs the link's configuration and the privacy level. A STARTUP tells the cycle's number whole, and one receiver that
// has no link gets nothing else. Beside others that have one it hears their frames, and with the number it finds the
// Tx's channels at once
void frame_layout_init(void)
{
    frame_layout.cycle_at = (Config.FrameLenFixed) ? 1 : 0;
    frame_layout.has_cycle = (Config.RxCount > 1) && crypto.PrivacyLevel();
    frame_layout.net_at = frame_layout.cycle_at + ((frame_layout.has_cycle) ? 3 : 0);
    frame_layout.plain = frame_layout.net_at + ((net_on()) ? NET_LEN : 0) + ((Config.LinkHeader) ? 1 : 0);
    frame_layout.data_at = frame_layout.plain + crypto.MacLen();
    frame_layout.empty = FRAME_HEADER_LEN + frame_layout.data_at + FRAME_CRC_LEN;
}


tShareConf frame_share_conf(void)
{
    tShareConf conf;
    conf.half = Config.FrameLenHalf;
    conf.sum = 2 * Config.FrameLenHalf;
    conf.cap = Config.FrameLenCap;
    conf.empty = frame_layout.empty;
    return conf;
}


uint8_t* frame_data(tFrame* const frame) { return frame->body + frame_layout.data_at; }

uint8_t frame_link_header(tFrame* const frame) { return (Config.LinkHeader) ? frame->body[frame_layout.plain - 1] : 0; }

void frame_set_link_header(tFrame* const frame, uint8_t link_header)
{
    if (Config.LinkHeader) frame->body[frame_layout.plain - 1] = link_header;
}


uint8_t* frame_net(tFrame* const frame) { return frame->body + frame_layout.net_at; }

// who repeated it, 0 for nobody
uint8_t frame_by(tFrame* const frame) { return (net_on() && (frame_net(frame)[0] & NET_BY)) ? frame_net(frame)[0] : 0; }


// as fmav_crc_calculate(), which has the CRC in memory all the time: twice as fast, and the answer waits for it
uint16_t frame_crc(const uint8_t* buf, uint16_t len)
{
    uint32_t crc = 0xFFFF;
    while (len--) {
        uint32_t c = (*buf++ ^ crc) & 0xFF;
        c = (c ^ (c << 4)) & 0xFF;
        crc = (crc >> 8) ^ (c << 8) ^ (c << 3) ^ (c >> 4);
    }
    return crc;
}


void frame_set_crc(tFrame* const frame)
{
    uint16_t crc = frame_crc(FRAME_AIR(frame), frame->len - FRAME_CRC_LEN);
    memcpy(FRAME_AIR(frame) + frame->len - FRAME_CRC_LEN, &crc, FRAME_CRC_LEN);
}


// Tx frames: the number of the last payload that arrived from a receiver, or on a lane when the frame is of both
void frame_set_acks(tFrame* const frame, const tArqReceiver* const rarq)
{
    frame->tx.ack = rarq[0].seq;
    frame->tx.ack_1 = rarq[1].seq;
    frame->tx.ack_2 = rarq[2].seq;
}

uint8_t frame_ack(tFrame* const frame, uint8_t slot)
{
    switch (slot) {
    case 1: return frame->tx.ack_1;
    case 2: return frame->tx.ack_2;
    case 3: return frame_link_header(frame) & LINK_HDR_TX_ACK_3_MASK;
    }
    return frame->tx.ack;
}


// the cycle a frame says it is of
uint32_t frame_cycle(tFrame* const frame)
{
#ifdef DEVICE_IS_RECEIVER
    if (!frame_layout.has_cycle) return fhss.Near(frame->tx.cycle);
    const uint8_t* up = frame->body + frame_layout.cycle_at;
    return frame->tx.cycle | ((uint32_t)up[0] << 8) | ((uint32_t)up[1] << 16) | ((uint32_t)up[2] << 24);
#else
    return fhss.Cycle(); // the answer is this cycle's
#endif
}


// the status, the link header and the data are in place: seals them and closes the frame. False: nothing can go out in
// this cycle, one has already
bool frame_close(tFrame* const frame, uint8_t lane, uint8_t data_len)
{
    frame->data_len = data_len;
    frame->len = frame_layout.empty + data_len;
    frame->sync_word = Config.FrameSyncWord;
#ifdef DEVICE_IS_RECEIVER
    frame->status.from_rx = 1;
#else
    frame->status.from_rx = 0;
    frame->tx.cycle = fhss.Told();
#endif
    if (frame_layout.has_cycle) {
        uint32_t cycle = fhss.Cycle();
        for (uint8_t i = 0; i < 3; i++) frame->body[frame_layout.cycle_at + i] = cycle >> (8 * (i + 1));
    }

    if (Config.FrameLenFixed) {
        frame->body[0] = data_len;
        memset(frame_data(frame) + data_len, 0, FRAME_TX_RX_LEN - frame->len);
        frame->len = FRAME_TX_RX_LEN;
    }

    if (net_on()) frame_net(frame)[0] = 0;
    if (lane != LINK_LANE_A) frame->body[frame_layout.plain - 1] |= LINK_HDR_LANE_B;
    uint8_t* header = (uint8_t*)&(frame->status);
    uint8_t header_len = FRAME_STATUS_LEN + frame_layout.plain;
    bool ok = true;
    if (frame->status.kind != FRAME_KIND_PLAIN) {
        ok = crypto.Seal(fhss.Time_ms(), lane, header, header_len, data_len);
    } else { // room for its MAC is in the data
        memset(frame->body + frame_layout.plain, 0, crypto.MacLen());
        uint8_t* data = frame_data(frame);
        data_len -= CRYPTO_PLAIN_MAC_LEN;
        crypto.PlainMac(data + data_len, fhss.Time_ms(), header, header_len, data, data_len);
    }

    frame_set_crc(frame);
    return ok;
}


// a frame as it came from the radio, that long: whether it is one of this link and whole
bool frame_whole(tFrame* const frame, uint8_t len)
{
    if (frame->sync_word != Config.FrameSyncWord) return false;

    if (len < frame_layout.empty || len > Config.FrameLenCap) return false;
    frame->len = len;
    frame->data_len = len - frame_layout.empty;
    if (Config.FrameLenFixed) {
        if (frame->body[0] > frame->data_len) return false;
        frame->data_len = frame->body[0];
    }

    uint16_t crc;
    memcpy(&crc, FRAME_AIR(frame) + len - FRAME_CRC_LEN, FRAME_CRC_LEN);
    return (crc == frame_crc(FRAME_AIR(frame), len - FRAME_CRC_LEN));
}


// and of the other end: another receiver's answer has the link's sync word too. Bonded radios: and of the lane of this antenna,
// which also hears a strong frame of the other one on the channel beside
bool frame_check(tFrame* const frame, uint8_t len, uint8_t antenna)
{
#ifdef DEVICE_IS_RECEIVER
    if (frame->status.from_rx) return false;
#else
    if (!frame->status.from_rx) return false;
#endif
    if (!frame_whole(frame, len)) return false;
    if (!Config.Bonded || frame->status.kind == FRAME_KIND_PLAIN) return true;
    uint8_t link_header = frame_link_header(frame);
    return (link_header & LINK_HDR_BOND_SINGLE) || !(link_header & LINK_HDR_LANE_B) == (antenna == ANTENNA_1);
}


uint8_t _frame_open(tFrame* const frame, uint32_t cycle, uint8_t slot, uint8_t lane)
{
    uint8_t* header = (uint8_t*)&(frame->status);
    uint8_t header_len = FRAME_STATUS_LEN + frame_layout.plain;
    uint32_t time_ms = fhss.TimeOf(cycle);

    if (frame->status.kind != FRAME_KIND_PLAIN) {
        return (crypto.Open(time_ms, slot, lane, header, header_len, frame->data_len)) ? FRAME_OPEN_OK : FRAME_OPEN_BAD;
    }

    if (!crypto.PrivacyLevel()) return FRAME_OPEN_BAD;
    uint8_t* data = frame_data(frame);
#ifdef DEVICE_IS_RECEIVER
    const uint8_t cmd = FRAME_CMD_GET_RX_SETUPDATA_STARTUP;
    const uint8_t len = 1 + CRYPTO_STARTUP_LEN;
    time_ms = crypto.StartupCycle(data + 1); // this end may not know it yet
#else
    const uint8_t cmd = FRAME_CMD_RX_HELLO;
    const uint8_t len = 1 + CRYPTO_HELLO_LEN;
#endif
    if (frame->data_len != len + CRYPTO_PLAIN_MAC_LEN || data[0] != cmd) return FRAME_OPEN_BAD;
    return (crypto.PlainOk(data + len, time_ms, header, header_len, data, len)) ? FRAME_OPEN_PLAIN : FRAME_OPEN_BAD;
}


// slot: the receiver it came from, its key; the Rx has one, 0
uint8_t frame_open(tFrame* const frame, uint32_t cycle, uint8_t slot, uint8_t lane)
{
    if (!net_on()) return _frame_open(frame, cycle, slot, lane);
    uint8_t by = frame_net(frame)[0]; // sealed without
    frame_net(frame)[0] = 0;
    uint8_t res = _frame_open(frame, cycle, slot, lane);
    frame_net(frame)[0] = by;
    return res;
}


// what a lane sends now: its payload, when it has one that fits, else an empty frame; the rest of the status and the
// link header are in place. The number of tries counts here
bool frame_fill(tFrame* const frame, tLinkSender* const sender, uint8_t lane, uint8_t ack, uint8_t data_room, bool takes_packed)
{
    uint8_t len = 0;
    frame->status.ack = ack;
    frame->status.kind = FRAME_KIND_EMPTY;
    frame->status.packed = takes_packed;
    if (sender->Pending(lane) && sender->Fits(lane, data_room)) {
        len = sender->Len(lane);
        memcpy(frame_data(frame), sender->Data(lane), len);
        frame->status.seq_no = sender->arq[lane].seq;
        frame->status.kind = sender->Kind(lane);
        if (frame->status.kind == FRAME_KIND_DATA && len) frame->status.packed = sender->Packed(lane);
        sender->Sent(lane);
    }
    return frame_close(frame, lane, len);
}


bool frame_has_payload(const tFrame* const frame) { return (frame->status.kind <= FRAME_KIND_CMD); }


//-------------------------------------------------------
// Commands
//-------------------------------------------------------

// whether a command has all that it is read as: without a privacy level anybody can make one
bool frame_cmd_whole(tFrame* const frame)
{
    uint8_t len = 1;
    if (frame->data_len < len) return false;
    switch (frame_data(frame)[0]) {
    case FRAME_CMD_SET_RX_PARAMS:
    case FRAME_CMD_STORE_RX_PARAMS: len = sizeof(tTxCmdFrameRxParams); break;
    case FRAME_CMD_SET_LINK: len = sizeof(tTxCmdFrameSetLink); break;
    case FRAME_CMD_SET_CHANNELS: len = sizeof(tTxCmdFrameSetChannels); break;
    case FRAME_CMD_RX_SETUPDATA: len = offsetof(tRxCmdFrameRxSetupData, RxParams); break; // another version's may end there
    case FRAME_CMD_GET_RX_LOG:
    case FRAME_CMD_UPDATE_RX:
    case FRAME_CMD_RX_UPDATE: len = 2; break;
    }
    return (frame->data_len >= len);
}


// lowest level routine to copy Rx.Setup values to tCmdFrameRxParameters frame
void _copy_rxsetup_to_cmdframerxparameters(tCmdFrameRxParameters* const rx_params)
{
    rx_params->Power = Setup.Rx.Power;
    rx_params->Diversity = Setup.Rx.Diversity;
    rx_params->SerialBaudrate = Setup.Rx.SerialBaudrate;
    rx_params->SerialLinkMode = Setup.Rx.SerialLinkMode;
    rx_params->SendRadioStatus = Setup.Rx.SendRadioStatus;
    rx_params->SerialPort = Setup.Rx.SerialPort;
    rx_params->MavlinkSystemID = Setup.Rx.MavlinkSystemID;
    rx_params->MavCoalesce = Setup.Rx.MavCoalesce;
    rx_params->Downlink = Setup.Rx.Downlink;
    rx_params->SerialOut2 = Setup.Rx.SerialOut2;
    rx_params->SerialBaudrate2 = Setup.Rx.SerialBaudrate2;
    rx_params->Test = Setup.Rx.Test;
    rx_params->Slot = Setup.Rx.Slot;
    rx_params->MavRound = Setup.Rx.MavRound;
}


// lowest level routine to copy tCmdFrameRxParameters frame to Rx.Setup values
void _copy_cmdframerxparameters_to_rxsetup(tCmdFrameRxParameters* const rx_params)
{
    Setup.Rx.Power = rx_params->Power;
    Setup.Rx.Diversity = rx_params->Diversity;
    Setup.Rx.SerialBaudrate = rx_params->SerialBaudrate;
    Setup.Rx.SerialLinkMode = rx_params->SerialLinkMode;
    Setup.Rx.SendRadioStatus = rx_params->SendRadioStatus;
    Setup.Rx.SerialPort = rx_params->SerialPort;
    Setup.Rx.MavlinkSystemID = rx_params->MavlinkSystemID;
    Setup.Rx.MavCoalesce = rx_params->MavCoalesce;
    Setup.Rx.Downlink = rx_params->Downlink;
    Setup.Rx.SerialOut2 = rx_params->SerialOut2;
    Setup.Rx.SerialBaudrate2 = rx_params->SerialBaudrate2;
    Setup.Rx.Test = rx_params->Test;
    Setup.Rx.Slot = rx_params->Slot;
    Setup.Rx.MavRound = rx_params->MavRound;
}


#ifdef DEVICE_IS_TRANSMITTER

// Tx: handle FRAME_CMD_RX_SETUPDATA from Rx
void unpack_rxcmdframe_rxsetupdata(uint8_t* const data)
{
tRxCmdFrameRxSetupData* rx_setupdata = (tRxCmdFrameRxSetupData*)data;

    SetupMetaData.rx_available = true;

    SetupMetaData.rx_firmware_version = version_from_u16(rx_setupdata->firmware_version_u16);
    SetupMetaData.rx_setup_layout = version_from_u16(rx_setupdata->setup_layout_u16);
    strstrbufcpy(SetupMetaData.rx_device_name, rx_setupdata->device_name_20, 20);
    SetupMetaData.rx_actual_power_dbm = rx_setupdata->actual_power_dbm;
    SetupMetaData.rx_actual_diversity = rx_setupdata->actual_diversity;

    _copy_cmdframerxparameters_to_rxsetup(&(rx_setupdata->RxParams));

    int16_t power_list[8];
    for (uint8_t i = 0; i < 8; i++) {
        power_list[i] = (i & 1) ? rx_setupdata->Power_list[i / 2].second : rx_setupdata->Power_list[i / 2].first;
        if (power_list[i] == CMD_POWER_NONE) power_list[i] = INT16_MAX;
    }
    for (uint8_t i = 0; i < 8; i++) SetupMetaData.rx_power_mw[i] = power_list[i];
    power_optstr_from_power_list(SetupMetaData.Rx_Power_optstr, power_list, 8);
    SetupMetaData.Rx_Diversity_allowed_mask = rx_setupdata->Diversity_allowed_mask;
    SetupMetaData.Rx_SerialPort_allowed_mask = rx_setupdata->SerialPort_allowed_mask;
    SetupMetaData.Rx_SerialOut2_allowed_mask = rx_setupdata->SerialOut2_allowed_mask;
    SetupMetaData.rx_radio_count = rx_setupdata->radio_count;
    SetupMetaData.rx_radio_bands = rx_setupdata->radio_bands;
    SetupMetaData.rx_Mode_allowed_mask_band2 = rx_setupdata->Mode_allowed_mask_band2;

    // ensure that Tx has receiver settings which are compatible with its layout, to avoid index issues
    if (SetupMetaData.rx_setup_layout != (uint32_t)SETUPLAYOUT) {
        setup_sanitize_rx_config();
    }
}


// Tx: what FRAME_CMD_RX_SETUPDATA from a receiver other than the selected one is kept of: its name and version
void unpack_rxcmdframe_rxsetupdata_brief(uint8_t* const data, char* const device_name_21, uint32_t* const firmware_version)
{
tRxCmdFrameRxSetupData* rx_setupdata = (tRxCmdFrameRxSetupData*)data;

    *firmware_version = version_from_u16(rx_setupdata->firmware_version_u16);
    strstrbufcpy(device_name_21, rx_setupdata->device_name_20, 20);
}


// Tx: send new receiver parameters with FRAME_CMD_SET_RX_PARAMS to Rx
// we take the values from Tx' Setup.Rx structure
uint8_t pack_txcmdframe_setrxparams(uint8_t* const data, uint8_t cmd)
{
tTxCmdFrameRxParams rx_params = {};

    rx_params.cmd = cmd;

    rx_params.tx_firmware_version_u16 = version_to_u16(VERSION);
    // none: the receiver keeps its own ones, as this end does not know them now
    rx_params.tx_setup_layout_u16 = (SetupMetaData.rx_available) ? version_to_u16(SETUPLAYOUT) : 0;

    strbufstrcpy(rx_params.BindPhrase_6, Setup.Common[Config.ConfigId].BindPhrase, 6);
    rx_params.FrequencyBand = Setup.Common[Config.ConfigId].FrequencyBand;
    rx_params.Mode = Setup.Common[Config.ConfigId].Mode;
    rx_params.Ortho = Setup.Common[Config.ConfigId].Ortho;
    rx_params.Privacy = Setup.Common[Config.ConfigId].Privacy;
    rx_params.Region = Setup.Common[Config.ConfigId].Region;
    rx_params.DynPower = Setup.Common[Config.ConfigId].DynPower;
    rx_params.RadioScheme = Setup.Common[Config.ConfigId].RadioScheme;
    rx_params.CustomFreqKHz = Setup.Common[Config.ConfigId].CustomFreqKHz;
    rx_params.CustomSpanKHz = Setup.Common[Config.ConfigId].CustomSpanKHz;
    rx_params.CustomLbt = Setup.Common[Config.ConfigId].CustomLbt;
    rx_params.CustomPowerMaxDbm = Setup.Common[Config.ConfigId].CustomPowerMaxDbm;
    rx_params.RxCount = Setup.Common[Config.ConfigId].RxCount;
    rx_params.RxNet = Setup.Common[Config.ConfigId].RxNet;
    rx_params.Band2 = Setup.Common[Config.ConfigId].Band2;

    _copy_rxsetup_to_cmdframerxparameters(&(rx_params.RxParams));

    memcpy(data, &rx_params, sizeof(rx_params));
    return sizeof(rx_params);
}

#endif
#ifdef DEVICE_IS_RECEIVER

// Rx: send FRAME_CMD_RX_SETUPDATA to Tx
uint8_t pack_rxcmdframe_rxsetupdata(uint8_t* const data)
{
tRxCmdFrameRxSetupData rx_setupdata = {};

    rx_setupdata.cmd = FRAME_CMD_RX_SETUPDATA;
    rx_setupdata.key_tag = crypto_key_tag(Setup.bind_key[0], Setup.LinkKey);
    rx_setupdata.Mode_allowed_mask_band2 = (Config.Band2 < SETUP_FREQUENCY_BAND_NUM) ? mode_mask_for_band(Config.Band2, Config.Region) : 0;

    rx_setupdata.firmware_version_u16 = version_to_u16(VERSION);
    rx_setupdata.setup_layout_u16 = version_to_u16(SETUPLAYOUT);
    strbufstrcpy(rx_setupdata.device_name_20, DEVICE_NAME, 20);
    rx_setupdata.actual_power_dbm = radios_power_dbm();
    rx_setupdata.actual_diversity = Config.Diversity;

    _copy_rxsetup_to_cmdframerxparameters(&(rx_setupdata.RxParams));

    // TetherLRS: the modes are those of the band it is in
    rx_setupdata.regions = HW_REGIONS;
    rx_setupdata.FrequencyBand_allowed_mask = SetupMetaData.FrequencyBand_allowed_mask;
    rx_setupdata.Mode_allowed_mask = SetupMetaData.Mode_allowed_mask;

    for (uint8_t i = 0; i < 8; i++) {
        int16_t power = (i < RFPOWER_LIST_NUM) ? rfpower_list[i].mW : CMD_POWER_NONE;
        if (i & 1) rx_setupdata.Power_list[i / 2].second = power; else rx_setupdata.Power_list[i / 2].first = power;
    }
    rx_setupdata.Diversity_allowed_mask = SetupMetaData.Rx_Diversity_allowed_mask;
    rx_setupdata.SerialPort_allowed_mask = SetupMetaData.Rx_SerialPort_allowed_mask;
    rx_setupdata.SerialOut2_allowed_mask = SetupMetaData.Rx_SerialOut2_allowed_mask;
    rx_setupdata.radio_count = HW_RADIO_COUNT;
    rx_setupdata.radio_bands = HW_RADIO_BANDS | HW_BANDS;

    memcpy(data, &rx_setupdata, sizeof(rx_setupdata));
    return sizeof(rx_setupdata);
}


// Rx: handle FRAME_CMD_SET_RX_PARAMS
// new parameter values are stored in Rx' Setup.Rx fields
// own: the receiver the frame names; the others of a multipoint Tx take only the common parameters
void unpack_txcmdframe_setrxparams(uint8_t* const data, bool own = true)
{
tTxCmdFrameRxParams* rx_params = (tTxCmdFrameRxParams*)data;

    strstrbufcpy(Setup.Common[0].BindPhrase, rx_params->BindPhrase_6, 6);
    Setup.Common[0].FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)rx_params->FrequencyBand;
    Setup.Common[0].Mode = rx_params->Mode;
    Setup.Common[0].Ortho = rx_params->Ortho;
    Setup.Common[0].Privacy = rx_params->Privacy;
    Setup.Common[0].Region = rx_params->Region;
    Setup.Common[0].DynPower = rx_params->DynPower;
    Setup.Common[0].RadioScheme = rx_params->RadioScheme;
    Setup.Common[0].CustomFreqKHz = rx_params->CustomFreqKHz;
    Setup.Common[0].CustomSpanKHz = rx_params->CustomSpanKHz;
    Setup.Common[0].CustomLbt = rx_params->CustomLbt;
    Setup.Common[0].CustomPowerMaxDbm = rx_params->CustomPowerMaxDbm;
    Setup.Common[0].RxCount = rx_params->RxCount;
    Setup.Common[0].RxNet = rx_params->RxNet;
    Setup.Common[0].Band2 = rx_params->Band2;

    // don't take over Rx parameters if there is a layout version mismatch
    if (!own || version_from_u16(rx_params->tx_setup_layout_u16) != (uint32_t)SETUPLAYOUT) return;

    _copy_cmdframerxparameters_to_rxsetup(&(rx_params->RxParams));
    // setup_sanitize_rx_config(); // should not ever be needed !
}

#endif


#endif // FRAMES_H
