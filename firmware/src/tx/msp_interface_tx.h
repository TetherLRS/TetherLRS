//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Rx Ser Link Mode = mspX: between the ground station and the link
//*******************************************************
// Whole messages pass in both directions. A display shows what the flight controller answers to the ground station, and
// asks itself for what no one else does.
#ifndef MSP_INTERFACE_TX_H
#define MSP_INTERFACE_TX_H
#pragma once


#include "../common/link_messages.h"


extern volatile uint32_t millis32(void);
extern bool connected_and_rx_setup_available(void);
extern bool serial_data_old(void);
extern tSerialPorts Serials;


// the mode's own, see link_memory_owner
struct tTxMspMemory
{
    tMspParser port; // the message coming from the ground station
    tMspParser link; // and from the flight controller
    tFifo<uint8_t,1024> to_link; // MUST hold the longest message
};


class tTxMsp
{
  public:
    void Init(tTxMspMemory* const _mem);
    void Do(void);
    void FrameLost(void) { if (mine()) mem->link.Reset(); } // bytes are missing

    void putbuf(const uint8_t* const buf, uint16_t len); // from the link
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) { take(); return mem->to_link.GetBuf(buf, len_max); } // for it
    void flush(void) { if (mine()) mem->to_link.Flush(); }

  private:
    bool mine(void) const { return link_memory_owner == this; }
    void take(void);

    tTxMspMemory* mem;

#ifdef USE_DISPLAY
    void ask(uint32_t now_ms);

    #define TX_MSP_ASK_NUM  4
    const uint16_t ask_function[TX_MSP_ASK_NUM] = { MSP2_INAV_STATUS, MSP2_INAV_ANALOG, MSP_RAW_GPS, MSP_ALTITUDE };
    uint32_t asked_ms[TX_MSP_ASK_NUM]; // by the ground station
    uint32_t ask_ms;
    uint8_t ask_n;
#endif
};


void tTxMsp::Init(tTxMspMemory* const _mem)
{
    mem = _mem;
    link_memory_owner = nullptr;
#ifdef USE_DISPLAY
    memset(asked_ms, 0, sizeof(asked_ms));
    ask_ms = 0;
    ask_n = 0;
#endif
}


void tTxMsp::take(void)
{
    if (mine()) return;
    link_memory_owner = this;
    mem->port.Init();
    mem->link.Init();
    mem->to_link.Init();
}


void tTxMsp::Do(void)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) flush(); // as with MAVLink
    if (!SERIAL_LINK_MODE_IS_MSP(link_mode_now())) return;

    take();
    if (serial_data_old()) flush();

    tMspParser* m = &mem->port;
    while (mem->to_link.HasSpace(MSP_FRAME_LEN_MAX) && Serials.serial->available()) {
        if (!m->Put(Serials.serial->getc())) continue;
        mem->to_link.PutBuf(m->buf, m->Len());
#ifdef USE_DISPLAY
        for (uint8_t n = 0; n < TX_MSP_ASK_NUM; n++) if (m->Function() == ask_function[n]) asked_ms[n] = millis32();
#endif
    }

#ifdef USE_DISPLAY
    ask(millis32());
#endif
}


void tTxMsp::putbuf(const uint8_t* const buf, uint16_t len)
{
    take();
    tMspParser* m = &mem->link;
    for (uint16_t i = 0; i < len; i++) {
        if (!m->Put(buf[i])) continue;
#ifdef USE_DISPLAY
        autopilot_info.handle_msp(m);
#endif
        if (m->Type() != MSP_TYPE_REQUEST && (m->Flag() & MSP_FLAG_SOURCE_ID_RC_LINK)) continue; // the display had asked for it
        Serials.serial->putmsg(m->buf, m->Len());
    }
}


#ifdef USE_DISPLAY
// each once a second, unless the ground station does
void tTxMsp::ask(uint32_t now_ms)
{
    if (!connected_and_rx_setup_available() || now_ms - ask_ms < 1000 / TX_MSP_ASK_NUM) return;
    ask_ms = now_ms;
    if (++ask_n >= TX_MSP_ASK_NUM) ask_n = 0;
    if (now_ms - asked_ms[ask_n] < 3500 || !mem->to_link.HasSpace(MSP_FRAME_LEN_MAX)) return;
    uint8_t buf[MSP_HEADER_LEN + 1];
    mem->to_link.PutBuf(buf, msp_message(buf, MSP_TYPE_REQUEST, MSP_FLAG_SOURCE_ID_RC_LINK, ask_function[ask_n], nullptr, 0));
}
#endif


#endif // MSP_INTERFACE_TX_H
