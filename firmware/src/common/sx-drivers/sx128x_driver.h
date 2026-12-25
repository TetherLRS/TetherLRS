//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// SX128x Driver
//*******************************************************
// Configuration defines:
// #define POWER_USE_DEFAULT_RFPOWER_CALC
// #define POWER2_USE_DEFAULT_RFPOWER_CALC // beside an SX126x
//*******************************************************
#ifndef SX128X_DRIVER_H
#define SX128X_DRIVER_H
#pragma once


class Sx128xDriver : public tRadioChip<Sx128xDriverBase>
{
  public:

    //-- for tRadio

    enum { IRQ_SENT = SX1280_IRQ_TX_DONE, IRQ_FRAME = SX1280_IRQ_RX_DONE, IRQ_EVERY = SX1280_IRQ_ALL };

    // datasheet: t1, t8 = 25 ns, semtech's driver doesn't do it, helps so do it
    enum { DESELECTED_NS = 0, SELECT_NS = 50, DESELECT_NS = 50 };

    // no idea how long the SX1280 takes to boot up, so give it some good time. A reset of 10 us seems to be sufficient,
    // play it safe, semtech's driver uses 50 ms and says "typically 2ms observed" for the time after it
    enum { POWER_UP_MS = 300, RESET_MS = 5, RESET_WAIT_MS = 50 };

    void AfterReset(void)
    {
        SetStandby(SX1280_STDBY_CONFIG_STDBY_RC); // should be in STDBY_RC after reset
        delay_us(1000); // this is important, 500 us ok
    }

    bool isOk(void)
    {
        uint16_t firmwareRev = GetFirmwareRev();
        return ((firmwareRev != 0) && (firmwareRev != 65535));
    }

    void UseDcdc(void) { SetRegulatorMode(SX1280_REGULATOR_MODE_DCDC); }

    void Configure(bool calibrate) // it has nothing to calibrate
    {
        // after a reset the chip is here already; a restart of the link comes from FS, the packet type wants STDBY_RC
        SetStandby(SX1280_STDBY_CONFIG_STDBY_RC);
        delay_us(1000);

        SetPacketType((is_lora()) ? SX1280_PACKET_TYPE_LORA : SX1280_PACKET_TYPE_FLRC);
        SetAutoFs(true);
        SetLnaGainMode(SX1280_LNAGAIN_MODE_HIGH_SENSITIVITY);
        UpdateRfPower();

        if (is_lora()) {
            SetModulationParams(gconfig->Rate << 4, SX1280_LORA_BW_800, SX1280_LORA_CR_LI_4_5); // the only bandwidth in use
            set_packet_params();
        } else {
            uint8_t cr = (gconfig->Rate == 1300) ? SX1280_FLRC_CR_3_4 : SX1280_FLRC_CR_1_2;
            SetModulationParamsFLRC((gconfig->Rate == 1300) ? SX1280_FLRC_BR_1_300_BW_1_2 : SX1280_FLRC_BR_0_650_BW_0_6, cr, SX1280_FLRC_BT_1);
            set_packet_params();
            SetSyncWordFLRC(gconfig->FlrcSyncWord, cr);
        }

        SetBufferBaseAddress(0, 0);

        SetDioIrqParams(SX1280_IRQ_ALL,
                        SX1280_IRQ_RX_DONE | SX1280_IRQ_TX_DONE | SX1280_IRQ_RX_TX_TIMEOUT,
                        SX1280_IRQ_NONE,
                        SX1280_IRQ_NONE);
        ClearIrqStatus(SX1280_IRQ_ALL);

        SetFs();
    }

    // something that a reset takes away
    uint16_t SetTo(void)
    {
        uint8_t type;
        ReadCommand(SX1280_CMD_GET_PACKET_TYPE, &type, 1);
        return type;
    }

    void UpdateRfPower(void)
    {
        if (!gconfig) return;

        power_calc(gconfig->Power_dbm);
        SetTxParams(sx_power, SX1280_RAMPTIME_04_US);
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
        ClearIrqStatus(SX1280_IRQ_ALL);
    }

    void SendLoaded(uint16_t tmo_ms)
    {
        SetTx(SX1280_PERIODBASE_62p5_US, tmo_ms * 16); // 0 = no timeout, if a Tx timeout occurs we have a serious problem
    }

    void SetToRx(void)
    {
        set_frame_len(gconfig->FrameLenMax);
        ClearIrqStatus(SX1280_IRQ_ALL);
        SetRx(SX1280_PERIODBASE_62p5_US, 0); // 0 = no timeout
    }

    void SetToIdle(void)
    {
        SetFs();
        ClearIrqStatus(SX1280_IRQ_ALL);
    }

    void GetPacketStatus(int8_t* const RssiSync, int8_t* const Snr)
    {
        int16_t rssi;
        if (is_lora()) {
            Sx128xDriverBase::GetPacketStatus(&rssi, Snr);
        } else { // FLRC has no SNR
            uint8_t status[2];
            ReadCommand(SX1280_CMD_GET_PACKET_STATUS, status, 2);
            rssi = -(int16_t)(status[1] / 2); // the library takes the byte before it, which is LoRa's
            *Snr = SNR_INVALID;
        }
        *RssiSync = rssi_limited(rssi);
    }

    // channel energy for listen before talk, valid only in RX
    int8_t GetRssiInst_dbm(void)
    {
        uint8_t rssi;
        ReadCommand(SX1280_CMD_GET_RSSI_INST, &rssi, 1);
        return -(int8_t)(rssi / 2);
    }

  private:

    void power_calc(int8_t power_dbm)
    {
#if defined DEVICE_HAS_DUAL_SX126x_SX128x && defined POWER2_USE_DEFAULT_RFPOWER_CALC
        power_calc_default(power_dbm, POWER2_GAIN_DBM, POWER2_SX1280_MAX);
#elif !defined DEVICE_HAS_DUAL_SX126x_SX128x && defined POWER_USE_DEFAULT_RFPOWER_CALC
        power_calc_default(power_dbm, POWER_GAIN_DBM, POWER_SX1280_MAX);
#else
        sx128x_rfpower_calc(power_dbm, &sx_power, &actual_power_dbm);
#endif
    }

    void power_calc_default(int8_t power_dbm, int8_t gain_dbm, int8_t sx_power_max)
    {
        int16_t power_sx = (int16_t)power_dbm - gain_dbm + 18;

        if (power_sx < SX1280_POWER_MIN) power_sx = SX1280_POWER_MIN;
        if (power_sx > SX1280_POWER_MAX) power_sx = SX1280_POWER_MAX;
        if (power_sx > sx_power_max) power_sx = sx_power_max;

        sx_power = power_sx;
        actual_power_dbm = power_sx + gain_dbm - 18;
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
            SetPacketParams(LORA_PREAMBLE, (gconfig->FrameLenFixed) ? SX1280_LORA_HEADER_DISABLE : SX1280_LORA_HEADER_ENABLE,
                            frame_len, SX1280_LORA_CRC_DISABLE, SX1280_LORA_IQ_NORMAL);
        } else {
            SetPacketParamsFLRC(SX1280_FLRC_PREAMBLE_LENGTH_32_BITS, SX1280_FLRC_SYNCWORD_LEN_P32S, SX1280_FLRC_SYNCWORD_MATCH_1,
                                SX1280_FLRC_PACKET_TYPE_VARIABLE_LENGTH, frame_len, SX1280_FLRC_CRC_DISABLE);
        }
    }
};


#endif // SX128X_DRIVER_H
