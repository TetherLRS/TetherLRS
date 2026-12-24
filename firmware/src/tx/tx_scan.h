//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Channel scan: how loud it is on each channel of the band
//*******************************************************
// The link stands still meanwhile: the radio goes from channel to channel and keeps the loudest it hears on each. A pass
// is a round of the 2.4 GHz band's 80 channels, or several rounds of a band with fewer, and the CLI's scan command prints
// it. The link starts again when the scan is stopped, or by itself after SCAN_TMO_MS: who asked for it may be gone.
#ifndef TX_SCAN_H
#define TX_SCAN_H
#pragma once


#define SCAN_LISTEN_US          4000 // on a channel, a round
#define SCAN_PASS_MS            300
#define SCAN_TMO_MS             60000


class tTxScan
{
  public:
    void Init(void) { running = false; }

    void Start(void)
    {
        running = true;
        begun = false;
        wait_ms = (connected()) ? CONNECT_TMO_MS + 50 : 0; // so long the receiver answers, which is not what is looked for
        mode_auto = mode_auto_current;
        band_auto = band_auto_current;
    }

    void Stop(void)
    {
        running = false;
        mode_auto_current = mode_auto; // the link goes on where it was
        band_auto_current = band_auto;
    }

    bool Running(void) { return running; }

    // a channel of the round; true with the first one
    bool Do(void)
    {
        bool first = !begun;
        if (first) {
            begun = true;
            tstart_ms = millis32();
            place = 0;
            pass_begin();
        }
        if (millis32() - tstart_ms >= SCAN_TMO_MS) { Stop(); return first; }
        if (pass_done) return first; // not printed yet
        if (millis32() - tstart_ms < wait_ms) { tpass_ms = millis32(); return first; }

        int8_t dbm = listen(antenna(), radio_freq_reg(antenna(), KHz(ch)));
        if (dbm > level[ch]) level[ch] = dbm;
        if (++ch < Num()) return first;
        ch = 0;
        pass_done = (millis32() - tpass_ms >= SCAN_PASS_MS);
        return first;
    }

    //-- the pass that is over

    bool PassDone(void) { return pass_done; }
    void PassNext(void) // of two bands the other one
    {
        if (Config.IsDualBand) {
            place ^= 1;
        } else if (Config.ModeAuto && Config.Band2 < SETUP_FREQUENCY_BAND_NUM) { // RF Band 2: one radio for both
            band_auto_current = (Config.FrequencyBand == Config.Band1) ? Config.Band2 : Config.Band1;
            setup_configure_link();
            IF_SX(sx.Configure(&Config.Sx));
            IF_SX2(sx2.Configure(&Config.Sx2));
        }
        pass_begin();
    }

    uint8_t Num(void) // the 868 MHz band's channels end where a link may be, the EU rules' go to 869.65 MHz
    {
        return (band() == SETUP_FREQUENCY_BAND_868_MHZ) ? 13 : fhss_band[band()].channels.num;
    }

    uint32_t KHz(uint8_t i) { return fhss_band[band()].channels.khz(i); }
    int8_t Level_dbm(uint8_t i) { return level[i]; }

  private:
    uint8_t antenna(void) { return (place || !USE_ANTENNA1) ? ANTENNA_2 : ANTENNA_1; }
    uint8_t band(void) { return (place) ? Config.Fhss2.FrequencyBand : Config.Fhss.FrequencyBand; }

    void pass_begin(void)
    {
        for (uint8_t i = 0; i < FHSS_CHANNELS_MAX; i++) level[i] = INT8_MIN;
        ch = 0;
        pass_done = false;
        tpass_ms = millis32();
    }

    int8_t listen(uint8_t ant, uint32_t freq_reg)
    {
        radio_idle(ant);
        if (ant == ANTENNA_1) sx.SetRfFrequency(freq_reg); else sx2.SetRfFrequency(freq_reg);
        radio_listen(ant);
        uint16_t t0_us = micros16();
        while ((uint16_t)(micros16() - t0_us) < REGULATORY_CCA_RSSI_VALID_US) {}
        int8_t most = INT8_MIN;
        do {
            int8_t dbm = (ant == ANTENNA_1) ? sx.GetRssiInst_dbm() : sx2.GetRssiInst_dbm();
            if (dbm > most) most = dbm;
        } while ((uint16_t)(micros16() - t0_us) < SCAN_LISTEN_US);
        radio_idle(ant);
        return most;
    }

    bool running, begun, pass_done;
    uint8_t place; // 1: the second radio, in dual band
    uint8_t ch;
    int8_t level[FHSS_CHANNELS_MAX];
    uint32_t tstart_ms, tpass_ms;
    uint16_t wait_ms;
    uint8_t mode_auto, band_auto;
};


#endif // TX_SCAN_H
