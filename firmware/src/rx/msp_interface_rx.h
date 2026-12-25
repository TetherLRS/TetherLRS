//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
// after mLRS's MSP handling, Copyright (c) OlliW, www.olliw.eu
//*******************************************************
// Rx Ser Link Mode = mspX: between the flight controller and the link
//*******************************************************
// Whole messages pass in both directions. INAV is told how the link is, for its OSD, and can start a bind or restart the
// receiver into its boot loader.
#ifndef MSP_INTERFACE_RX_H
#define MSP_INTERFACE_RX_H
#pragma once


#include "../common/link_messages.h"


extern volatile uint32_t millis32(void);
extern bool connected(void);
extern bool serial_data_old(void);

void rxcli_listen(const uint8_t* const buf, uint16_t len); // rx_cli.h


#define MSP_REBOOT_MAGIC  1234321


// the mode's own, see link_memory_owner
struct tRxMspMemory
{
    tMspParser port; // the message coming from the flight controller
    tMspParser link; // and from the ground
    tFifo<uint8_t,1024> to_link; // MUST hold the longest message
};


class tRxMsp
{
  public:
    void Init(tRxMspMemory* const _mem);
    void Do(void);
    void FrameLost(void) { if (mine()) mem->link.Reset(); } // bytes are missing

    void putbuf(const uint8_t* const buf, uint16_t len); // from the link
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) { take(); return mem->to_link.GetBuf(buf, len_max); } // for it
    uint16_t queued(void) { take(); return mem->to_link.Available() + serial->bytes_available(); }
    void flush(void) { if (mine()) mem->to_link.Flush(); }

  private:
    bool mine(void) const { return link_memory_owner == this; }
    void take(void);
    bool for_ground(tMspParser* const m);
    void send(uint8_t type, uint8_t flag, uint16_t function, const void* const payload, uint8_t len);
    void send_link_stats(uint32_t now_ms);
    void send_link_info(uint32_t now_ms);

    tRxMspMemory* mem;
    bool stats_refused; // by a flight controller that does not know them
    bool info_refused;
    uint32_t stats_ms;
    uint32_t info_ms;
    int8_t info_power_dbm;
    bool reboot;
    uint32_t reboot_ms;
};


void tRxMsp::Init(tRxMspMemory* const _mem)
{
    mem = _mem;
    link_memory_owner = nullptr;
    stats_refused = info_refused = false;
    stats_ms = info_ms = 0;
    info_power_dbm = INT8_MAX;
    reboot = false;
}


void tRxMsp::take(void)
{
    if (mine()) return;
    link_memory_owner = this;
    mem->port.Init();
    mem->link.Init();
    mem->to_link.Init();
}


void tRxMsp::Do(void)
{
    if (!SERIAL_LINK_MODE_IS_MSP(Setup.Rx.SerialLinkMode)) return;

    uint32_t now_ms = millis32();
    take();
    if (serial_data_old()) flush();

    while (mem->to_link.HasSpace(MSP_FRAME_LEN_MAX) && serial->available()) {
        uint8_t c = serial->getc();
        rxcli_listen(&c, 1);
        if (mem->port.Put(c) && for_ground(&mem->port)) mem->to_link.PutBuf(mem->port.buf, mem->port.Len());
    }

    if (connected()) {
        send_link_stats(now_ms);
        send_link_info(now_ms);
    }

    if (reboot && now_ms - reboot_ms > 1000) { // the answer leaves first
        safe_start_leave();
        BootLoaderInit();
    }
}


// false: it is for the receiver
bool tRxMsp::for_ground(tMspParser* const m)
{
    switch (m->Type()) {
    case MSP_TYPE_RESPONSE:
        if (m->Function() == MSP2_RX_BIND && m->IsV2()) { // a request, but it comes as a response
            bind.Start();
            return false;
        }
        break;

    case MSP_TYPE_ERROR:
        if (m->Function() == MSP2_COMMON_SET_MSP_RC_LINK_STATS) { stats_refused = true; return false; }
        if (m->Function() == MSP2_COMMON_SET_MSP_RC_INFO) { info_refused = true; return false; }
        break;

    case MSP_TYPE_REQUEST:
        if (m->Function() == MSP_REBOOT && m->IsV2()) {
            uint32_t magic = 0;
            if (m->PayloadLen() >= sizeof(magic)) memcpy(&magic, m->Payload(), sizeof(magic));
            if (serial->has_systemboot() && magic == MSP_REBOOT_MAGIC) {
                reboot = true;
                reboot_ms = millis32();
                send(MSP_TYPE_RESPONSE, MSP_FLAG_SOURCE_ID_RC_LINK, MSP_REBOOT, nullptr, 0);
            }
            return false;
        }
        break;
    }
    return true;
}


void tRxMsp::putbuf(const uint8_t* const buf, uint16_t len)
{
    take();
    for (uint16_t i = 0; i < len; i++) {
        if (mem->link.Put(buf[i])) serial->putmsg(mem->link.buf, mem->link.Len());
    }
}


void tRxMsp::send(uint8_t type, uint8_t flag, uint16_t function, const void* const payload, uint8_t len)
{
    uint8_t buf[MSP_HEADER_LEN + 32 + 1];
    serial->putmsg(buf, msp_message(buf, type, flag, function, payload, len));
}


// not often, it is a load for the flight controller
void tRxMsp::send_link_stats(uint32_t now_ms)
{
    if (stats_refused || now_ms - stats_ms < 200) return;
    stats_ms = now_ms;

    tMspRcLinkStats p = {};
    p.valid_link = 1;
    p.uplink_rssi_perc = msp_rssi_percent(stats.GetLastRssi(), link_sensitivity_dbm());
    p.uplink_rssi = msp_rssi_positive(stats.GetLastRssi());
    p.downlink_link_quality = stats.received_LQ_serial;
    p.uplink_link_quality = stats.GetLQ_link();
    int8_t snr = stats.GetLastSnr();
    p.uplink_snr = (snr == SNR_INVALID) ? 0 : snr; // FSK and FLRC have none, and MSP no word for that
    send(MSP_TYPE_REQUEST, MSP_FLAG_SOURCE_ID_RC_LINK | MSP_FLAG_NO_RESPONSE, MSP2_COMMON_SET_MSP_RC_LINK_STATS, &p, sizeof(p));
}


void tRxMsp::send_link_info(uint32_t now_ms)
{
    int8_t power_dbm = radios_power_dbm();
    if (info_refused || (now_ms - info_ms < 2500 && power_dbm == info_power_dbm)) return;
    info_ms = now_ms;
    info_power_dbm = power_dbm;

    tMspRcInfo p = {};
    p.uplink_tx_power = p.downlink_tx_power = cvt_power(power_dbm); // the ground's is not known, the receiver's stands for it
    frequency_band_str_to_strbuf(p.band, Config.FrequencyBand, sizeof(p.band));
    mode_str_to_strbuf(p.mode, Config.Mode, sizeof(p.mode));
    send(MSP_TYPE_REQUEST, MSP_FLAG_SOURCE_ID_RC_LINK | MSP_FLAG_NO_RESPONSE, MSP2_COMMON_SET_MSP_RC_INFO, &p, sizeof(p));
}


#endif // MSP_INTERFACE_RX_H
