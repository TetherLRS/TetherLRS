//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
//*******************************************************
// SX Serial Interface
//********************************************************
#ifndef SX_SERIAL_INTERFACE_RX_H
#define SX_SERIAL_INTERFACE_RX_H
#pragma once


extern tSetup Setup;


#include "serial_out2.h"

extern tRxSerialOut2 serial_out2;


class tRxSxSerial : public tSerialBase
{
  public:
    void Init(void)
    {
        tSerialBase::Init();
    }

    // how much waits for the link, the ground leaves room for it
    uint16_t queued(void)
    {
        if (SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode)) return mavlink.queued();
        if (SERIAL_LINK_MODE_IS_MSP(Setup.Rx.SerialLinkMode)) return msp.queued();
        return serial->bytes_available();
    }

    // all at once: byte by byte a full frame took an ESP8285 0.4 ms, while the ground waits for the answer
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) override
    {
        if (SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode)) {
            return mavlink.getbuf(buf, len_max); // get from serial via MAVLink parser
        }
        if (SERIAL_LINK_MODE_IS_MSP(Setup.Rx.SerialLinkMode)) {
            return msp.getbuf(buf, len_max); // get from serial via MSP parser
        }
        uint16_t len = serial->getbuf(buf, len_max); // get from serial
        rxcli_listen(buf, len);
        return len;
    }

    // the link has no use for the data now, but a command to the receiver in it still arrives
    void discard(void)
    {
        uint8_t buf[64];
        while (getbuf(buf, sizeof(buf))) {}
    }

    void putbuf(uint8_t* const buf, uint16_t len) override
    {
        serial_out2.putbuf(buf, len); // the link's data as it came, whatever the mode
        if (SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode)) {
            for (uint16_t i = 0; i < len; i++) mavlink.putc(buf[i]); // send to serial via MAVLink parser
            return;
        }
        if (SERIAL_LINK_MODE_IS_MSP(Setup.Rx.SerialLinkMode)) {
            for (uint16_t i = 0; i < len; i++) msp.putc(buf[i]); // send to serial via MSP parser
            return;
        }
        serial->putmsg(buf, len); // send to serial
    }

    uint16_t tx_room(void) override { return serial->tx_room(); }

    // for data that came compressed, it can wait for the port to take a message whole
    uint16_t unpacked_room(void)
    {
        uint16_t room = serial->tx_room();
        if (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT) return room;
        bool is_mavlink = SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode);
        return (link_message_fits(room, (is_mavlink) ? LINK_MAVLINK_LEN_MAX : MSP_FRAME_LEN_MAX)) ? UINT16_MAX : 0;
    }

    void flush(void) override
    {
        mavlink.flush(); // we don't distinguish here, can't harm to always flush MAVLink handler
        msp.flush(); // we don't distinguish here, can't harm to always flush MSP handler
        serial->flush();
    }
};


#endif // SX_SERIAL_INTERFACE_RX_H
