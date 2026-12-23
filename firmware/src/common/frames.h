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
#include "link_sender.h"
#include "crypto.h"
#include "hal/hal.h"


extern volatile uint32_t millis32(void);
extern tSetupMetaData SetupMetaData;
extern tSetup Setup;
extern tGlobalConfig Config;
extern SX_DRIVER sx;
extern SX2_DRIVER sx2;
extern tCrypto crypto;


//-------------------------------------------------------
// Building and reading frames
//-------------------------------------------------------

typedef enum {
    CHECK_OK = 0,
    CHECK_ERROR_SYNCWORD, // 1
    CHECK_ERROR_HEADER,   // 2
    CHECK_ERROR_CRC,      // 3
} CHECK_ENUM;


typedef enum {
    FRAME_OPEN_BAD = 0, // not from the other end, or one of its old ones
    FRAME_OPEN_PLAIN, // of the key exchange: nothing in its header can be trusted
    FRAME_OPEN_OK,
} FRAME_OPEN_ENUM;


// where the parts of a frame are: the same in every frame of a link
typedef struct
{
    uint8_t plain; // bytes of the body the MAC covers with the status: the fixed frames' data length, the link header
    uint8_t data_at; // the data comes after them, MAC and nonce
    uint8_t empty; // the length on air of a frame without data
} tFrameLayout;

tFrameLayout frame_layout;


// needs the link's configuration and the privacy level
void frame_layout_init(void)
{
    frame_layout.plain = ((Config.FrameLenFixed) ? 1 : 0) + ((Config.LinkHeader) ? 1 : 0);
    frame_layout.data_at = frame_layout.plain + crypto.NonceLen();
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


// the status, the link header and the data are in place: seals them and closes the frame
void frame_close(tFrame* const frame, uint8_t lane, uint8_t data_len)
{
    frame->data_len = data_len;
    frame->len = frame_layout.empty + data_len;
    frame->sync_word = Config.FrameSyncWord;
#ifdef DEVICE_IS_RECEIVER
    frame->status.from_rx = 1;
#else
    frame->status.from_rx = 0;
#endif

    if (Config.FrameLenFixed) {
        frame->body[0] = data_len;
        memset(frame_data(frame) + data_len, 0, FRAME_TX_RX_LEN - frame->len);
        frame->len = FRAME_TX_RX_LEN;
    }

    uint8_t header_len = FRAME_STATUS_LEN + frame_layout.plain;
    if (frame->status.kind != FRAME_KIND_PLAIN) {
        crypto.Seal(lane, (uint8_t*)&(frame->status), header_len, data_len);
    } else {
        memset(frame->body + frame_layout.plain, 0, crypto.NonceLen());
    }

    uint16_t crc = fmav_crc_calculate(FRAME_AIR(frame), frame->len - FRAME_CRC_LEN);
    memcpy(FRAME_AIR(frame) + frame->len - FRAME_CRC_LEN, &crc, FRAME_CRC_LEN);
}


// a frame as it came from the radio, that long: whether it is one of this link and whole
uint8_t frame_check(tFrame* const frame, uint8_t len)
{
    if (frame->sync_word != Config.FrameSyncWord) return CHECK_ERROR_SYNCWORD;

#ifdef DEVICE_IS_RECEIVER // another receiver's answer has the link's sync word too
    if (frame->status.from_rx) return CHECK_ERROR_HEADER;
#else
    if (!frame->status.from_rx) return CHECK_ERROR_HEADER;
#endif

    if (len < frame_layout.empty || len > FRAME_LEN_MAX) return CHECK_ERROR_HEADER;
    frame->len = len;
    frame->data_len = len - frame_layout.empty;
    if (Config.FrameLenFixed) {
        if (frame->body[0] > frame->data_len) return CHECK_ERROR_HEADER;
        frame->data_len = frame->body[0];
    }

    uint16_t crc;
    memcpy(&crc, FRAME_AIR(frame) + len - FRAME_CRC_LEN, FRAME_CRC_LEN);
    if (crc != fmav_crc_calculate(FRAME_AIR(frame), len - FRAME_CRC_LEN)) return CHECK_ERROR_CRC;

    // it is opened later, in the loop's slack time
    return CHECK_OK;
}


// slot: the receiver it came from, its key; the Rx has one, 0
uint8_t frame_open(tFrame* const frame, uint8_t slot, uint8_t lane)
{
    if (frame->status.kind == FRAME_KIND_PLAIN) {
        return (crypto.PrivacyLevel() && frame->data_len) ? FRAME_OPEN_PLAIN : FRAME_OPEN_BAD;
    }
    bool ok = crypto.Open(slot, lane, (uint8_t*)&(frame->status), FRAME_STATUS_LEN + frame_layout.plain, frame->data_len);
    return (ok) ? FRAME_OPEN_OK : FRAME_OPEN_BAD;
}


// what a lane sends now: its payload, when it has one that fits, else an empty frame; the rest of the status and the
// link header are in place. The number of tries counts here
void frame_fill(tFrame* const frame, tLinkSender* const sender, uint8_t lane, uint8_t ack, uint8_t data_room)
{
    uint8_t len = 0;
    frame->status.ack = ack;
    frame->status.kind = FRAME_KIND_EMPTY;
    if (sender->Pending(lane) && sender->Fits(lane, data_room)) {
        len = sender->Len(lane);
        memcpy(frame_data(frame), sender->Data(lane), len);
        frame->status.seq_no = sender->arq[lane].seq;
        frame->status.kind = sender->Kind(lane);
        sender->Sent(lane);
    }
    frame_close(frame, lane, len);
}


bool frame_has_payload(const tFrame* const frame) { return (frame->status.kind <= FRAME_KIND_CMD); }


//-------------------------------------------------------
// Commands
//-------------------------------------------------------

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
}


// what this device's radios are, for the bind and setup data frames: radios on one band, a dual band pair has one per band
uint8_t device_radio_count(void)
{
#if defined USE_SX2 && !defined DEVICE_HAS_DUAL_SX126x_SX128x && !defined DEVICE_HAS_DUAL_SX126x_SX126x
    return 2;
#else
    return 1;
#endif
}

uint8_t device_radio_bands(void)
{
    uint8_t bands = 0;
#ifdef FREQUENCY_BAND_2P4_GHZ
    bands |= (1 << SX_FHSS_FREQUENCY_BAND_2P4_GHZ);
#endif
#ifdef FREQUENCY_BAND_915_MHZ_FCC
    bands |= (1 << SX_FHSS_FREQUENCY_BAND_915_MHZ_FCC);
#endif
#ifdef FREQUENCY_BAND_868_MHZ
    bands |= (1 << SX_FHSS_FREQUENCY_BAND_868_MHZ);
#endif
#ifdef FREQUENCY_BAND_433_MHZ
    bands |= (1 << SX_FHSS_FREQUENCY_BAND_433_MHZ);
#endif
#ifdef FREQUENCY_BAND_70_CM_HAM
    bands |= (1 << SX_FHSS_FREQUENCY_BAND_70_CM_HAM);
#endif
#ifdef FREQUENCY_BAND_866_MHZ_IN
    bands |= (1 << SX_FHSS_FREQUENCY_BAND_866_MHZ_IN);
#endif
    return bands;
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

    // TetherLRS: the Tx offers only the bands and modes the receiver can take too, see param_get_allowed_mask()
    SetupMetaData.rx_FrequencyBand_allowed_mask = rx_setupdata->FrequencyBand_allowed_mask;
    SetupMetaData.rx_Mode_allowed_mask = rx_setupdata->Mode_allowed_mask;

    int16_t power_list[8];
    for (uint8_t i = 0; i < 8; i++) power_list[i] = rx_setupdata->Power_list[i]; // to avoid unaligned warning
    for (uint8_t i = 0; i < 8; i++) SetupMetaData.rx_power_mw[i] = power_list[i];
    power_optstr_from_power_list(SetupMetaData.Rx_Power_optstr, power_list, 8, 67);
    SetupMetaData.Rx_Diversity_allowed_mask = rx_setupdata->Diversity_allowed_mask;
    SetupMetaData.Rx_SerialPort_allowed_mask = rx_setupdata->SerialPort_allowed_mask;
    SetupMetaData.Rx_SerialOut2_allowed_mask = rx_setupdata->SerialOut2_allowed_mask;
    SetupMetaData.rx_radio_count = rx_setupdata->radio_count;
    SetupMetaData.rx_radio_bands = rx_setupdata->radio_bands;
    SetupMetaData.rx_link_pending = rx_setupdata->link_pending;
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
uint8_t pack_txcmdframe_setrxparams(uint8_t* const data)
{
tTxCmdFrameRxParams rx_params = {};

    rx_params.cmd = FRAME_CMD_SET_RX_PARAMS;

    rx_params.tx_firmware_version_u16 = version_to_u16(VERSION);
    rx_params.tx_setup_layout_u16 = version_to_u16(SETUPLAYOUT);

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
    rx_setupdata.link_pending = (mode_auto_pending < MODE_AUTO) ? (mode_auto_pending | (band_auto_pending << 4)) : MODE_AUTO;
    rx_setupdata.Mode_allowed_mask_band2 = (Config.Band2 < SETUP_FREQUENCY_BAND_NUM) ? (mode_mask_for_band(Config.Band2, Config.Region) & ~(1 << MODE_AUTO)) : 0;

    rx_setupdata.firmware_version_u16 = version_to_u16(VERSION);
    rx_setupdata.setup_layout_u16 = version_to_u16(SETUPLAYOUT);
    strbufstrcpy(rx_setupdata.device_name_20, DEVICE_NAME, 20);
    rx_setupdata.actual_power_dbm = SX_OR_SX2(sx.RfPower_dbm(),sx2.RfPower_dbm());
    rx_setupdata.actual_diversity = Config.Diversity;

    _copy_rxsetup_to_cmdframerxparameters(&(rx_setupdata.RxParams));

    // TetherLRS: the modes are those of the band it is in
    rx_setupdata.FrequencyBand_allowed_mask = SetupMetaData.FrequencyBand_allowed_mask;
    rx_setupdata.Mode_allowed_mask = SetupMetaData.Mode_allowed_mask;

    for (uint8_t i = 0; i < 8; i++) {
        rx_setupdata.Power_list[i] = (i < RFPOWER_LIST_NUM) ? rfpower_list[i].mW : INT16_MAX;
    }
    rx_setupdata.Diversity_allowed_mask = SetupMetaData.Rx_Diversity_allowed_mask;
    rx_setupdata.SerialPort_allowed_mask = SetupMetaData.Rx_SerialPort_allowed_mask;
    rx_setupdata.SerialOut2_allowed_mask = SetupMetaData.Rx_SerialOut2_allowed_mask;
    rx_setupdata.radio_count = device_radio_count();
    rx_setupdata.radio_bands = device_radio_bands();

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
    Setup.Common[0].Band2 = rx_params->Band2;

    // don't take over Rx parameters if there is a layout version mismatch
    if (!own || version_from_u16(rx_params->tx_setup_layout_u16) != (uint32_t)SETUPLAYOUT) return;

    _copy_cmdframerxparameters_to_rxsetup(&(rx_params->RxParams));
    // setup_sanitize_rx_config(); // should not ever be needed !
}

#endif


//-------------------------------------------------------
// Helper
//-------------------------------------------------------

// Numerical Recipe's quick generator randq1()
uint32_t nr_randq1(void)
{
    static uint32_t seed = 0;
    seed = 1664525UL * seed + 1013904223UL;
    return seed;
}


// randomly toggle between 0 and 1, but never have more than two equal symbols in a row
uint8_t fhss_band_next(void)
{
    static uint8_t fhss_band = 0;
    static uint8_t fhss_band_last = 0;

    if (fhss_band == fhss_band_last) { // we had it two times, so toggle
        fhss_band++;
    } else { // toggle with 50% probability
        fhss_band_last = fhss_band;
        if (nr_randq1() < UINT32_MAX/2) fhss_band++;
    }

    return (fhss_band & 0x01);
}


#endif // FRAMES_H
