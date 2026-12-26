//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Mode = auto on the Tx: a step up while the link has margin to spare, a step down before it gets poor
//*******************************************************
// The steps, and when to take one, are in auto_ladder.h; how both ends change without the link stopping in link_move.h.
// The command goes out, move_load(), as soon as the payload in flight is through, and as often as it takes until the
// change is due. If it was not acked by then the receiver may have it all the same, or not: down this end goes anyway, as
// it could not stay, up it does not.
#ifndef TX_MODE_AUTO_H
#define TX_MODE_AUTO_H
#pragma once


#define MOVE_CMD_CYCLES     4 // for the command and its repeats,
#define MOVE_CMD_MS         30 // and at least so long: what disturbs may take that
#define MOVE_CMD_SLOW_MS    50 // cycles longer than this: one less
#define MOVE_CMD_OK         80 // fewer of 100 cycles good: twice as many, unless it is the signal that goes away
#define MOVE_UNTOLD_MAX     2 // so many in a row that the receiver may not have heard of count for nothing


tAutoMode auto_mode;

bool move_wanted; // the command waits for its turn
bool move_up;
uint8_t move_mode, move_band;
bool move_linked; // there was a link in the last cycle
bool move_told; // the receiver acked the last command, or was heard after the change
uint8_t move_untold; // changes in a row that failed without that


void mode_auto_init(void)
{
    auto_mode.Init();
    link_move.Init();
    move_wanted = move_linked = false;
    move_told = true;
    move_untold = 0;
}


bool move_cmd_pending(uint8_t cmd)
{
    return sender.Pending(LINK_LANE_A) && sender.Kind(LINK_LANE_A) == FRAME_KIND_CMD && sender.Data(LINK_LANE_A)[0] == cmd;
}


uint8_t move_load(uint8_t* const data) // returns its length
{
    uint8_t cycles = 1 + MOVE_CMD_MS / Config.frame_rate_ms;
    if (cycles < MOVE_CMD_CYCLES) cycles = (Config.frame_rate_ms > MOVE_CMD_SLOW_MS) ? MOVE_CMD_CYCLES - 1 : MOVE_CMD_CYCLES;
    if ((move_up || auto_mode.Trying()) && auto_mode.LeftOk() < MOVE_CMD_OK) cycles *= 2;
    link_move.Plan(move_mode, move_band, fhss.Cycle() + cycles);
    move_wanted = false;

    tTxCmdFrameSetLink* f = (tTxCmdFrameSetLink*)data;
    f->cmd = FRAME_CMD_SET_LINK;
    f->mode = move_mode;
    f->band = move_band;
    return sizeof(tTxCmdFrameSetLink);
}


// before each time they go out
void clock_cmds_update(void)
{
    if (move_cmd_pending(FRAME_CMD_SET_LINK)) {
        tTxCmdFrameSetLink* f = (tTxCmdFrameSetLink*)sender.Data(LINK_LANE_A);
        f->time_ms = fhss.Time_ms();
        f->cycles = link_move.at - fhss.Cycle();
    } else
    if (move_cmd_pending(FRAME_CMD_SET_CHANNELS)) {
        ((tTxCmdFrameSetChannels*)sender.Data(LINK_LANE_A))->time_ms = fhss.Time_ms();
    }
}


// a power in mW as whole dBm, to the nearest; INT8_MIN when there is none (0 mW, or the end of a list)
int8_t mw_to_dbm(int16_t mw)
{
    if (mw <= 0 || mw == INT16_MAX) return INT8_MIN;
    return db_from_x100((uint32_t)mw * 100);
}


// a step's link budget: the power the region allows there, the mode's sensitivity, the band's extra path loss
int16_t mode_auto_budget(uint8_t band, uint8_t mode)
{
    uint8_t idx = region_power_idx_max(Config.Region, band, mode, Config.CustomPowerMaxDbm);
    if (Setup.Tx[Config.ConfigId].Power < idx) idx = Setup.Tx[Config.ConfigId].Power;
    return rfpower_list[idx].dbm - mode_sensitivity_dbm(mode, band) - band_offset_db(band, band_auto_meeting());
}


// the steps of Mode = auto, fastest first, each next one slower and with a better budget: the modes both ends can
// run on RF Band and on RF Band 2, or on one of them; at equal rate and budget RF Band comes first
uint8_t mode_auto_ladder(tAutoStep* const steps, uint8_t only_band = SETUP_FREQUENCY_BAND_NUM)
{
tAutoStep all[2 * MODE_AUTO];
uint8_t n = 0;

    for (uint8_t k = 0; k < 2; k++) {
        uint8_t band = (k == 0) ? Config.Band1 : Config.Band2;
        if (band >= SETUP_FREQUENCY_BAND_NUM || (only_band < SETUP_FREQUENCY_BAND_NUM && band != only_band)) continue;
        uint16_t modes = mode_mask_for_band(band, Config.Region, Config.CustomSpanKHz);
        if (k == 0) modes &= rxslot[0].modes;
        if (k == 1) modes &= SetupMetaData.rx_Mode_allowed_mask_band2; // none, while the receiver has not told
        for (uint8_t m = 0; m < MODE_AUTO; m++) {
            if (!(modes & (1 << m))) continue;
            tAutoStep st = { band, m, mode_rate_hz(m), mode_auto_budget(band, m) };
            auto_ladder_add(all, &n, st);
        }
    }
    return auto_ladder_front(all, n, steps);
}


// how far the weaker end is above what the mode needs, in dB, with the power Dyn Power is holding back added: it would
// come back at once
int16_t mode_auto_margin(void)
{
    uint8_t tx_power_idx = Setup.Tx[Config.ConfigId].Power;
    if (tx_power_idx > Config.PowerIdxMax) tx_power_idx = Config.PowerIdxMax;
    int16_t headroom_tx = rfpower_list[tx_power_idx].dbm - rfpower.Current_dbm();
    // the receiver's levels are those of its own list, from its setup data; the region caps it as it caps the Tx
    int16_t headroom_rx = 0;
    uint8_t code = stats.received_power_code;
    if (code >= 1 && code <= 8 && Setup.Rx.Power < 8) {
        int8_t cur = mw_to_dbm(SetupMetaData.rx_power_mw[code - 1]);
        int8_t ceiling = mw_to_dbm(SetupMetaData.rx_power_mw[Setup.Rx.Power]);
        if (ceiling > rfpower_list[Config.PowerIdxMax].dbm) ceiling = rfpower_list[Config.PowerIdxMax].dbm;
        if (cur != INT8_MIN && ceiling != INT8_MIN && ceiling > cur) headroom_rx = ceiling - cur;
    }
    int16_t rssi_at_rx = stats.received_rssi + headroom_tx;
    int16_t rssi_at_tx = stats.GetLastRssi() + headroom_rx;
    return ((rssi_at_rx < rssi_at_tx) ? rssi_at_rx : rssi_at_tx) - link_sensitivity_dbm();
}


// each cycle, before the next frame is made: whether the receiver was heard in it; turns: see link_move.h
void mode_auto_cycle(bool heard, bool turns)
{
    if (!Config.ModeAuto || bind.IsInBind()) { mode_auto_init(); return; }

    if (heard) { move_told = true; move_untold = 0; }
    if (link_move.Due() && move_cmd_pending(FRAME_CMD_SET_LINK)) { // it was not acked
        move_told = false;
        sender.Drop();
        if (move_up) {
            link_move.Cancel();
            auto_mode.NotTaken();
            channel_watch.Tell(); // it may have gone, and come back without the swaps
        }
    }
    link_move.Cycle(heard, connected(), turns);
    if (link_move.failed || (move_linked && !connected())) {
        if (move_told || !connected() || ++move_untold > MOVE_UNTOLD_MAX) auto_mode.Failed(); else auto_mode.NotTaken();
        move_wanted = false;
    }
    move_linked = connected();
    if (!connected() || move_wanted || !link_move.Settled() || !SetupMetaData.rx_available) return;
    if (!cycle_sent_us) return; // held back, it tells nothing

    bool ok = heard && rxslot[0].missed != 0x03 && stats.received_rssi != RSSI_INVALID && stats.GetLastRssi() != RSSI_INVALID;
    if (!auto_mode.Cycle(Config.frame_rate_ms, ok, (ok) ? mode_auto_margin() : 0)) return;

    tAutoStep steps[2 * MODE_AUTO], other[MODE_AUTO];
    uint8_t num = mode_auto_ladder(steps);
    uint8_t other_band = (Config.FrequencyBand == Config.Band1) ? Config.Band2 : Config.Band1;
    uint8_t other_num = (other_band < SETUP_FREQUENCY_BAND_NUM && other_band != Config.FrequencyBand) ? mode_auto_ladder(other, other_band) : 0;
    tAutoStep here = { Config.FrequencyBand, Config.Mode, mode_rate_hz(Config.Mode), mode_auto_budget(Config.FrequencyBand, Config.Mode) };
    tAutoStep to;
    if (!auto_mode.Decide(steps, num, other, other_num, here, &to)) return;
    move_mode = to.mode;
    move_band = to.band;
    move_up = (to.rate > here.rate);
    move_wanted = true;
}


// for the CLI: the mode in use
uint8_t tx_mode_current(void) { return Config.Mode; }


#endif // TX_MODE_AUTO_H
