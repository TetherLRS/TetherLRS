//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Another set of parameters: the radio starts over with it
//*******************************************************
#ifndef CONFIG_ID_H
#define CONFIG_ID_H
#pragma once


#include <inttypes.h>
#include "../common/setup_types.h"


#define CONFIG_ID_PAUSE_MS  750 // the display's keys step through them


class tConfigId
{
  public:
    void Init(void) { wanted = SETUP_CONFIG_NUM; }

    void Change(uint8_t config_id)
    {
        wanted = (config_id != Config.ConfigId) ? config_id : SETUP_CONFIG_NUM;
        tlast_ms = millis32();
    }

    bool Do(void) // true: it is in the setup, which is to be stored
    {
        if (wanted >= SETUP_CONFIG_NUM || millis32() - tlast_ms <= CONFIG_ID_PAUSE_MS) return false;
        Setup._ConfigId = wanted;
        wanted = SETUP_CONFIG_NUM;
        return true;
    }

  private:
    uint8_t wanted; // SETUP_CONFIG_NUM: none
    uint32_t tlast_ms;
};


#endif // CONFIG_ID_H
