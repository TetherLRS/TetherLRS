//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The board's fan: by the power, or by the temperature where there is a sensor
//*******************************************************
#ifndef FAN_H
#define FAN_H
#pragma once


#include "common_types.h"
#include "hal/hal.h"


#define FAN_ON_DC   500 // 50.0 C
#define FAN_OFF_DC  400


class tFan
{
  public:
    void Init(void)
    {
#ifdef USE_FAN
        fan_init();
#endif
        dbm = POWER_MIN;
    }

    void SetPower(int8_t power_dbm)
    {
#ifdef DEVICE_HAS_FAN_ONOFF
        if (power_dbm != dbm) fan_set_power(power_dbm);
#endif
        dbm = power_dbm;
    }

    void Tick_ms(void)
    {
#ifdef DEVICE_HAS_FAN_TEMPCONTROLLED_ONOFF
        int16_t temp_dC = fan_tempsensor_read_dC();
        if (temp_dC > FAN_ON_DC) fan_on();
        if (temp_dC < FAN_OFF_DC) fan_off();
#endif
    }

  private:
    int8_t dbm;
};


#endif // FAN_H
