//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// SX127x Driver
//*******************************************************
// Configuration defines:
// #define POWER_USE_DEFAULT_RFPOWER_CALC
// #define SX_USE_RFO
// #define DEVICE_HAS_I2C_DAC
// #define DEVICE_HAS_INTERNAL_DAC_TWOCHANNELS
//*******************************************************
#ifndef SX127X_DRIVER_H
#define SX127X_DRIVER_H
#pragma once


// It stays at its default sync word 0x12, which is 0x1424 on the SX126x and marks private networks: LoRaWAN has 0x34.
// https://forum.arduino.cc/t/what-is-sync-word-lora/629624/5
// https://www.thethingsnetwork.org/forum/t/should-private-lorawan-networks-use-a-different-sync-word/34496/15


// It runs one mode, Long 7x: SF6 has no header on this chip, all frames are equally long
class Sx127xDriver : public tRadioChip<Sx127xDriverBase>
{
  public:

    //-- for tRadio

    enum { IRQ_SENT = SX1276_IRQ_TX_DONE, IRQ_FRAME = SX1276_IRQ_RX_DONE, IRQ_EVERY = SX1276_IRQ_ALL };

    // datasheet: tnhigh = 20 ns, NSS high between accesses, tnsetup = 30 ns, NSS falling to SCK, tnhold = 100 ns, SCK to NSS rising
    enum { DESELECTED_NS = 100, SELECT_NS = 40, DESELECT_NS = 100 };

    // no idea how long the SX1276 takes to boot up, so give it some good time; the datasheet has > 100 us for a reset
    // and 5 ms after it
    enum { POWER_UP_MS = 300, RESET_MS = 5, RESET_WAIT_MS = 50 };

    void AfterReset(void)
    {
#if defined DEVICE_HAS_I2C_DAC || defined DEVICE_HAS_INTERNAL_DAC_TWOCHANNELS
        dac.Init(); // of the power amplifier
#endif
        SetStandby(); // should be in STDBY after reset
        delay_us(1000); // is this needed ????
    }

    bool isOk(void) { return (GetFirmwareRev() == 0x12); }

    void Configure(bool calibrate) // one mode, one band: always the first time
    {
        bool is_low = (gconfig->FrequencyBand == SETUP_FREQUENCY_BAND_433_MHZ || gconfig->FrequencyBand == SETUP_FREQUENCY_BAND_70_CM_HAM);
        low_frequency_mode = (is_low) ? SX1276_LOW_FREQUENCY_MODE_ON : SX1276_LOW_FREQUENCY_MODE_OFF;

        SetSleep(); // must be in sleep to switch to LoRa mode
        WriteRegister(SX1276_REG_OpMode, SX1276_PACKET_TYPE_LORA |
                                         SX1276_ACCESS_SHARED_REG_LORA |
                                         low_frequency_mode |
                                         SX1276_MODE_SLEEP);
        SetStandby();

        OptimizeSensitivity(SX1276_LORA_BW_500, low_frequency_mode);
        OptimizeReceiverResponse(SX1276_LORA_BW_500);

        SetLnaParams(SX1276_LNA_GAIN_DEFAULT, SX1276_LNA_BOOST_HF_ON);
        // 3 LowDataRateOptimize, 2 AgcAutoOn
        ReadWriteRegister(SX1276_REG_ModemConfig3, 0x0C, SX1276_LORA_LOW_DATA_RATE_OPTIMIZE_OFF | SX1276_LORA_AGC_AUTO_ON);

        UpdateRfPower();

        SetModulationParams(SX1276_LORA_SF6, SX1276_LORA_BW_500, SX1276_LORA_CR_4_5);
        set_packet_params();

        SetBufferBaseAddress(0, 0);

        SetDioIrqParams(SX1276_IRQ_TX_DONE | SX1276_IRQ_RX_DONE | SX1276_IRQ_RX_TIMEOUT, // this helps for RX!!
                        SX1276_DIO0_MAPPING_RX_TX_DONE,
                        SX1276_DIO1_MAPPING_RX_TIMEOUT);
        ClearIrqStatus(SX1276_IRQ_ALL);
    }

    // something that a reset takes away
    uint16_t SetTo(void)
    {
        return ReadRegister(SX1276_REG_OpMode) & SX1276_PACKET_TYPE_LORA;
    }

    void UpdateRfPower(void)
    {
        if (!gconfig) return;

        power_calc(gconfig->Power_dbm);
        // MaxPower is irrelevant, so set it to SX1276_MAX_POWER_15_DBM
        // there would be special setting for +20dBm mode, don't do it
        // 5 OcpOn, 4-0 OcpTrim
        ReadWriteRegister(SX1276_REG_Ocp, 0x3F, SX1276_OCP_ON | SX1276_OCP_TRIM_150_MA);
#ifdef SX_USE_RFO
        SetPowerParams(SX1276_PA_SELECT_RFO, SX1276_MAX_POWER_11p4_DBM, sx_power, SX1276_PA_RAMP_40_US);
#else
        SetPowerParams(SX1276_PA_SELECT_PA_BOOST, SX1276_MAX_POWER_15_DBM, sx_power, SX1276_PA_RAMP_40_US);
#endif
    }

    //-- in the loop

    // returns how long it is, at most len_max
    uint8_t ReadFrame(uint8_t* const data, uint8_t len_max)
    {
        uint8_t len = (frame_len < len_max) ? frame_len : len_max;
        ReadBuffer(0, data, len); // the buffer pointer is always 0
        return len;
    }

    void LoadFrame(uint8_t* const data, uint8_t len)
    {
        set_frame_len(len);
        WriteBuffer(0, data, len);
        ClearIrqStatus(SX1276_IRQ_ALL);
    }

    void SendLoaded(uint16_t tmo_ms) // SX1276 doesn't have a Tx timeout
    {
        SetTx();
        delay_us(125); // may not be needed
    }

    void SetToRx(void)
    {
        set_frame_len(gconfig->FrameLenMax);
        WriteRegister(SX1276_REG_FifoAddrPtr, 0);
        ClearIrqStatus(SX1276_IRQ_ALL);
        SetRxContinuous(); // no timeout
        delay_us(125); // may not be needed
    }

    void SetToIdle(void)
    {
        SetStandby();
        ClearIrqStatus(SX1276_IRQ_ALL);
    }

    void GetPacketStatus(int8_t* const RssiSync, int8_t* const Snr)
    {
        int16_t rssi;
        Sx127xDriverBase::GetPacketStatus(&rssi, Snr, low_frequency_mode);
        *RssiSync = rssi_limited(rssi);
    }

    int8_t GetRssiInst_dbm(void)
    {
        return rssi_limited((int16_t)((low_frequency_mode == SX1276_LOW_FREQUENCY_MODE_OFF) ? -157 : -164) + ReadRegister(SX1276_REG_RssiValue));
    }

    void SetRfFrequency(uint32_t RfFrequency) { AfcSetRfFrequency(RfFrequency); }

    void HandleAFC(void) { AfcDo(); }

  private:
    uint8_t low_frequency_mode;

    void power_calc(int8_t power_dbm)
    {
#if defined DEVICE_HAS_I2C_DAC || defined DEVICE_HAS_INTERNAL_DAC_TWOCHANNELS
        rfpower_calc(power_dbm, &sx_power, &actual_power_dbm, &dac);
#elif defined POWER_USE_DEFAULT_RFPOWER_CALC
  #ifdef SX_USE_RFO
        const int8_t offset_dbm = POWER_GAIN_DBM - 3; // Pout = OutputPower if PaSelect = 0 (RFO pin)
  #else
        const int8_t offset_dbm = POWER_GAIN_DBM + 2; // Pout = 17 - (15 - OutputPower) if PaSelect = 1 (PA_BOOST pin)
  #endif
        int16_t power_sx = (int16_t)power_dbm - offset_dbm;

        if (power_sx < SX1276_OUTPUT_POWER_MIN) power_sx = SX1276_OUTPUT_POWER_MIN;
        if (power_sx > SX1276_OUTPUT_POWER_MAX) power_sx = SX1276_OUTPUT_POWER_MAX;
        if (power_sx > POWER_SX1276_MAX) power_sx = POWER_SX1276_MAX;

        sx_power = power_sx;
        actual_power_dbm = power_sx + offset_dbm;
#else
        sx1276_rfpower_calc(power_dbm, &sx_power, &actual_power_dbm);
#endif
    }

    // bind frames and the link's are equally long
    void set_frame_len(uint8_t len)
    {
        if (len == frame_len) return;
        frame_len = len;
        set_packet_params();
    }

    void set_packet_params(void)
    {
        SetPacketParams(LORA_PREAMBLE, SX1276_LORA_HEADER_DISABLE, frame_len, SX1276_LORA_CRC_DISABLE, SX1276_LORA_IQ_NORMAL);
    }
};


#endif // SX127X_DRIVER_H
