//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// A chip on the board: what is the same for every chip, and for the board's radio 1 and radio 2
//*******************************************************
// Configuration defines, those of radio 2 with SX2_:
// #define SX_USE_REGULATOR_MODE_DCDC
// #define SX_USE_CRYSTALOSCILLATOR
// #define SX_HAS_NO_RESET
//*******************************************************
#ifndef RADIO_BOARD_H
#define RADIO_BOARD_H
#pragma once


//-------------------------------------------------------
// The pins of radio 1 and of radio 2, by the same names
//-------------------------------------------------------

#if !defined DEVICE_HAS_SX127x && !defined SX_BUSY
  #error SX must have a BUSY pin!
#endif
#if !defined SX_RESET && !defined SX_HAS_NO_RESET
  #error SX must have a RESET pin!
#endif


struct tSocket1
{
    static void SpiInit(void) { spi_init(); spi_setnop(0x00); } // 0x00 = NOP
    static void SpiSelect(void) { spi_select(); }
    static void SpiDeselect(void) { spi_deselect(); }
    static void SpiTransfer(uint8_t* out, uint8_t* in, uint8_t len) { spi_transfer(out, in, len); }
    static void SpiRead(uint8_t* in, uint8_t len) { spi_read(in, len); }
    static void SpiWrite(uint8_t* out, uint8_t len) { spi_write(out, len); }

    static void PinsInit(void) { sx_init_gpio(); sx_dio_exti_isr_clearflag(); sx_dio_init_exti_isroff(); }
    static void InterruptOn(void) { sx_dio_enable_exti_isr(); }
    static void AmpTransmit(void) { sx_amp_transmit(); }
    static void AmpReceive(void) { sx_amp_receive(); }

#ifdef DEVICE_HAS_SX127x
    static bool Busy(void) { return false; }
#else
    static bool Busy(void) { return sx_busy_read(); }
#endif
#ifdef SX_HAS_NO_RESET
    static const bool HAS_RESET = false;
    static void ResetLow(void) {}
    static void ResetHigh(void) {}
#else
    static const bool HAS_RESET = true;
    static void ResetLow(void) { gpio_low(SX_RESET); }
    static void ResetHigh(void) { gpio_high(SX_RESET); }
#endif
#ifdef DEVICE_HAS_LR20xx
    static void SetBand(bool is_2p4) { sx_band(is_2p4); }
#else
    static void SetBand(bool is_2p4) {}
#endif

#ifdef SX_USE_REGULATOR_MODE_DCDC
    static const bool HAS_DCDC = true;
#else
    static const bool HAS_DCDC = false;
#endif
#ifdef SX_USE_CRYSTALOSCILLATOR
    static const bool HAS_CRYSTAL = true;
#else
    static const bool HAS_CRYSTAL = false;
#endif
};


#ifdef USE_SX2

#if !defined DEVICE_HAS_SX127x && !defined SX2_BUSY
  #error SX2 must have a BUSY pin!
#endif
#ifndef SX2_RESET
  #error SX2 must have a RESET pin!
#endif


struct tSocket2
{
#ifdef DEVICE_HAS_DIVERSITY_SINGLE_SPI // one bus, radio 1 has set it up
    static void SpiInit(void) {}
    static void SpiTransfer(uint8_t* out, uint8_t* in, uint8_t len) { spi_transfer(out, in, len); }
    static void SpiRead(uint8_t* in, uint8_t len) { spi_read(in, len); }
    static void SpiWrite(uint8_t* out, uint8_t len) { spi_write(out, len); }
#else
    static void SpiInit(void) { spib_init(); spib_setnop(0x00); }
    static void SpiTransfer(uint8_t* out, uint8_t* in, uint8_t len) { spib_transfer(out, in, len); }
    static void SpiRead(uint8_t* in, uint8_t len) { spib_read(in, len); }
    static void SpiWrite(uint8_t* out, uint8_t len) { spib_write(out, len); }
#endif
    static void SpiSelect(void) { spib_select(); }
    static void SpiDeselect(void) { spib_deselect(); }

    static void PinsInit(void) { sx2_init_gpio(); sx2_dio_exti_isr_clearflag(); sx2_dio_init_exti_isroff(); }
    static void InterruptOn(void) { sx2_dio_enable_exti_isr(); }
    static void AmpTransmit(void) { sx2_amp_transmit(); }
    static void AmpReceive(void) { sx2_amp_receive(); }

#ifdef DEVICE_HAS_SX127x
    static bool Busy(void) { return false; }
#else
    static bool Busy(void) { return sx2_busy_read(); }
#endif
    static const bool HAS_RESET = true;
    static void ResetLow(void) { gpio_low(SX2_RESET); }
    static void ResetHigh(void) { gpio_high(SX2_RESET); }
#ifdef DEVICE_HAS_LR20xx
    static void SetBand(bool is_2p4) { sx2_band(is_2p4); }
#else
    static void SetBand(bool is_2p4) {}
#endif

#ifdef SX2_USE_REGULATOR_MODE_DCDC
    static const bool HAS_DCDC = true;
#else
    static const bool HAS_DCDC = false;
#endif
#ifdef SX2_USE_CRYSTALOSCILLATOR
    static const bool HAS_CRYSTAL = true;
#else
    static const bool HAS_CRYSTAL = false;
#endif
};

#endif


//-------------------------------------------------------
// What every chip's driver has
//-------------------------------------------------------

// between the library with the chip's commands and its driver
template <class tLib>
class tRadioChip : public tLib
{
  public:
    int8_t RfPower_dbm(void) { return (gconfig) ? actual_power_dbm : 0; } // what it sends with, 0 before the start

    // for the chips that have nothing to do there
    void UseDcdc(void) {}
    void UseCrystal(bool on) {}
    void HandleAFC(void) {}

  protected:
    tSxGlobalConfig* gconfig; // what it runs with, nullptr before the start
    uint8_t frame_len = FRAME_TX_RX_LEN; // what the packet settings hold
    int8_t sx_power; // as the chip counts it
    int8_t actual_power_dbm;

    bool is_2p4(void) { return (gconfig->FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ); }
    bool is_lora(void) { return (gconfig->Modem == MODEM_LORA); }

    static int8_t rssi_limited(int16_t rssi) { return (rssi > -1) ? -1 : (rssi < -127) ? -127 : rssi; }
};


//-------------------------------------------------------
// The radio
//-------------------------------------------------------

template <class tChip, class tSocket>
class tRadio : public tChip
{
  public:

    //-- for the library

    // a chip may hang, and stay busy for ever: then nobody waits for it any more, and the loop calls Unstick()
    void WaitOnBusy(void) { wait_on_busy(BUSY_TMO_MS); }

    void SpiSelect(void) override
    {
        if (tChip::DESELECTED_NS > 0) delay_ns(tChip::DESELECTED_NS);
        tSocket::SpiSelect();
        delay_ns(tChip::SELECT_NS);
    }

    void SpiDeselect(void) override
    {
        delay_ns(tChip::DESELECT_NS);
        tSocket::SpiDeselect();
        if (tChip::DESELECTED_NS > 0) delay_ns(tChip::DESELECTED_NS);
    }

    void SpiTransfer(uint8_t* dataout, uint8_t* datain, uint8_t len) override { tSocket::SpiTransfer(dataout, datain, len); }
    void SpiRead(uint8_t* datain, uint8_t len) override { tSocket::SpiRead(datain, len); }
    void SpiWrite(uint8_t* dataout, uint8_t len) override { tSocket::SpiWrite(dataout, len); }

    //-- start

    void Init(void)
    {
        this->gconfig = nullptr;
        this->UseCrystal(tSocket::HAS_CRYSTAL);

        tSocket::SpiInit();
        tSocket::PinsInit();

        delay_ms(tChip::POWER_UP_MS);
        reset();
    }

    void StartUp(tSxGlobalConfig* const config)
    {
        if (this->gconfig) return; // has been started up already

        if (tSocket::HAS_DCDC) this->UseDcdc();
        Configure(config);
        delay_us(125); // may not be needed
        tSocket::InterruptOn();
    }

    // all of it, from whatever it was doing: at the start, for another mode, for a bind
    void Configure(tSxGlobalConfig* const config)
    {
        this->gconfig = config;
        tSocket::SetBand(config->FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ);
        tChip::Configure(band != config->FrequencyBand);
        band = config->FrequencyBand;
        set_to = this->SetTo();
    }

    //-- in the loop

    bool Stuck(void) { return stuck || lost; } // nothing comes of it until its next reset

    // A chip that started over by itself, as when its supply dropped for a moment, takes every command and hears nothing.
    // So it is asked now and then for something it had when it was set up; twice, one answer may be disturbed. It has to
    // be idle
    void Look(void)
    {
        if (!this->gconfig || stuck || lost || millis32() - tlook_ms < LOOK_MS) return;
        tlook_ms = millis32();
        lost = (this->SetTo() != set_to && this->SetTo() != set_to);
    }

    // true: it hung or started over, and starts from its reset, set up as it was. One that is dead is tried again now and then
    bool Unstick(void)
    {
        if (!(stuck || lost) || millis32() - treset_ms < ((dead) ? DEAD_AGAIN_MS : RESET_AGAIN_MS)) return false;
        reset();
        set_up_again();
        return true;
    }

    // the other radio's reset was this one's too, where one pin has both
    void WasReset(void)
    {
        after_reset();
        set_up_again();
    }

    // LoadFrame() first, while there is time and the radio is idle: the frame then leaves at once
    void SendLoaded(uint16_t tmo_ms)
    {
        tSocket::AmpTransmit();
        tChip::SendLoaded(tmo_ms);
    }

    void SetToRx(void)
    {
        tSocket::AmpReceive();
        tChip::SetToRx();
    }

  private:
    enum { BUSY_TMO_MS = 50, RESET_TMO_MS = 1000, DEAD_TMO_MS = 300, RESET_AGAIN_MS = 2000, DEAD_AGAIN_MS = 60000, LOOK_MS = 100 }; // commands take some ms at most

    void reset(void)
    {
        if (tSocket::HAS_RESET) { // this is super crucial !
            tSocket::ResetLow();
            delay_ms(tChip::RESET_MS);
            tSocket::ResetHigh();
            delay_ms(tChip::RESET_WAIT_MS);
        }
        after_reset();
    }

    void after_reset(void)
    {
        stuck = lost = false;
        if (tSocket::HAS_RESET) wait_on_busy((dead) ? DEAD_TMO_MS : RESET_TMO_MS); // the other radio's link waits
        treset_ms = millis32();
        band = UINT8_MAX;
        this->AfterReset();
    }

    void set_up_again(void)
    {
        dead = stuck;
        if (tSocket::HAS_DCDC) this->UseDcdc();
        if (this->gconfig) Configure(this->gconfig);
    }

    void wait_on_busy(uint16_t tmo_ms)
    {
        if (stuck || !tSocket::Busy()) return;
        uint32_t tstart_ms = millis32();
        while (tSocket::Busy()) {
            if (tSocket::HAS_RESET && millis32() - tstart_ms > tmo_ms) { stuck = true; return; } // else the watchdog's restart
        }
    }

    bool stuck, dead; // dead: its reset did not help
    bool lost; // it started over by itself
    uint16_t set_to; // what tells that it is
    uint8_t band; // it is calibrated for
    uint32_t treset_ms, tlook_ms;
};


// in the place of a radio 2 the board does not have
class tRadioNone
{
  public:
    void Init(void) {}
    bool isOk(void) { return true; }
    void StartUp(tSxGlobalConfig* const config) {}
    void Configure(tSxGlobalConfig* const config) {}
    void SetRfFrequency(uint32_t RfFrequency) {}
    void LoadFrame(uint8_t* const data, uint8_t len) {}
    void SendLoaded(uint16_t tmo_ms) {}
    uint8_t ReadFrame(uint8_t* const data, uint8_t len_max) { return 0; }
    void GetPacketStatus(int8_t* const RssiSync, int8_t* const Snr) {}
    void SetToRx(void) {}
    void SetToIdle(void) {}
    void UpdateRfPower(void) {}
    int8_t RfPower_dbm(void) { return INT8_MIN; }
    int8_t GetRssiInst_dbm(void) { return -127; }
    void HandleAFC(void) {}
    bool Stuck(void) { return false; }
    bool Unstick(void) { return false; }
    void WasReset(void) {}
    void Look(void) {}
};


#endif // RADIO_BOARD_H
