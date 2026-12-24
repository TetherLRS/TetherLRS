//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The board's radios, sx and sx2: which chips they are
//*******************************************************
#ifndef SX12XX_DRIVER_H
#define SX12XX_DRIVER_H
#pragma once


#include "../hal/hal.h"
#include "../airtime.h"


#ifdef DEVICE_HAS_I2C_DAC
class tI2cDac : public tI2cBase
{
  public:
    void Init(void) override
    {
        i2c_init();
        i2c_setdeviceadr(SX_PA_DAC_I2C_DEVICE_ADR);
        HAL_StatusTypeDef res = i2c_device_ready();
        initialized = (res == HAL_OK);
    }

    bool put_buf_blocking(uint8_t device_adr, uint8_t* buf, uint16_t len) override
    {
        if (!initialized) return false;
        i2c_setdeviceadr(device_adr);
        HAL_StatusTypeDef res = i2c_put_buf_blocked(buf, len);
        return (res == HAL_OK);
    }
};

tI2cDac dac;
#endif


#ifdef DEVICE_HAS_INTERNAL_DAC_TWOCHANNELS
class tInternalDac : public tInternalDacBase
{
  public:
    void Init(void) override
    {
        dac_init(SX_PA_DAC);
        dac_config_channel(SX_PA_DAC, SX_PA_DAC_CHANNEL1, SX_PA_DAC_IO1);
        dac_config_channel(SX_PA_DAC, SX_PA_DAC_CHANNEL2, SX_PA_DAC_IO2);
    }

    void put_channel1(uint16_t value) override
    {
        dac_write_channel(SX_PA_DAC, SX_PA_DAC_CHANNEL1, value);
    }

    void put_channel2(uint16_t value) override
    {
        dac_write_channel(SX_PA_DAC, SX_PA_DAC_CHANNEL2, value);
    }
};

tInternalDac dac;
#endif


#include "radio_board.h"

#if defined DEVICE_HAS_SX126x || defined DEVICE_HAS_DUAL_SX126x_SX126x
  #include "sx126x_driver.h"
  typedef Sx126xDriver tChip1;
  typedef Sx126xDriver tChip2;
#elif defined DEVICE_HAS_DUAL_SX126x_SX128x
  #include "sx126x_driver.h"
  #include "sx128x_driver.h"
  typedef Sx126xDriver tChip1;
  typedef Sx128xDriver tChip2;
#elif defined DEVICE_HAS_SX127x
  #include "sx127x_driver.h"
  typedef Sx127xDriver tChip1;
  typedef Sx127xDriver tChip2;
#elif defined DEVICE_HAS_LR11xx
  #include "lr11xx_driver.h"
  typedef Lr11xxDriver tChip1;
  typedef Lr11xxDriver tChip2;
#elif defined DEVICE_HAS_LR20xx
  #include "lr20xx_driver.h"
  typedef Lr20xxDriver tChip1;
  typedef Lr20xxDriver tChip2;
#else
  #include "sx128x_driver.h"
  typedef Sx128xDriver tChip1;
  typedef Sx128xDriver tChip2;
#endif

typedef tRadio<tChip1, tSocket1> tRadio1;
#ifdef USE_SX2
typedef tRadio<tChip2, tSocket2> tRadio2;
#else
typedef tRadioNone tRadio2;
#endif

extern tRadio1 sx;
extern tRadio2 sx2;


#endif // SX12XX_DRIVER_H
