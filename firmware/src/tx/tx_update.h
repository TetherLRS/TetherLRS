//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The CLI's update rx: a new firmware for the receiver, from the tool on this port over the link
//*******************************************************
// The bytes that come go to the selected receiver as they are, its answers come back: common/update_frames.h
#ifndef TX_UPDATE_H
#define TX_UPDATE_H
#pragma once


#include "../common/update_frames.h"


class tTxUpdate
{
  public:
    void Init(tSerialBase* const _com) { com = _com; on = false; }

    void Start(void) { on = true; tlast_ms = millis32(); }

    bool On(void) const { return on; }

    uint8_t Read(uint8_t* const payload, uint8_t len_max)
    {
        uint8_t len = com->getbuf(payload, len_max);
        if (len) tlast_ms = millis32();
        return len;
    }

    void Write(uint8_t* const data, uint8_t len) { if (on) com->putbuf(data, len); }

    // the CLI's, each cycle: false once it is over
    bool Do(void)
    {
        uint32_t tnow_ms = millis32();
        if (!slot_connected(tx_rx_selected())) { // it would be old when the receiver is back
            while (com->available()) { com->getc(); tlast_ms = tnow_ms; }
        }
        if (tnow_ms - tlast_ms >= UPDATE_TMO_MS) on = false;
        return on;
    }

  private:
    tSerialBase* com;
    bool on;
    uint32_t tlast_ms; // of the tool's last byte
};


extern tTxUpdate rx_update;


#endif // TX_UPDATE_H
