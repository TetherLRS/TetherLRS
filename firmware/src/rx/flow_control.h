//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// How much the autopilot may send
//*******************************************************
// An autopilot adapts the rates of its telemetry to the radio: RADIO_STATUS has a field, txbuf, for how empty the radio's
// buffer is in percent. What it does with it:
//            slower much   slower      as it is    faster      much faster
//  ArduPilot 0..19         20..49      50..90      91..95      96..100        and below 50 no parameters
//  PX4       0..24         25..34      35..50      51..100     51..100
// The real fill would let it swing. So it is told what brings the use of the link to 75..85 %, once a second, and at once
// when bytes pile up: a list of parameters or a log comes in one go.
// The method is mLRS's (OlliW, "method C", and brad112358's for PX4).
#ifndef FLOW_CONTROL_H
#define FLOW_CONTROL_H
#pragma once


#include <inttypes.h>


typedef struct {
    uint16_t much; // so many bytes waiting are a pile,
    uint16_t too_much; // these one that grows,
    uint16_t little; // and it is gone; 0: two frames
    uint8_t pause_ms; // between two changes
    uint8_t txbuf_much; // what stops the parameters and leaves the rates
    uint8_t txbuf_little; // and what lets them go on
    uint16_t again_ms; // when the link has room: so soon the next step up
} tFlowRules;

const tFlowRules flow_ardupilot = { 1024, 1024, 384, 100, 50, 51, 333 };
const tFlowRules flow_px4 = { 800, 1400, 0, 0, 33, 93, 200 };


class tRxFlowControl
{
  public:
    void Init(uint32_t now_ms)
    {
        told_ms = now_ms;
        sent = 0;
        pile = PILE_NONE;
        fresh = 1000;
        fresh_slack = 0;
    }

    // to the link
    void Sent(uint16_t len) { if (sent < 1000000) sent += len; } // far more than a second's, and it can be multiplied below

    // no link: no change
    bool Idle(uint32_t now_ms, uint8_t* const txbuf)
    {
        *txbuf = 50;
        if (now_ms - told_ms < 1000) return false;
        told_ms = now_ms;
        sent = 0;
        return true;
    }

    // true: the autopilot is to be told. waiting: bytes the link has not taken yet; data_len: so many go in a frame,
    // every frame_ms; fresh_1000: of 1000 frames so many arrive
    bool Do(uint32_t now_ms, const tFlowRules* const r, uint32_t waiting, uint16_t data_len, uint16_t frame_ms, uint16_t fresh_1000, uint8_t* const txbuf)
    {
        uint32_t dt_ms = now_ms - told_ms;
        bool tell = (dt_ms >= 1000);
        bool gone = false;
        if (!tell && dt_ms >= ((pile == PILE_GROWS) ? 100 : r->pause_ms)) {
            uint8_t was = pile;
            switch (pile) {
            case PILE_NONE:
                if (waiting > r->much) pile = PILE;
                break;
            case PILE:
                if (waiting > r->too_much) pile = PILE_GROWS;
                else if (waiting < ((r->little) ? r->little : 2 * data_len)) { pile = PILE_NONE; gone = true; }
                break;
            case PILE_GROWS:
                if (waiting < r->too_much) pile = PILE;
                tell = true;
                break;
            }
            if (pile != was) tell = true;
        }
        if (!tell) return false;

        told_ms = now_ms;
        *txbuf = (pile == PILE_GROWS) ? 0 : (pile == PILE) ? r->txbuf_much : (gone) ? r->txbuf_little : by_use(data_len, frame_ms, fresh_1000);
        if (pile == PILE_NONE && *txbuf == 100) { // the measurement goes on, with what of it is of the time left
            told_ms -= 1000 - r->again_ms;
            sent = sent * (1000 - r->again_ms) / 1000;
        } else {
            sent = 0;
        }
        return true;
    }

  private:
    enum { PILE_NONE = 0, PILE, PILE_GROWS };

    // of what the link carried in the last second
    uint8_t by_use(uint16_t data_len, uint16_t frame_ms, uint16_t fresh_1000)
    {
        // a link that loses frames carries less. Small changes are taken over only now and then
        int16_t d = fresh_1000 - fresh;
        if (d < -fresh_slack || d > fresh_slack) { fresh = fresh_1000; fresh_slack = 10; } else if (fresh_slack) fresh_slack--;
        uint32_t most = (uint32_t)((fresh < 500) ? 500 : fresh) * data_len / ((frame_ms) ? frame_ms : 1);
        uint32_t use = (most) ? sent * 100 / most : 100;

        if (use > 95) return 0;
        if (use > 85) return 30;
        if (use >= 75) return 50;
        if (use >= 60) return 91;
        return 100;
    }

    uint32_t told_ms;
    uint32_t sent; // bytes since then
    uint8_t pile;
    int16_t fresh;
    int16_t fresh_slack;
};


#endif // FLOW_CONTROL_H
