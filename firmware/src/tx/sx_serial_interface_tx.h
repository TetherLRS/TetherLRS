//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// SX Serial Interface
//********************************************************
#ifndef SX_SERIAL_INTERFACE_TX_H
#define SX_SERIAL_INTERFACE_TX_H
#pragma once


extern bool serial_link_up(void);
extern tSetup Setup;
extern tGlobalConfig Config;
extern tSerialPorts Serials;
extern tTxMavlink mavlink;
extern tTxMsp msp;


class tTxSxSerial : public tSerialBase
{
  public:
    void Init(void);

    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) override;
    void putbuf(uint8_t* const buf, uint16_t len) override { putbuf_from(0, buf, len); }
    void putbuf_from(uint8_t slot, uint8_t* const buf, uint16_t len); // a receiver's data, its slot keeps its stream apart
    uint16_t tx_room(void) override { return (serial_link_up()) ? ser->tx_room() : UINT16_MAX; }
    void flush(void) override;
    void discard(void);

    // for data that came compressed, it can wait: it goes to the port also when there is no link any more, but a message has to
    // go through the parser, and the port take it whole
    void put_unpacked(uint8_t slot, uint8_t* const buf, uint16_t len);
    uint16_t unpacked_room(void);

  private:
    // with several receivers the loopback test is with one, and the others' data is not the tool's
    bool not_tested(uint8_t slot) const { return Setup.Rx.Test == RX_TEST_LOOPBACK && slot != tx_rx_selected(); }

    tSerialBase* ser;
};


void tTxSxSerial::Init(void)
{
    tSerialBase::Init();

    ser = Serials.serial; // already sorted out in serialports.Init()
    if (!ser) while(1){} // must not happen
}


uint16_t tTxSxSerial::getbuf(uint8_t* const buf, uint16_t len_max)
{
    if (!serial_link_up()) return 0;

    if (SERIAL_LINK_MODE_IS_MAVLINK(link_mode_now())) {
        return mavlink.getbuf(buf, len_max); // get from serial via MAVLink parser
    }
    if (SERIAL_LINK_MODE_IS_MSP(link_mode_now())) {
        return msp.getbuf(buf, len_max); // get from serial via MSP parser
    }
    return ser->getbuf(buf, len_max); // get from serial
}


void tTxSxSerial::putbuf_from(uint8_t slot, uint8_t* const buf, uint16_t len)
{
    if (!serial_link_up() || not_tested(slot)) return;

    if (SERIAL_LINK_MODE_IS_MAVLINK(link_mode_now())) { // this has to go via the parser
        mavlink.putbuf(slot, buf, len);
        return;
    }
    if (SERIAL_LINK_MODE_IS_MSP(link_mode_now())) { // this has to go via the parser
        msp.putbuf(buf, len);
        return;
    }
    ser->putmsg(buf, len);
}


void tTxSxSerial::put_unpacked(uint8_t slot, uint8_t* const buf, uint16_t len)
{
    if (link_mode_now() != SERIAL_LINK_MODE_TRANSPARENT) putbuf_from(slot, buf, len); else if (!not_tested(slot)) ser->putmsg(buf, len);
}


uint16_t tTxSxSerial::unpacked_room(void)
{
    uint16_t room = ser->tx_room();
    if (link_mode_now() == SERIAL_LINK_MODE_TRANSPARENT) return room;
    if (!serial_link_up()) return UINT16_MAX;
    bool is_mavlink = SERIAL_LINK_MODE_IS_MAVLINK(link_mode_now());
    if (!link_message_fits(room, (is_mavlink) ? LINK_MAVLINK_LEN_MAX : MSP_FRAME_LEN_MAX)) return 0;
    return (is_mavlink && mavlink.put_waiting()) ? 0 : UINT16_MAX; // the parser first, it holds a cycle's data
}


void tTxSxSerial::flush(void)
{
    mavlink.flush(); // we don't distinguish here, can't harm to always flush MAVLink handler
    msp.flush(); // we don't distinguish here, can't harm to always flush MSP handler
    ser->flush();
}


// what waits for the link; the MAVLink and MSP handlers read the port all the time, and drop it themselves. No flush: with
// the CLI on the same port that would take its bytes too
void tTxSxSerial::discard(void)
{
    if (SERIAL_LINK_MODE_IS_MAVLINK(link_mode_now()) || SERIAL_LINK_MODE_IS_MSP(link_mode_now())) return;
    uint8_t buf[64];
    while (ser->getbuf(buf, sizeof(buf))) {}
}


#endif // SX_SERIAL_INTERFACE_TX_H
