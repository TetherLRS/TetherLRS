//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// The radios, one or two, as the link sees them
//*******************************************************
// The link says what to do and by which antenna, ANTENNA_1 is radio 1 and ANTENNA_2 radio 2. With one radio the second
// one is a dummy and the calls for it cost nothing.
// The radios' interrupts only mark, the loop reads the radio: two radios on one SPI bus must not talk over each other.
// What a chip's flags say becomes an event, the same for every chip, which each end handles in its radio_event().
#ifndef RADIOS_H
#define RADIOS_H
#pragma once


#include "diversity.h"


tAntennaChoice tdiversity; // the antenna to send with
#ifdef DEVICE_HAS_ANTENNA_SWITCH
tAntennaChoice antsw; // where one radio has a switch for two
#endif

uint8_t link_rx_status[2]; // RX_STATUS_ENUM, the best this cycle by antenna


void rx_status_clear(void) { link_rx_status[ANTENNA_1] = link_rx_status[ANTENNA_2] = RX_STATUS_NONE; }


//-------------------------------------------------------
// Both radios
//-------------------------------------------------------

#if defined ESP32 && defined SX_RESET && defined SX2_RESET // no STM32 board has it
const bool RADIOS_ONE_RESET = (SX_RESET == SX2_RESET); // one pin for both
#else
const bool RADIOS_ONE_RESET = false;
#endif


void radios_init(void)
{
    sx.Init();
    sx2.Init();
    if (RADIOS_ONE_RESET) sx.WasReset();
}


void radios_check(void)
{
    if (!sx.isOk()) fail_radio(ANTENNA_1);
    if (!sx2.isOk()) fail_radio(ANTENNA_2);
}


// the ones the link uses; a no-op for one that has started
void radios_start(void)
{
    IF_SX(sx.StartUp(&Config.Sx));
    IF_SX2(sx2.StartUp(&Config.Sx2));
}


void radios_idle(void)
{
    sx.SetToIdle();
    sx2.SetToIdle();
}


void radio_tune(uint8_t antenna)
{
    uint32_t freq_reg = radio_freq_reg(antenna, fhss.CurrKHz(antenna));
    if (antenna == ANTENNA_1) sx.SetRfFrequency(freq_reg); else sx2.SetRfFrequency(freq_reg);
}


// each loop: a radio that hung misses some frames, and the link goes on. The reset took its frequency too, and a frame
// may be due in this very cycle
void radios_unstick(void)
{
    if (sx.Unstick()) {
        event_log.RadioHung();
        radio_tune(ANTENNA_1);
        if (RADIOS_ONE_RESET) { sx2.WasReset(); radio_tune(ANTENNA_2); }
    }
    if (sx2.Unstick()) {
        event_log.RadioHung();
        radio_tune(ANTENNA_2);
        if (RADIOS_ONE_RESET) { sx.WasReset(); radio_tune(ANTENNA_1); }
    }
}


uint8_t radios_stuck(void) { return ((sx.Stuck()) ? 0x01 : 0) | ((sx2.Stuck()) ? 0x02 : 0); } // a bit per radio


void radios_tune(void)
{
    sx.Look();
    sx2.Look();
    radio_tune(ANTENNA_1);
    radio_tune(ANTENNA_2);
}


void radios_listen(void)
{
    IF_ANTENNA1(sx.SetToRx());
    IF_ANTENNA2(sx2.SetToRx());
}


int8_t radios_power_dbm(void) { return SX_OR_SX2(sx.RfPower_dbm(), sx2.RfPower_dbm()); }


//-------------------------------------------------------
// One radio
//-------------------------------------------------------

void radio_idle(uint8_t antenna) { if (antenna == ANTENNA_1) sx.SetToIdle(); else sx2.SetToIdle(); }

void radio_listen(uint8_t antenna) { if (antenna == ANTENNA_1) sx.SetToRx(); else sx2.SetToRx(); }

void radio_follow_frequency(uint8_t antenna) { if (antenna == ANTENNA_1) sx.HandleAFC(); else sx2.HandleAFC(); }

int8_t radio_rssi(uint8_t antenna) { return (antenna == ANTENNA_1) ? stats.last_rssi1 : stats.last_rssi2; }

int8_t radio_snr(uint8_t antenna) { return (antenna == ANTENNA_1) ? stats.last_snr1 : stats.last_snr2; }


//-------------------------------------------------------
// Frames
//-------------------------------------------------------

uint8_t radio_read_frame(uint8_t antenna, void* const data, uint8_t len_max) // returns the frame's length
{
    if (antenna == ANTENNA_1) return sx.ReadFrame((uint8_t*)data, len_max);
    return sx2.ReadFrame((uint8_t*)data, len_max);
}


// the last frame's signal, into the stats
void radio_read_signal(uint8_t antenna)
{
    if (antenna == ANTENNA_1) {
        sx.GetPacketStatus(&stats.last_rssi1, &stats.last_snr1);
    } else {
        sx2.GetPacketStatus(&stats.last_rssi2, &stats.last_snr2);
    }
}


// A frame goes into the radio while there is time, which has to be idle, and out of it when it is due.
// One frame, by the antenna or by both radios as the link is set up
void radio_load_frame(uint8_t antenna, void* const data, uint8_t len)
{
    if (Config.TransmitBoth || antenna == ANTENNA_1) sx.LoadFrame((uint8_t*)data, len);
    if (Config.TransmitBoth || antenna == ANTENNA_2) sx2.LoadFrame((uint8_t*)data, len);
}


// what is in outFrame: one frame, or with lanes one for each radio
void radio_load_out_frames(uint8_t antenna, bool lanes)
{
#ifdef USE_SX2
    if (lanes) {
        sx.LoadFrame(FRAME_AIR(&outFrame[LINK_LANE_A]), outFrame[LINK_LANE_A].len);
        sx2.LoadFrame(FRAME_AIR(&outFrame[LINK_LANE_B]), outFrame[LINK_LANE_B].len);
        return;
    }
#endif
    radio_load_frame(antenna, FRAME_AIR(&outFrame[LINK_LANE_A]), outFrame[LINK_LANE_A].len);
}


void radio_send_loaded(uint8_t antenna)
{
    if (Config.TransmitBoth || antenna == ANTENNA_1) sx.SendLoaded(SEND_FRAME_TMO_MS);
    if (Config.TransmitBoth || antenna == ANTENNA_2) sx2.SendLoaded(SEND_FRAME_TMO_MS);
}


// the radios may not send now: the try of what is in outFrame did not count
void out_frames_held(tLinkSender* const sender, bool lanes)
{
    for (uint8_t lane = 0; lane < ((lanes) ? LINK_LANE_NUM : 1); lane++) {
        if (frame_has_payload(&outFrame[lane])) sender->arq[lane].NotSent();
    }
}


tFrame* in_frame(uint8_t antenna) { return &inFrame[(antenna == ANTENNA_1) ? LINK_LANE_A : LINK_LANE_B]; }


#include "regulatory.h"

tRegulatory regulatory;


// true: the radios that send may do so now, each on its own channel
bool transmit_go(uint8_t antenna, uint8_t len1, uint8_t len2)
{
    uint32_t khz[2] = { fhss.CurrKHz(ANTENNA_1), fhss.CurrKHz(ANTENNA_2) };
    uint8_t len[2] = { len1, (Config.TransmitBoth) ? len2 : len1 };
    return regulatory.TxGo((Config.TransmitBoth) ? 0x03 : (1 << antenna), khz, len);
}


// true: transmit_go() will listen on the channel first
bool transmit_listens_first(uint8_t antenna)
{
    if ((Config.TransmitBoth || antenna == ANTENNA_1) && regulatory.CcaNeeded(ANTENNA_1, fhss.CurrKHz(ANTENNA_1))) return true;
    return (Config.TransmitBoth || antenna == ANTENNA_2) && regulatory.CcaNeeded(ANTENNA_2, fhss.CurrKHz(ANTENNA_2));
}


//-------------------------------------------------------
// Antennas
//-------------------------------------------------------

void antennas_init(void)
{
    rx_status_clear();
    tdiversity.Init(Config.frame_rate_ms);
#ifdef DEVICE_HAS_ANTENNA_SWITCH
    antsw.Init(Config.frame_rate_ms);
    sx_antenna_switch_set(antsw.Antenna());
#endif
}


// the better copy of a frame both radios heard: a valid one before one that could not be read, then the stronger
uint8_t receive_antenna(void)
{
    if (!USE_ANTENNA2) return ANTENNA_1;
    if (!USE_ANTENNA1) return ANTENNA_2;
    if (link_rx_status[ANTENNA_1] != link_rx_status[ANTENNA_2]) {
        return (link_rx_status[ANTENNA_1] > link_rx_status[ANTENNA_2]) ? ANTENNA_1 : ANTENNA_2;
    }
    return (stats.last_rssi1 > stats.last_rssi2) ? ANTENNA_1 : ANTENNA_2;
}


// once a cycle, from what each antenna heard: the one to send with, and to hear with where a switch chooses it
void antennas_update(bool valid)
{
#ifdef DEVICE_HAS_ANTENNA_SWITCH
    antsw.One(valid, stats.last_rssi1);
    sx_antenna_switch_set(antsw.Antenna());
#endif
    if (TRANSMIT_USE_ANTENNA1 && TRANSMIT_USE_ANTENNA2) {
        tdiversity.Both(link_rx_status[ANTENNA_1] == RX_STATUS_VALID, link_rx_status[ANTENNA_2] == RX_STATUS_VALID, stats.last_rssi1, stats.last_rssi2);
    } else {
        tdiversity.SetAntenna((TRANSMIT_USE_ANTENNA2) ? ANTENNA_2 : ANTENNA_1);
    }
}


//-------------------------------------------------------
// Interrupts and events
//-------------------------------------------------------

typedef enum {
    RADIO_EVENT_SENT    = 0x01, // the frame is out
    RADIO_EVENT_FRAME   = 0x02, // a frame of this link came
    RADIO_EVENT_FOREIGN = 0x04, // one of another link: the radio stands by now
    RADIO_EVENT_ERROR   = 0x08, // anything else, which should not happen
} RADIO_EVENT_ENUM;

volatile bool radio_pending[2]; // the interrupt came, the radio is not read yet
volatile uint16_t radio_mark_us[2]; // when, micros16()
uint8_t radio_events[2]; // read, not handled yet
#ifdef STM32WL
volatile uint32_t radio_isr_status;
#endif


IRQHANDLER(
void SX_DIO_EXTI_IRQHandler(void)
{
    sx_dio_exti_isr_clearflag();
    radio_mark_us[ANTENNA_1] = MICROS16_ISR();
#ifdef DEVICE_IS_RECEIVER
    rxclock_mark(ANTENNA_1);
#endif
#ifdef STM32WL // level triggered: it would fire again until the radio's flags are cleared; this radio has its own SPI
    radio_isr_status = sx.GetAndClearIrqStatus(tRadio1::IRQ_EVERY);
#endif
    radio_pending[ANTENNA_1] = true;
})
#ifdef USE_SX2
IRQHANDLER(
void SX2_DIO_EXTI_IRQHandler(void)
{
    sx2_dio_exti_isr_clearflag();
    radio_mark_us[ANTENNA_2] = MICROS16_ISR();
#ifdef DEVICE_IS_RECEIVER
    rxclock_mark(ANTENNA_2);
#endif
    radio_pending[ANTENNA_2] = true;
})
#endif


bool radios_pending(void) { return radio_pending[ANTENNA_1] || radio_pending[ANTENNA_2]; }


void radios_forget_events(void)
{
    radio_pending[ANTENNA_1] = radio_pending[ANTENNA_2] = false;
    radio_events[ANTENNA_1] = radio_events[ANTENNA_2] = 0;
}


// a link's frame begins with its sync word, one of a bind with the other end's signature
bool is_own_frame(const uint8_t* const head)
{
    if (bind.IsInBind()) return tBind::IsPeerFrame(head);
    return memcmp(head, &Config.FrameSyncWord, 2) == 0;
}


// what the chip's flags say; for a frame its first bytes tell whose it is
template <class tAny>
uint8_t radio_event_from(tAny& radio, uint32_t status)
{
    if (!status) return 0;

    uint8_t ev = 0;
    if (status & tAny::IRQ_SENT) ev |= RADIO_EVENT_SENT;
    if (status & tAny::IRQ_FRAME) {
        uint8_t head[BIND_SIGNATURE_LEN];
        radio.ReadBuffer(0, head, (bind.IsInBind()) ? BIND_SIGNATURE_LEN : 2); // a frame is always at the buffer's start
        if (!is_own_frame(head)) { event_log.FrameOther(); return RADIO_EVENT_FOREIGN; }
        ev |= RADIO_EVENT_FRAME;
    }
    if (ev) return ev;
    event_log.RadioError();
    return RADIO_EVENT_ERROR;
}


// both radios, before the events of any are handled
void radios_read(void)
{
    if (radio_pending[ANTENNA_1]) {
        radio_pending[ANTENNA_1] = false; // before the read, so an interrupt during it is not lost
#ifdef STM32WL
        uint32_t status = radio_isr_status;
#else
        uint32_t status = sx.GetAndClearIrqStatus(tRadio1::IRQ_EVERY);
#endif
        radio_events[ANTENNA_1] = radio_event_from(sx, status);
    }
#ifdef USE_SX2
    if (radio_pending[ANTENNA_2]) {
        radio_pending[ANTENNA_2] = false;
        uint32_t status = sx2.GetAndClearIrqStatus(tRadio2::IRQ_EVERY);
        radio_events[ANTENNA_2] = radio_event_from(sx2, status);
    }
#endif
}


uint8_t radio_event_take(uint8_t antenna)
{
    uint8_t ev = radio_events[antenna];
    radio_events[antenna] = 0;
    return ev;
}


#endif // RADIOS_H
