//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Transmit diversity: the antenna to send with. The one to receive with is receive_antenna(), radios.h
//********************************************************
#ifndef DIVERSITY_H
#define DIVERSITY_H
#pragma once


#include <inttypes.h>


//-------------------------------------------------------
// Transmit Diversity Estimator Class
//-------------------------------------------------------

class tTDiversity
{
  public:
    void Init(uint16_t _frame_rate_ms);
    void DoEstimate(uint8_t link_rx1_status, uint8_t link_rx2_status, int8_t rssi1, int8_t rssi2);
    uint8_t Antenna(void) { return proposed_antenna; }
    void SetAntenna(uint8_t antenna) { proposed_antenna = antenna; }

  private:
    int16_t frame_rate_ms;

    int16_t estimator_value;
    int16_t estimator_step_last;
    uint8_t invalid1_cnt;
    uint8_t invalid2_cnt;

    uint8_t proposed_antenna;

    uint32_t _seed;
    uint16_t prng(void);
};


#endif // DIVERSITY_H
