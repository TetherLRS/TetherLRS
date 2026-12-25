//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// Link statistics: what this end counts, and what the other end reports
//*******************************************************
#ifndef LINK_STATS_H
#define LINK_STATS_H
#pragma once


#include <stdint.h>
#include "common_types.h"


extern bool connected(void);


//-------------------------------------------------------
// Counters over a second
//-------------------------------------------------------

// how many of a second's cycles had it, in percent
class tStatsLQ
{
  public:
    void Init(uint8_t _rate_hz) { rate_hz = _rate_hz; count = none_due = 0; LQ = 0; }
    void SetRate(uint8_t _rate_hz) // within the second
    {
        count = ((uint32_t)count * _rate_hz) / rate_hz;
        none_due = ((uint32_t)none_due * _rate_hz) / rate_hz;
        rate_hz = _rate_hz;
    }
    void Inc(void) { count++; }
    void NoneDue(void) { none_due++; } // a cycle that should not have had it
    void Update1Hz(void)
    {
        if (none_due < rate_hz) {
            uint32_t percent = ((uint32_t)count * 100) / (rate_hz - none_due); // the second is a whole number of cycles, not exactly 1000 ms
            LQ = (percent < 100) ? percent : 100;
        }
        count = none_due = 0;
    }
    uint8_t GetLQ(void) const { return LQ; }

  private:
    uint16_t count;
    uint16_t none_due;
    uint8_t rate_hz;
    uint8_t LQ;
};


class tStatsBytes
{
  public:
    void Init(void) { total = total_last = per_sec = 0; }
    void Add(uint16_t num) { total += num; }
    void Update1Hz(void) { per_sec = total - total_last; total_last = total; }
    uint32_t GetBytesPerSec(void) const { return per_sec; }
    uint32_t GetTotal(void) const { return total; } // since the link started, for the display

  private:
    uint32_t total;
    uint32_t total_last;
    uint32_t per_sec;
};


// how many of a second's messages were good, in percent
class tStatsMessages
{
  public:
    void Init(void) { count = good = 0; LQ = 0; }
    void Cnt(bool is_good) { count++; if (is_good) good++; }
    void Update1Hz(void)
    {
        LQ = (count) ? ((uint32_t)good * 100) / count : 0;
        count = good = 0;
    }
    uint8_t GetLQ(void) const { return LQ; }

  private:
    uint16_t count;
    uint16_t good;
    uint8_t LQ;
};


//-------------------------------------------------------
// The link's
//-------------------------------------------------------

#define STATS_FRESH_T_MS  2000 // time constant


class tStats
{
  public:
    void Init(uint16_t _frame_rate_hz, uint16_t _frame_rate_ms)
    {
        frame_rate_ms = _frame_rate_ms;
        valid_frames_received.Init(_frame_rate_hz);
        serial_data_received.Init(_frame_rate_hz);
        bytes_transmitted.Init();
        bytes_received.Init();
#ifdef DEVICE_IS_TRANSMITTER
        mav_messages.Init();
#endif
        Clear();
    }

    // the link goes on in another mode
    void SetRate(uint16_t _frame_rate_hz, uint16_t _frame_rate_ms)
    {
        frame_rate_ms = _frame_rate_ms;
        valid_frames_received.SetRate(_frame_rate_hz);
        serial_data_received.SetRate(_frame_rate_hz);
    }

    // without a link
    void Clear(void)
    {
        last_rssi1 = last_rssi2 = RSSI_INVALID;
        last_snr1 = last_snr2 = SNR_INVALID;
        last_antenna = UINT8_MAX;
        last_transmit_antenna = UINT8_MAX;

        received_rssi = RSSI_INVALID;
        received_LQ_serial = 0;
        received_antenna = UINT8_MAX;
        received_transmit_antenna = UINT8_MAX;
#ifdef DEVICE_IS_TRANSMITTER
        received_LQ_link = 0;
        received_power_code = 0;
        just_connected_s = 0;
#endif
        fresh_x1000 = 500000;
    }

    void Update1Hz(void)
    {
        valid_frames_received.Update1Hz();
        serial_data_received.Update1Hz();
        bytes_transmitted.Update1Hz();
        bytes_received.Update1Hz();
#ifdef DEVICE_IS_TRANSMITTER
        mav_messages.Update1Hz();
        if (just_connected_s) just_connected_s--;
#endif
    }

    // each cycle: whether the frame sent carries something for the first time
    void FrameSent(bool fresh)
    {
        fresh_x1000 += ((((fresh) ? 1000000 : 0) - fresh_x1000) * frame_rate_ms) / (STATS_FRESH_T_MS + frame_rate_ms);
    }

    // of 1000 frames, those that were not sent again
    int32_t FreshFrames(void) const { return (fresh_x1000 + 500) / 1000; }

    int8_t GetLastRssi(void) const { return (last_antenna == ANTENNA_1) ? last_rssi1 : last_rssi2; }
    int8_t GetLastSnr(void) const { return (last_antenna == ANTENNA_1) ? last_snr1 : last_snr2; }

    // of this end's reception; with a link never 0
#ifdef DEVICE_IS_RECEIVER
    uint8_t GetLQ_link(void) const { return with_link(valid_frames_received.GetLQ()); }
    uint8_t GetLQ_serial(void) const { return with_link(serial_data_received.GetLQ()); }
#else
    uint8_t GetLQ_serial(void) const { return (connected() && just_connected_s) ? 100 : with_link(serial_data_received.GetLQ()); }
    uint8_t GetReceivedLQ_link(void) const { return (just_connected_s) ? 100 : received_LQ_link; }
    void JustConnected(void) { just_connected_s = 2; } // the first seconds are not whole ones: they count as 100 %
#endif

    //-- this end

    tStatsLQ valid_frames_received;
    tStatsLQ serial_data_received; // cycles that brought what was next, or that had nothing to bring
    tStatsBytes bytes_transmitted; // what is sent again does not count
    tStatsBytes bytes_received;
#ifdef DEVICE_IS_TRANSMITTER
    tStatsMessages mav_messages;
#endif

    int8_t last_rssi1;
    int8_t last_rssi2;
    int8_t last_snr1;
    int8_t last_snr2;
    uint8_t last_antenna;
    uint8_t last_transmit_antenna;

    //-- as the other end reports it

    int8_t received_rssi;
    uint8_t received_LQ_serial;
    uint8_t received_antenna;
    uint8_t received_transmit_antenna;
#ifdef DEVICE_IS_TRANSMITTER
    uint8_t received_LQ_link;
    uint8_t received_power_code; // the Rx's power index + 1, 0 = not known
#else
#endif

  private:
    static uint8_t with_link(uint8_t LQ) { return (!connected()) ? 0 : (LQ) ? LQ : 1; }

    int32_t fresh_x1000;
    uint16_t frame_rate_ms;
#ifdef DEVICE_IS_TRANSMITTER
    uint8_t just_connected_s;
#endif
};


#endif // LINK_STATS_H
