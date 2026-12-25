//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// SX126x Driver
//*******************************************************
// contributed by jinchuuriki
//*******************************************************
// Configuration defines:
// #define POWER_USE_DEFAULT_RFPOWER_CALC
// #define SX_USE_PA_CONFIG_10_DBM
//*******************************************************
#ifndef SX126X_DRIVER_H
#define SX126X_DRIVER_H
#pragma once


class Sx126xDriver : public tRadioChip<Sx126xDriverBase>
{
  public:

    //-- for tRadio

    enum { IRQ_SENT = SX126X_IRQ_TX_DONE, IRQ_FRAME = SX126X_IRQ_RX_DONE, IRQ_EVERY = SX126X_IRQ_ALL };

    // datasheet: t6 = 15 ns, NSS falling to MISO, t1 = 32 ns, NSS falling to SCK, t8 = 31.25 ns, SCK to NSS rising
    enum { DESELECTED_NS = 0, SELECT_NS = 50, DESELECT_NS = 50 };

    // no idea how long the SX126x takes to boot up, so give it some good time; the datasheet has > 100 us for a reset
    enum { POWER_UP_MS = 300, RESET_MS = 5, RESET_WAIT_MS = 50 };

    void AfterReset(void)
    {
        SetStandby(SX126X_STDBY_CONFIG_STDBY_RC); // should be in STDBY_RC after reset
        delay_us(1000); // is this needed ????
    }

    bool isOk(void)
    {
        uint16_t firmwareRev = GetFirmwareRev();
        return ((firmwareRev != 0) && (firmwareRev != 65535));
    }

    void UseDcdc(void) { SetRegulatorMode(SX126X_REGULATOR_MODE_DCDC); }

    void UseCrystal(bool on) { has_crystal = on; }

    void Configure(bool calibrate) // the calibration is the band's
    {
        // after a reset the chip is here already; a restart of the link comes from FS, and the packet type and the
        // image calibration want STDBY_RC
        SetStandby(SX126X_STDBY_CONFIG_STDBY_RC);
        delay_us(1000);

        SetPacketType((is_lora()) ? SX126X_PACKET_TYPE_LORA : SX126X_PACKET_TYPE_GFSK);

        SetTxClampConfig(); // workaround 15.2.2, datasheet p.105

        ClearDeviceError(); // XOSC_START_ERR is raised, datasheet 13.3.6 SetDIO3AsTCXOCtrl, p.84

        if (!has_crystal) SetDio3AsTcxoControl(SX126X_DIO3_OUTPUT_1_8, 250);

        // image calibration per datasheet 9.2.1
        // default for SX1261/2 (E22/E77-900) is 902 to 928 MHz
        // default for SX1268 (E22/E77-400) is 470 to 510 MHz
        if (calibrate) switch (gconfig->FrequencyBand) {
        case SETUP_FREQUENCY_BAND_868_MHZ:
        case SETUP_FREQUENCY_BAND_866_MHZ_IN: CalibrateImage(SX126X_CAL_IMG_863_MHZ_1, SX126X_CAL_IMG_863_MHZ_2); break;
        case SETUP_FREQUENCY_BAND_433_MHZ:
        case SETUP_FREQUENCY_BAND_70_CM_HAM: CalibrateImage(SX126X_CAL_IMG_430_MHZ_1, SX126X_CAL_IMG_430_MHZ_2); break;
        default: CalibrateImage(SX126X_CAL_IMG_902_MHZ_1, SX126X_CAL_IMG_902_MHZ_2);
        }

        // DIO2 as RF switch control is not used: the boards' switches are controlled by the MCU

        SetAutoFs(true); // SetRxTxFallbackMode to FS

        SetRxGain(SX126X_RX_GAIN_BOOSTED_GAIN);
        SetOverCurrentProtection(SX126X_OCP_CONFIGURATION_140_MA); // default for SX1262 according to data sheet, but can't hurt

#ifdef SX_USE_PA_CONFIG_10_DBM
        SetPaConfig_10dbm();
#else
        SetPaConfig_22dbm();
#endif

        UpdateRfPower();

        if (is_lora()) {
            uint8_t bw = (gconfig->Bw_khz == 125) ? SX126X_LORA_BW_125 : (gconfig->Bw_khz == 250) ? SX126X_LORA_BW_250 : SX126X_LORA_BW_500;
            SetModulationParams(gconfig->Rate, bw, SX126X_LORA_CR_4_5);
            set_packet_params();
            // SetSymbNumTimeout() against false detection of a preamble (datasheet 14.5, p.103) fails with the corrected register byte
        } else {
            bool fast = (gconfig->Rate == 250); // or 100 kb/s
            SetModulationParamsGFSK(gconfig->Rate * 1000UL, SX126X_GFSK_PULSESHAPE_BT_1, (fast) ? SX126X_GFSK_BW_467000 : SX126X_GFSK_BW_312000, (fast) ? 93750 : 50000);
            set_packet_params();
            SetSyncWordGFSK(gconfig->FskSyncWord);
        }

        SetBufferBaseAddress(0, 0);

        SetDioIrqParams(SX126X_IRQ_ALL,
                        SX126X_IRQ_RX_DONE | SX126X_IRQ_TX_DONE | SX126X_IRQ_RX_TX_TIMEOUT,
                        SX126X_IRQ_NONE,
                        SX126X_IRQ_NONE);
        ClearIrqStatus(SX126X_IRQ_ALL);

        SetFs();
    }

    // something that a reset takes away
    uint16_t SetTo(void)
    {
        uint8_t b[2];
        ReadCommand(SX126X_CMD_GET_PACKET_TYPE, b, 1);
        if (b[0] == SX126X_PACKET_TYPE_LORA) return b[0];
        ReadRegister(SX126X_REG_SYNC_WORD_0, b, 2); // FSK is what it has after a reset too
        return (b[0] << 8) | b[1];
    }

    void UpdateRfPower(void)
    {
        if (!gconfig) return;

        power_calc(gconfig->Power_dbm);
        SetTxParams(sx_power, SX126X_RAMPTIME_40_US); // 7.9.24: was SX126X_RAMPTIME_10_US
    }

    //-- in the loop

    // returns how long it is, at most len_max
    uint8_t ReadFrame(uint8_t* const data, uint8_t len_max)
    {
        uint8_t len = frame_len;
        uint8_t start; // always 0
        if (!gconfig->FrameLenFixed) GetRxBufferStatus(&len, &start);
        if (len > len_max) len = len_max;
        ReadBuffer(0, data, len);
        return len;
    }

    void LoadFrame(uint8_t* const data, uint8_t len)
    {
        set_frame_len(len);
        WriteBuffer(0, data, len);
        ClearIrqStatus(SX126X_IRQ_ALL);
    }

    void SendLoaded(uint16_t tmo_ms)
    {
        SetTx(tmo_ms * 64); // 0 = no timeout. TimeOut period in ms. sx1262 has 15p625 period, so 1 ms needs 64 ticks
    }

    void SetToRx(void)
    {
        set_frame_len(gconfig->FrameLenMax);
        ClearIrqStatus(SX126X_IRQ_ALL);
        SetRx(0); // 0 = no timeout
    }

    void SetToIdle(void)
    {
        SetFs();
        ClearIrqStatus(SX126X_IRQ_ALL);
    }

    void GetPacketStatus(int8_t* const RssiSync, int8_t* const Snr)
    {
        int16_t rssi;
        if (is_lora()) {
            Sx126xDriverBase::GetPacketStatus(&rssi, Snr);
            // mimic behavior of sx128x, sx1276
            // not in the datasheet, but suggested by data
            if (*Snr < 0) rssi += *Snr;
        } else {
            GetPacketStatusGFSK(&rssi);
            *Snr = SNR_INVALID;
        }
        *RssiSync = rssi_limited(rssi);
    }

    // channel energy for listen before talk, valid only in RX
    int8_t GetRssiInst_dbm(void)
    {
        uint8_t rssi;
        ReadCommand(SX126X_CMD_GET_RSSI_INST, &rssi, 1);
        return -(int8_t)(rssi / 2);
    }

  private:
    bool has_crystal; // or a TCXO, which the chip supplies out of DIO3 with 1.8 V

    void power_calc(int8_t power_dbm)
    {
#ifdef POWER_USE_DEFAULT_RFPOWER_CALC
        int16_t power_sx = (int16_t)power_dbm - POWER_GAIN_DBM;

        if (power_sx < SX126X_POWER_MIN) power_sx = SX126X_POWER_MIN;
        if (power_sx > SX126X_POWER_MAX) power_sx = SX126X_POWER_MAX;
        if (power_sx > POWER_SX126X_MAX) power_sx = POWER_SX126X_MAX;

        sx_power = power_sx;
        actual_power_dbm = power_sx + POWER_GAIN_DBM;
#else
        sx126x_rfpower_calc(power_dbm, &sx_power, &actual_power_dbm, gconfig->FrequencyBand);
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
            SetPacketParams(LORA_PREAMBLE, (gconfig->FrameLenFixed) ? SX126X_LORA_HEADER_DISABLE : SX126X_LORA_HEADER_ENABLE,
                            frame_len, SX126X_LORA_CRC_DISABLE, SX126X_LORA_IQ_NORMAL);
        } else {
            uint8_t preamble = fsk_preamble_bits(gconfig->Rate); // half of it is enough to detect one
            SetPacketParamsGFSK(preamble, (preamble > 16) ? SX126X_GFSK_PREAMBLE_DETECTOR_LENGTH_16BITS : SX126X_GFSK_PREAMBLE_DETECTOR_LENGTH_8BITS, 16, SX126X_GFSK_ADDRESS_FILTERING_DISABLE,
                                SX126X_GFSK_PKT_VAR_LEN, frame_len, SX126X_GFSK_CRC_OFF, SX126X_GFSK_WHITENING_ENABLE);
        }
    }
};


#endif // SX126X_DRIVER_H
