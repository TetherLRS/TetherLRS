//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Mode = auto: the link goes on in another mode or band, connected, with its keys and the payloads in flight
//*******************************************************
// The Tx chooses, tx_mode_auto.h, and tells the receiver from which cycle on (SET_LINK). Both change at the end of the
// cycle before. The cycles there begin where the link's clock has them (fhss.h), so each end knows where to go, whatever
// the other one did:
//   - an end that hears nothing in the new mode goes back to the one before: the other one may never have left. So does one
//     that hears nothing any more soon after it came: the other one may not have heard it
//   - one that hears nothing in the mode it was in goes to the meeting point, before the link counts as lost
//   - without a link the meeting point, the mode that reaches farthest and the fastest one the link had take turns, by the
//     link's clock too: where others send, long frames may not get through at all while short ones do. A receiver that the
//     Tx does not hear has no link either, however well it hears the Tx. But an end leaves by the clock only once it hears
//     nothing: the other one may have the link already and stay, and this one not know it yet
#ifndef LINK_MOVE_H
#define LINK_MOVE_H
#pragma once


#define LINK_MOVE_TRY_CYCLES     4 // so many without a frame of the other end, and it goes back
#define LINK_MOVE_SOON_MS        1000 // and so long after a change it goes back too, silent for
#define LINK_MOVE_BACK_MS        50
#define LINK_MOVE_STAY_MS        250 // there it waits for the other end so long at least
#define LINK_MOVE_GONE_CYCLES    3 // without a link: so many without a frame, and the other end is elsewhere
#define LINK_MOVE_SILENT_MS      200 // to the meeting point after this
#define LINK_MOVE_SILENT_CYCLES  5 // and so many cycles, for either
#define LINK_MOVE_MS             8 // for the radio to change: out of standby an SX126x waits 4 ms for its TCXO
#define LINK_MOVE_BAND_MS        20 // and to calibrate for another band


class tLinkMove
{
  public:
    void Init(void) { go = failed = false; fast_mode = MODE_AUTO; unheard = LINK_MOVE_GONE_CYCLES; Rest(); }

    // from that cycle on, as the Tx says
    void Plan(uint8_t _mode, uint8_t _band, uint32_t cycle)
    {
        planned = true;
        mode = _mode;
        band = _band;
        at = cycle;
    }

    void Cancel(void) { planned = false; }

    bool Due(void) const { return planned && (int32_t)(fhss.Cycle() + 1 - at) >= 0; }

    // at the end of each cycle, whether it brought a frame of the other end; go then tells to change now.
    // linked: both ends hear each other; turns: there was a link, and this end knows its clock
    void Cycle(bool heard, bool linked, bool turns)
    {
        failed = false;
        soon_ms -= (soon_ms > Config.frame_rate_ms) ? Config.frame_rate_ms : soon_ms;
        stay_ms -= (stay_ms > Config.frame_rate_ms) ? Config.frame_rate_ms : stay_ms;
        if (!Config.ModeAuto || bind.IsInBind()) { Init(); return; }
        if (heard) unheard = 0; else if (unheard < LINK_MOVE_GONE_CYCLES) unheard++;
        if (!linked) {
            Rest();
            if (unheard >= LINK_MOVE_GONE_CYCLES) TakeTurns(turns);
            return;
        }

        if (heard) {
            silent_ms = 0;
            tries = 0;
            stay_ms = 0;
            if (told_mode != Config.Mode || told_band != Config.FrequencyBand) {
                told_mode = Config.Mode;
                told_band = Config.FrequencyBand;
                event_log.LinkChanged(told_mode, told_band);
                if (fast_mode >= MODE_AUTO || mode_rate_hz(told_mode) > mode_rate_hz(fast_mode)) {
                    fast_mode = told_mode;
                    fast_band = told_band;
                }
            }
        } else {
            if (silent_ms < 60000) silent_ms += Config.frame_rate_ms;
            bool silent = (silent_ms >= LINK_MOVE_BACK_MS && silent_ms >= LINK_MOVE_SILENT_CYCLES * Config.frame_rate_ms);
            if ((tries && !--tries) || (soon_ms && silent)) {
                tries = 0;
                soon_ms = 0;
                stay_ms = LINK_MOVE_STAY_MS;
                failed = true;
                Go(from_mode, from_band);
                return;
            }
        }

        if (Due()) {
            from_mode = Config.Mode;
            from_band = Config.FrequencyBand;
            tries = LINK_MOVE_TRY_CYCLES;
            soon_ms = LINK_MOVE_SOON_MS;
            silent_ms = 0;
            Go(mode, band);
        } else
        if (!tries && !stay_ms && silent_ms >= LINK_MOVE_SILENT_MS && silent_ms >= LINK_MOVE_SILENT_CYCLES * Config.frame_rate_ms &&
            !mode_auto_reaches_meeting()) {
            failed = true;
            Go(mode_auto_meeting(), band_auto_meeting());
        }
    }

    // what a new payload may take meanwhile: it may have to go once more over there
    uint8_t FrameLenMax(void) const { return (planned) ? mode_table[mode].half : UINT8_MAX; }

    bool Settled(void) const { return !planned && !tries && !go; } // nothing under way

    bool go; // now, there:
    uint8_t go_mode, go_band;
    bool failed; // nothing was heard, here or where it went

    bool planned;
    uint8_t mode, band;
    uint32_t at;

  private:
    void TakeTurns(bool turns)
    {
        uint8_t to = mode_auto_meeting();
        uint8_t to_band = band_auto_meeting();
        if (turns) {
            uint8_t turn = mode_auto_turn(fhss.Time_ms());
            uint8_t far = mode_auto_farthest();
            if (turn == AUTO_TURN_FASTEST && fast_mode < MODE_AUTO && fast_mode != far) {
                to = fast_mode;
                to_band = fast_band;
            } else
            if (turn == AUTO_TURN_FARTHEST && (mode_mask_for_band(to_band, Config.Region, Config.CustomSpanKHz) & (1 << far))) {
                to = far;
            }
        }
        if (to != Config.Mode || to_band != Config.FrequencyBand) Go(to, to_band);
    }

    void Rest(void)
    {
        planned = false;
        tries = 0;
        soon_ms = stay_ms = silent_ms = 0;
        told_mode = Config.Mode;
        told_band = Config.FrequencyBand;
    }

    void Go(uint8_t _mode, uint8_t _band)
    {
        planned = false;
        go = true;
        go_mode = _mode;
        go_band = _band;
    }

    uint8_t unheard; // cycles without a frame of the other end
    uint8_t tries; // cycles left to hear something in the new mode
    uint8_t from_mode, from_band; // and else back there
    uint16_t soon_ms; // left of it
    uint16_t stay_ms; // left before it leaves again
    uint16_t silent_ms;
    uint8_t told_mode, told_band; // to the event log
    uint8_t fast_mode, fast_band; // the fastest in which the other end was heard, MODE_AUTO for none
};

tLinkMove link_move;


// What both ends do at the end of a cycle, all but the radios. Returns how long after it the first cycle of the new mode
// begins: the receiver's clock is set to it before link_move_radios(), or it runs out while they change
uint32_t link_move_go(void)
{
    link_move.go = false;

    uint32_t end_ms = fhss.Next_ms();
    uint8_t band = Config.FrequencyBand;
    uint8_t plan = Config.Fhss.Plan;
    uint16_t rate_hz = Config.frame_rate_hz;

    radios_idle();
    mode_auto_current = link_move.go_mode;
    band_auto_current = link_move.go_band;
    setup_configure_link();

    bool same_band = (Config.FrequencyBand == band);
    if (same_band && Config.Fhss.Plan == plan && plan != FHSS_PLAN_CUSTOM) { // the channels of a custom plan are the mode's
        fhss.Resize(&Config.Fhss2, Config.frame_rate_ms);
    } else {
        fhss.Init(&Config.Fhss, &Config.Fhss2, crypto.HopKey(), Config.frame_rate_ms);
    }
    uint32_t first = fhss.CycleAt(end_ms + ((same_band) ? LINK_MOVE_MS : LINK_MOVE_BAND_MS));
    fhss.SetCycle(first - 1);

    frame_layout_init();
    share.Init(frame_share_conf());
    sender.SetRoom(Config.FrameLenCap - frame_layout.empty);
    stats.SetRate(Config.frame_rate_hz, Config.frame_rate_ms);
    tick_1hz_cycles = ((uint32_t)tick_1hz_cycles * Config.frame_rate_hz) / rate_hz;

    mavlink.ModeChanged();

    return fhss.TimeOf(first) - end_ms;
}


void link_move_radios(void) // two take 8 ms for another band
{
    radios_start(); // one the link needs now and not before
    IF_SX(sx.Configure(&Config.Sx)); // from standby, as Configure begins
    IF_SX2(sx2.Configure(&Config.Sx2));
    radios_forget_events();
    rfpower.Init(); // with all the power first
    antennas_init();
    fan.SetPower(radios_power_dbm());
}


#endif // LINK_MOVE_H
