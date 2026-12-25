//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// LR20xx Driver
//*******************************************************
// Configuration defines:
// #define POWER_USE_DEFAULT_RFPOWER_CALC
// #define SX_USE_TCXO_VOLTAGE
// #define SX_USE_IRQ_DIO_NO
// #define SX_USE_RFSW_DIO_CONFIG
// #define SX_USE_REGULATOR_MODE_DCDC
// #define SX_USE_ELRS_PA_CONFIG
//*******************************************************
#ifndef LR20XX_DRIVER_H
#define LR20XX_DRIVER_H
#pragma once


#ifndef SX_USE_IRQ_DIO_NO
  #error SX_USE_IRQ_DIO_NO must be defined!
#endif


class Lr20xxDriver : public tRadioChip<Lr20xxDriverBase>
{
  public:

    //-- for tRadio

    enum : uint32_t { IRQ_SENT = LR20XX_IRQ_TX_DONE, IRQ_FRAME = LR20XX_IRQ_RX_DONE, IRQ_EVERY = LR20XX_IRQ_ALL };

    enum { DESELECTED_NS = 0, SELECT_NS = 50, DESELECT_NS = 50 };

    enum { POWER_UP_MS = 0, RESET_MS = 1, RESET_WAIT_MS = 0 }; // its busy pin tells when it is ready

    void AfterReset(void)
    {
        sx127x_compatible = false;
        for (uint8_t i = 0; i < 3; i++) { // no idea what we should do if it fails, so give it 3 chances
            LoadPram();
            EnablePram();
            if (CheckPram()) return; // it wants both LoadPram() & EnablePram() to be executed
        }
    }

    void UseDcdc(void) { SetRegMode(LR20XX_SIMO_USAGE_NORMAL); } // its workaround is in the PRAM since Semtech's driver 2.0.2

    bool isOk(void)
    {
        uint8_t fwMajor, fwMinor;
        GetVersion(&fwMajor, &fwMinor);
        return (GetLastStatusCmd() == LR20XX_STATUS_CMD_DAT);
    }

    void Configure(bool calibrate) // the calibrations are the band's
    {
        // Order from DATASHEET:
        // SetPacketType, SetModulationParams, SetPacketParams, SetPAConfig, SetTxParams

        SetStandby(LR20XX_STANDBY_MODE_RC);

#ifdef SX_USE_TCXO_VOLTAGE
        SetTcxoMode(SX_USE_TCXO_VOLTAGE, 64000); // 2 ms // functions correctly only when chip is in Standby RC mode
        ClearErrors(); // XOSC_START_ERR might be raised if e.g. incorrect voltage is chosen, so better clear it
#endif

        SetRxTxFallbackMode(LR20XX_RX_TX_FALLBACK_MODE_FS);
        SetDefaultRxTxTimeout(0, 0);

        if (is_2p4()) {
            SetRxPath(LR20XX_RX_PATH_HF, LR20XX_RX_BOOST_4_HF);
        } else {
            SetRxPath(LR20XX_RX_PATH_LF, LR20XX_RX_BOOST_0_LF); // hm, table 3-17 says rx_boost = 7
        }

        // calibrations
        // datasheet says Calibrate() is done at startup for 915 MHz, but should be redone if
        // frequency changes > 10 MHz or temperature changes > 10 Celsius
        // not so clear what to do, I guess setting a frequency is what it needs
        // datasheet says CalibFE() is done for the current frequency and rx path if no argument is given
        if (calibrate) {
            switch (gconfig->FrequencyBand) {
            case SETUP_FREQUENCY_BAND_2P4_GHZ: SetRfFrequency(2440000000); break;
            case SETUP_FREQUENCY_BAND_868_MHZ: SetRfFrequency(865500000); break;
            case SETUP_FREQUENCY_BAND_866_MHZ_IN: SetRfFrequency(866000000); break;
            case SETUP_FREQUENCY_BAND_433_MHZ:
            case SETUP_FREQUENCY_BAND_70_CM_HAM: SetRfFrequency(440000000); break;
            default: SetRfFrequency(915000000);
            }
            Calibrate(LR20XX_CALIBRATE_ALL);
            CalibFE();
        }

        if (is_lora()) {
            uint8_t bw = (gconfig->Bw_khz == 125) ? LR20XX_LORA_BW_125 : (gconfig->Bw_khz == 250) ? LR20XX_LORA_BW_250 :
                         (gconfig->Bw_khz == 500) ? LR20XX_LORA_BW_500 : LR20XX_LORA_BW_812;
            SetPacketType(LR20XX_PACKET_TYPE_LORA);
            disable_sx127x_compatibility();
            SetLoraModulationParams(gconfig->Rate, bw, (is_2p4()) ? LR20XX_LORA_CR_LI_4_5 : LR20XX_LORA_CR_4_5, LR20XX_LORA_LDRO_OFF); // recommended setting for BW500
            if (Config.Mode == MODE_LONG_7X) enable_sx127x_compatibility();
            set_packet_params();
        } else if (gconfig->Modem == MODEM_FLRC) { // bandwidths the closest to the SX128x's
            SetPacketType(LR20XX_PACKET_TYPE_FLRC);
            if (gconfig->Rate == 1300) {
                SetModulationParamsFLRC(LR20XX_FLRC_BR_1300_BW_1333, LR20XX_FLRC_CR_3_4, LR20XX_FLRC_PULSESHAPE_BT_1);
            } else {
                SetModulationParamsFLRC(LR20XX_FLRC_BR_650_BW_888, LR20XX_FLRC_CR_1_2, LR20XX_FLRC_PULSESHAPE_BT_1);
            }
            set_packet_params();
            SetSyncWordFLRC(LR20XX_FLRC_SYNCWORD_1, gconfig->FlrcSyncWord);
        } else { // bandwidths the closest to the SX126x's
            bool fast = (gconfig->Rate == 250); // or 100 kb/s
            SetPacketType(LR20XX_PACKET_TYPE_FSK);
            SetModulationParamsFSK((gconfig->Rate * 1000UL) | LR20XX_FSK_BITRATE_DIRECT, LR20XX_FSK_PULSESHAPE_BT_1, (fast) ? FSK_BW_476000 : (uint8_t)LR20XX_FSK_BW_307700, (fast) ? 93750 : 50000);
            set_packet_params();
            SetWhiteningParamsFSK(LR20XX_FSK_WHITEN_TYPE_SX126x_SX127x, 0x0100); // LR1121 data sheet says seed default is 0x0100
            SetSyncWordFSK(gconfig->FskSyncWord, LR20XX_FSK_SYNC_BITORDER_MSB, 16); // MSB for sx126x compatibility
        }

        UpdateRfPower();

        // DIO Setup
        // IRQ is mandatory, other DIOs depend on the hardware design
        // DIO 5 requires LR20XX_DIO_SLEEP_PULL_UP, so do for all

        SetDioFunction(SX_USE_IRQ_DIO_NO, LR20XX_DIO_FUNCTION_IRQ, LR20XX_DIO_SLEEP_PULL_UP);
        SetDioIrqConfig(SX_USE_IRQ_DIO_NO, LR20XX_IRQ_TX_DONE | LR20XX_IRQ_RX_DONE | LR20XX_IRQ_TIMEOUT);
        ClearIrq(LR20XX_IRQ_ALL);

#ifdef SX_USE_RFSW_DIO_CONFIG
        const struct { uint8_t dio; uint8_t config; } rfsw[] = SX_USE_RFSW_DIO_CONFIG;
        for (uint8_t i = 0; i < sizeof(rfsw) / sizeof(rfsw[0]); i++) {
            SetDioFunction(rfsw[i].dio, LR20XX_DIO_FUNCTION_RF_SWITCH, LR20XX_DIO_SLEEP_PULL_UP);
            SetDioRfSwitchConfig(rfsw[i].dio, rfsw[i].config);
        }
#endif

        SetFs();
    }

    // something that a reset takes away
    uint16_t SetTo(void)
    {
        return CheckPram();
    }

    void UpdateRfPower(void)
    {
        if (!gconfig) return;

        power_calc(gconfig->Power_dbm);
#ifdef SX_USE_ELRS_PA_CONFIG // the power values of ExpressLRS's layouts go with these
        if (is_2p4()) {
            SetPaConfig(LR20XX_PA_SEL_HF, LR20XX_PA_LF_MODE_FSM, LR20XX_PA_LF_DUTY_CYCLE_DEFAULT, LR20XX_PA_LF_SLICES_DEFAULT, (sx_power == LR20XX_POWER_HF_MAX) ? 16 : 30);
        } else {
            SetPaConfig(LR20XX_PA_SEL_LF, LR20XX_PA_LF_MODE_FSM, 7, 6, LR20XX_PA_HF_DUTY_CYCLE_DEFAULT);
        }
#else
        switch (gconfig->FrequencyBand) {
        case SETUP_FREQUENCY_BAND_2P4_GHZ: SetPaConfig2p4Ghz(sx_power); break;
        case SETUP_FREQUENCY_BAND_433_MHZ:
        case SETUP_FREQUENCY_BAND_70_CM_HAM: SetPaConfig433Mhz(sx_power); break;
        default: SetPaConfig915Mhz(sx_power);
        }
#endif
        SetTxParams(sx_power, LR20XX_RAMPTIME_48_US); // closest to 40 us used by SX126x / SX127x
    }

    //-- in the loop

    uint32_t GetAndClearIrqStatus(uint32_t IrqMask) { return Lr20xxDriverBase::GetAndClearIrqStatus(); }

    // What came is in a fifo, a byte read is gone: the first bytes, which tell whose frame it is, stay here for ReadFrame()
    void ReadBuffer(uint8_t offset, uint8_t* const data, uint8_t len)
    {
        head_len = (len < sizeof(head)) ? len : sizeof(head);
        ReadRadioRxFifo(head, head_len);
        memcpy(data, head, head_len);
    }

    // returns how long it is, at most len_max
    uint8_t ReadFrame(uint8_t* const data, uint8_t len_max)
    {
        uint16_t pkt_len = (gconfig->FrameLenFixed) ? frame_len : GetRxPktLength();
        uint8_t len = (pkt_len < len_max) ? pkt_len : len_max;
        uint8_t have = (head_len < len) ? head_len : len;
        memcpy(data, head, have);
        if (len > have) ReadRadioRxFifo(data + have, len - have);
        ClearRxFifo();
        head_len = 0;
        return len;
    }

    void LoadFrame(uint8_t* const data, uint8_t len)
    {
        set_frame_len(len);
        ClearTxFifo();
        WriteRadioTxFifo(data, len);
        ClearIrq(LR20XX_IRQ_ALL);
    }

    void SendLoaded(uint16_t tmo_ms)
    {
        // TODO: What is LR20xx's timeout exactly doing?
        SetTx(tmo_ms * 33); // 0 = no timeout. TimeOut period in ms. LR20xx uses 30.52 = 1/32768 us period, so 1 ms needs 33 rc ticks
    }

    void SetToRx(void)
    {
        set_frame_len(gconfig->FrameLenMax);
        ClearRxFifo();
        head_len = 0;
        ClearIrq(LR20XX_IRQ_ALL);
        SetRx(0); // 0 = no timeout
    }

    void SetToIdle(void)
    {
        SetFs();
        ClearIrq(LR20XX_IRQ_ALL);
    }

    void GetPacketStatus(int8_t* const RssiSync, int8_t* const Snr)
    {
        int16_t rssi, rssi_s;
        if (is_lora()) {
            GetLoraPacketStatus(&rssi, &rssi_s, Snr);
        } else if (gconfig->Modem == MODEM_FLRC) { // it has no SNR
            GetPacketStatusFLRC(&rssi, &rssi_s);
            *Snr = SNR_INVALID;
        } else { // what the chip gives here is a link quality
            GetPacketStatusFSK(&rssi, &rssi_s, Snr);
            *Snr = SNR_INVALID;
        }
        *RssiSync = rssi_limited(-(rssi / 2));
    }

    // channel energy for listen before talk, valid only in RX
    int8_t GetRssiInst_dbm(void) { return rssi_limited(GetRssiInst()); }

  private:
    enum { FSK_BW_476000 = 0x51 }; // Semtech's own driver has it, the library's list does not

    uint8_t head[16]; // the start of a frame read ahead
    uint8_t head_len;

    // it stays set in other modes, as on the LR11xx: what was there comes back after it
    enum { SX127X_REG = 0x00F30A14, SX127X_MASK = 3 << 18 };
    bool sx127x_compatible;
    uint32_t sx127x_before;

    void enable_sx127x_compatibility(void)
    {
        ReadRegMem32(SX127X_REG, &sx127x_before, 1);
        EnableSx127xCompatibility();
        sx127x_compatible = true;
    }

    void disable_sx127x_compatibility(void)
    {
        if (sx127x_compatible) WriteRegMemMask32(SX127X_REG, SX127X_MASK, sx127x_before & SX127X_MASK);
        sx127x_compatible = false;
    }

    void power_calc(int8_t power_dbm)
    {
#ifdef POWER_USE_DEFAULT_RFPOWER_CALC
        int8_t gain_dbm = (is_2p4()) ? POWER_GAIN_DBM_HF : POWER_GAIN_DBM_LF;
        int8_t power_min = (is_2p4()) ? (int8_t)LR20XX_POWER_HF_MIN : (int8_t)LR20XX_POWER_LF_MIN;
        int8_t power_max = (is_2p4()) ? (int8_t)LR20XX_POWER_HF_MAX : (int8_t)LR20XX_POWER_LF_MAX;
        int16_t power_sx = ((int16_t)power_dbm - gain_dbm) * 2; // LR20xx power is in units of 0.5 dBm

        if (power_sx < power_min) power_sx = power_min;
        if (power_sx > power_max) power_sx = power_max;

        sx_power = power_sx;
        actual_power_dbm = power_sx / 2 + gain_dbm;
#else
        lr20xx_rfpower_calc(power_dbm, &sx_power, &actual_power_dbm, gconfig->FrequencyBand);
#endif
    }

    // every frame tells its own length, in the packet's header; only the Long 7x mode has none, all its frames are
    // equally long. For receiving it is the longest one
    void set_frame_len(uint8_t len)
    {
        if (len == frame_len) return;
        frame_len = len;
        set_packet_params();
    }

    void set_packet_params(void)
    {
        if (is_lora()) {
            SetLoraPacketParams(LORA_PREAMBLE, (gconfig->FrameLenFixed) ? LR20XX_LORA_HEADER_DISABLE : LR20XX_LORA_HEADER_ENABLE,
                                frame_len, LR20XX_LORA_CRC_DISABLE, LR20XX_LORA_IQ_NORMAL);
        } else if (gconfig->Modem == MODEM_FLRC) {
            SetPacketParamsFLRC(LR20XX_FLRC_PREAMBLE_LENGTH_32_BITS, LR20XX_FLRC_SYNCWORD_LEN_32_BITS, LR20XX_FLRC_SYNC_TX_1,
                                LR20XX_FLRC_SYNC_MATCH_1, LR20XX_FLRC_PKT_FORMAT_VAR_LEN, LR20XX_FLRC_CRC_OFF, frame_len);
        } else {
            uint8_t preamble = fsk_preamble_bits(gconfig->Rate); // half of it is enough to detect one
            SetPacketParamsFSK(preamble, (preamble > 16) ? LR20XX_FSK_PREAMBLE_DETECTOR_LENGTH_16_BITS : LR20XX_FSK_PREAMBLE_DETECTOR_LENGTH_8_BITS, LR20XX_FSK_LONG_PREAMBLE_MODE_OFF,
                               LR20XX_FSK_PREAMBLE_LEN_UNIT_BYTES, LR20XX_FSK_ADDR_COMP_DISABLE, LR20XX_FSK_PKT_FORMAT_VAR_LEN_8_BIT_HEADER,
                               frame_len, LR20XX_FSK_CRC_OFF, LR20XX_FSK_WHITENING_ENABLE);
        }
    }
};


#endif // LR20XX_DRIVER_H
