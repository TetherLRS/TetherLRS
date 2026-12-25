//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// LR11xx Driver
//*******************************************************
// contributed by JLP
//*******************************************************
// Configuration defines:
// #define POWER_USE_DEFAULT_RFPOWER_CALC
// #define SX_USE_RFSW_CTRL
// #define SX_USE_LP_PA
//*******************************************************
#ifndef LR11XX_DRIVER_H
#define LR11XX_DRIVER_H
#pragma once


class Lr11xxDriver : public tRadioChip<Lr11xxDriverBase>
{
  public:

    //-- for tRadio

    enum : uint32_t { IRQ_SENT = LR11XX_IRQ_TX_DONE, IRQ_FRAME = LR11XX_IRQ_RX_DONE, IRQ_EVERY = LR11XX_IRQ_ALL };

    // datasheet: t1, t8 = 25 ns, semtech's driver doesn't do it, helps so do it
    enum { DESELECTED_NS = 0, SELECT_NS = 50, DESELECT_NS = 50 };

    enum { POWER_UP_MS = 0, RESET_MS = 1, RESET_WAIT_MS = 0 }; // its busy pin tells when it is ready

    void AfterReset(void) {}

    bool isOk(void)
    {
        uint8_t hwVersion, useCase, fwMajor, fwMinor;
        GetVersion(&hwVersion, &useCase, &fwMajor, &fwMinor);
        return (useCase != 0);
    }

    void UseDcdc(void) { SetRegMode(LR11XX_REGULATOR_MODE_DCDC); }

    void Configure(bool calibrate) // the calibrations are the band's
    {
        // after a reset the chip is here already; a restart of the link comes from FS, and the image calibration
        // and the packet type want STDBY_RC
        SetStandby(LR11XX_STDBY_CONFIG_STDBY_RC);
        delay_us(1000);

        // Order from User Manual: SetPacketType, SetModulationParams, SetPacketParams, SetPAConfig, SetTxParams
        SetRxTxFallbackMode(LR11XX_RX_TX_FALLBACK_MODE_FS);
        SetRxBoosted(LR11XX_RX_GAIN_BOOSTED_GAIN);
#ifndef SX_USE_RFSW_CTRL
        SetDioAsRfSwitch(15, 0, 4, 8, 8, 2, 0, 1); // default ELRS selection
#else
        uint8_t RfswCtrl[8] = SX_USE_RFSW_CTRL;
        SetDioAsRfSwitch(RfswCtrl[0], RfswCtrl[1], RfswCtrl[2], RfswCtrl[3],
                         RfswCtrl[4], RfswCtrl[5], RfswCtrl[6], RfswCtrl[7]);
#endif
        SetDioIrqParams(LR11XX_IRQ_TX_DONE | LR11XX_IRQ_RX_DONE | LR11XX_IRQ_TIMEOUT, 0); // DIO1 only

        if (calibrate) switch (gconfig->FrequencyBand) {
        case SETUP_FREQUENCY_BAND_915_MHZ_FCC: CalibImage(LR11XX_CAL_IMG_902_MHZ_1, LR11XX_CAL_IMG_902_MHZ_2); break;
        case SETUP_FREQUENCY_BAND_868_MHZ:
        case SETUP_FREQUENCY_BAND_866_MHZ_IN: CalibImage(LR11XX_CAL_IMG_863_MHZ_1, LR11XX_CAL_IMG_863_MHZ_2); break;
        case SETUP_FREQUENCY_BAND_433_MHZ:
        case SETUP_FREQUENCY_BAND_70_CM_HAM: CalibImage(LR11XX_CAL_IMG_430_MHZ_1, LR11XX_CAL_IMG_430_MHZ_2); break;
        default: break; // none on 2.4 GHz
        }

        SetPacketType((is_lora()) ? LR11XX_PACKET_TYPE_LORA : LR11XX_PACKET_TYPE_GFSK);
        if (is_lora()) {
            uint8_t bw = (gconfig->Bw_khz == 125) ? LR11XX_LORA_BW_125 : (gconfig->Bw_khz == 250) ? LR11XX_LORA_BW_250 :
                         (gconfig->Bw_khz == 500) ? LR11XX_LORA_BW_500 : LR11XX_LORA_BW_800;
            SetModulationParams(gconfig->Rate, bw, (is_2p4()) ? LR11XX_LORA_CR_LI_4_5 : LR11XX_LORA_CR_4_5, LR11XX_LORA_LDR_OFF);
            if (Config.Mode == MODE_LONG_7X) EnableSx127xCompatibility(); else disable_sx127x_compatibility();
            set_packet_params();
        } else {
            bool fast = (gconfig->Rate == 250); // or 100 kb/s
            SetModulationParamsGFSK(gconfig->Rate * 1000UL, LR11XX_GFSK_PULSESHAPE_BT_1, (fast) ? LR11XX_GFSK_BW_467000 : LR11XX_GFSK_BW_312000, (fast) ? 93750 : 50000);
            set_packet_params();
            SetSyncWordGFSK(gconfig->FskSyncWord);
        }

        if (is_2p4()) {
            SetPaConfig(LR11XX_PA_SELECT_HF_PA, LR11XX_REG_PA_SUPPLY_INTERNAL, 0, 0);
        } else {
#ifndef SX_USE_LP_PA
            SetPaConfig(LR11XX_PA_SELECT_HP_PA, LR11XX_REG_PA_SUPPLY_VBAT, LR11XX_PA_DUTY_CYCLE_22_DBM, LR11XX_PA_HP_SEL_22_DBM);
#else
            SetPaConfig(LR11XX_PA_SELECT_LP_PA, LR11XX_REG_PA_SUPPLY_INTERNAL, LR11XX_PA_DUTY_CYCLE_14_DBM, 0);
#endif
        }

        UpdateRfPower();

        // the buffer's base addresses are 0, 0 by the datasheet, a command to set them does not appear to exist

        ClearIrq(LR11XX_IRQ_ALL);

        SetFs();
    }

    // something that a reset takes away
    uint16_t SetTo(void)
    {
        uint8_t b[2];
        ReadCommand(LR11XX_CMD_GET_PACKET_TYPE, b, 2); // position 0 is status1, again
        return b[1];
    }

    void UpdateRfPower(void)
    {
        if (!gconfig) return;

        power_calc(gconfig->Power_dbm);
        SetTxParams(sx_power, LR11XX_RAMPTIME_48_US); // closest to 40 us used by SX126x / SX127x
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
        SetFs(); // straight from receiving, FSK now and then sends the preamble alone (ExpressLRS found it, their #3899)
        set_frame_len(len);
        WriteBuffer(data, len);
        ClearIrq(LR11XX_IRQ_ALL);
    }

    void SendLoaded(uint16_t tmo_ms)
    {
        SetTx(tmo_ms * 33); // 0 = no timeout. TimeOut period in ms. LR11xx has 1/32768 = 30.517 us period, so 1 ms needs 33 ticks
    }

    void SetToRx(void)
    {
        set_frame_len(gconfig->FrameLenMax);
        ClearIrq(LR11XX_IRQ_ALL);
        SetRx(0); // 0 = no timeout
    }

    void SetToIdle(void)
    {
        SetFs();
        ClearIrq(LR11XX_IRQ_ALL);
    }

    void GetPacketStatus(int8_t* const RssiSync, int8_t* const Snr)
    {
        int16_t rssi;
        if (is_lora()) {
            Lr11xxDriverBase::GetPacketStatus(&rssi, Snr);
        } else { // FSK has no SNR
            GetPacketStatusGFSK(&rssi);
            *Snr = SNR_INVALID;
        }
        *RssiSync = rssi_limited(rssi);
    }

    // channel energy for listen before talk, valid only in RX
    int8_t GetRssiInst_dbm(void)
    {
        uint8_t status[2];
        ReadCommand(LR11XX_CMD_GET_RSSI_INT, status, 2); // position 0 is status1, again
        return -(int8_t)(status[1] / 2);
    }

  private:

    // SetModulationParams() leaves the bit, 18 of 0x00F20414, that EnableSx127xCompatibility() has set (measured)
    void disable_sx127x_compatibility(void)
    {
        uint8_t addr_mask_data[12] = { 0x00, 0xF2, 0x04, 0x14, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
        WriteCommand(LR11XX_CMD_WRITE_REG_MEM_MASK_32, addr_mask_data, 12);
    }

    void power_calc(int8_t power_dbm)
    {
#ifdef POWER_USE_DEFAULT_RFPOWER_CALC
        int8_t gain_dbm = (is_2p4()) ? POWER_GAIN_DBM_HF : POWER_GAIN_DBM_LF;
  #ifdef SX_USE_LP_PA // both radios have the same amplifier
        const int8_t lf_min = LR11XX_POWER_LF_LP_MIN, lf_max = LR11XX_POWER_LF_LP_MAX;
  #else
        const int8_t lf_min = LR11XX_POWER_LF_HP_MIN, lf_max = LR11XX_POWER_LF_HP_MAX;
  #endif
        int8_t power_min = (is_2p4()) ? (int8_t)LR11XX_POWER_HF_MIN : lf_min;
        int8_t power_max = (is_2p4()) ? (int8_t)LR11XX_POWER_HF_MAX : lf_max;
        int16_t power_sx = (int16_t)power_dbm - gain_dbm;

        if (power_sx < power_min) power_sx = power_min;
        if (power_sx > power_max) power_sx = power_max;

        sx_power = power_sx;
        actual_power_dbm = power_sx + gain_dbm;
#else
        lr11xx_rfpower_calc(power_dbm, &sx_power, &actual_power_dbm, gconfig->FrequencyBand);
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
            SetPacketParams(LORA_PREAMBLE, (gconfig->FrameLenFixed) ? LR11XX_LORA_HEADER_DISABLE : LR11XX_LORA_HEADER_ENABLE,
                            frame_len, LR11XX_LORA_CRC_DISABLE, LR11XX_LORA_IQ_NORMAL);
        } else {
            uint8_t preamble = fsk_preamble_bits(gconfig->Rate); // half of it is enough to detect one
            SetPacketParamsGFSK(preamble, (preamble > 16) ? LR11XX_GFSK_PREAMBLE_DETECTOR_LENGTH_16BITS : LR11XX_GFSK_PREAMBLE_DETECTOR_LENGTH_8BITS, 16, LR11XX_GFSK_ADDRESS_FILTERING_DISABLE,
                                LR11XX_GFSK_PKT_VAR_LEN, frame_len, LR11XX_GFSK_CRC_OFF, LR11XX_GFSK_WHITENING_ENABLE);
        }
    }
};


#endif // LR11XX_DRIVER_H
