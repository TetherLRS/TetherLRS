//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Mode = auto on the Tx: a step up while the link has margin to spare, a step down when it gets poor
//*******************************************************
// The steps are in auto_ladder.h. A change is a command to the receiver, tx_commands.h: it answers with the mode it
// takes, its answer is acked, and both ends restart the link in it.
#ifndef TX_MODE_AUTO_H
#define TX_MODE_AUTO_H
#pragma once


// a power in mW as whole dBm, to the nearest; INT8_MIN when there is none (0 mW, or the end of a list)
int8_t mw_to_dbm(int16_t mw)
{
    if (mw <= 0 || mw == INT16_MAX) return INT8_MIN;
    return db_from_x100((uint32_t)mw * 100);
}


void mode_auto_set(uint8_t band, uint8_t mode)
{
    band_auto_pending = band;
    mode_auto_pending = mode;
    mode_auto_mismatch = 0;
    mode_auto_task_s = 0;
    mode_auto_hold_s = MODE_AUTO_HOLD_S;
    mode_auto_up_s = mode_auto_down_s = 0;
    link_task_set(LINK_TASK_TX_SET_LINK, 0);
}


// a step's link budget: the power the region allows there, the mode's sensitivity, the band's extra path loss
int16_t mode_auto_budget(uint8_t band, uint8_t mode)
{
    uint8_t idx = region_power_idx_max(Config.Region, band, mode, Config.CustomPowerMaxDbm);
    if (Setup.Tx[Config.ConfigId].Power < idx) idx = Setup.Tx[Config.ConfigId].Power;
    return rfpower_list[idx].dbm - mode_sensitivity_dbm(mode) - band_offset_db(band, band_auto_meeting());
}

// the steps of Mode = auto, fastest first, each next one slower and with a better budget: the modes both ends can
// run on RF Band and on RF Band 2; at equal rate and budget RF Band comes first
uint8_t mode_auto_ladder(tAutoStep* const steps)
{
tAutoStep all[2 * MODE_AUTO];
uint8_t n = 0;

    for (uint8_t k = 0; k < 2; k++) {
        uint8_t band = (k == 0) ? Config.Band1 : Config.Band2;
        if (band >= SETUP_FREQUENCY_BAND_NUM) continue;
        uint16_t modes = mode_mask_for_band(band, Config.Region) & ~(1 << MODE_AUTO);
        if (k == 0 && SetupMetaData.rx_Mode_allowed_mask) modes &= SetupMetaData.rx_Mode_allowed_mask;
        if (k == 1) modes &= SetupMetaData.rx_Mode_allowed_mask_band2; // none, while the receiver has not told
        for (uint8_t m = 0; m < MODE_AUTO; m++) {
            if (!(modes & (1 << m))) continue;
            tAutoStep st = { band, m, mode_rate_hz(m), mode_auto_budget(band, m) };
            auto_ladder_add(all, &n, st);
        }
    }
    return auto_ladder_front(all, n, steps);
}

// called at 1 Hz
void mode_auto_update_1hz(void)
{
    if (!Config.ModeAuto || bind.IsInBind()) return;

    if (!connected()) { // without a link both ends take turns at the meeting point and where the link went
        mode_auto_up_s = mode_auto_down_s = 0;
        if (++mode_auto_lost_s >= mode_auto_revert_s()) {
            mode_auto_lost_s = 0;
            mode_auto_pending = MODE_AUTO;
            if (mode_auto_lost_next()) doLinkRestart = true;
        }
        return;
    }
    mode_auto_lost_s = 0;
    mode_auto_lost_mode = MODE_AUTO;

    if (link_task == LINK_TASK_TX_SET_LINK && !link_restart_cnt && ++mode_auto_task_s >= MODE_AUTO_REVERT_S) { // never answered: the data must flow
        mode_auto_pending = MODE_AUTO;
        link_task_reset();
    }
    if (mode_auto_hold_s) { mode_auto_hold_s--; return; }
    if (link_task != LINK_TASK_NONE || !SetupMetaData.rx_available) return;

    // the next step up: the closest faster one; down: the closest slower one with a better budget, or the same rate
    tAutoStep steps[2 * MODE_AUTO];
    uint8_t num = mode_auto_ladder(steps);
    uint8_t cur_rate = mode_rate_hz(Config.Mode);
    int16_t cur_budget = mode_auto_budget(Config.FrequencyBand, Config.Mode);
    int8_t up, down;
    auto_ladder_neighbours(steps, num, cur_rate, cur_budget, &up, &down);

    // what each end hears, with the power Dyn Power is holding back added: it would come back at once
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
    if (stats.received_rssi == RSSI_INVALID || stats.GetLastRssi() == RSSI_INVALID) { // nothing to judge by
        mode_auto_up_s = mode_auto_down_s = 0;
        return;
    }
    int16_t rssi_now = (stats.received_rssi < stats.GetLastRssi()) ? stats.received_rssi : stats.GetLastRssi();
    int16_t rssi_at_rx = stats.received_rssi + headroom_tx;
    int16_t rssi_at_tx = stats.GetLastRssi() + headroom_rx;
    int16_t rssi_min = (rssi_at_rx < rssi_at_tx) ? rssi_at_rx : rssi_at_tx;
    uint8_t lq_tx = stats.valid_frames_received.GetLQ();
    uint8_t lq = (lq_tx < stats.received_LQ_link) ? lq_tx : stats.received_LQ_link;
    int16_t sens = mode_sensitivity_dbm(Config.Mode);

    // the margin a step would have: today's, less what its budget gives up
    if (up >= 0 && rssi_min - sens + steps[up].budget - cur_budget >= MODE_AUTO_UP_MARGIN_DB && lq >= MODE_AUTO_UP_LQ) {
        if (++mode_auto_up_s >= MODE_AUTO_UP_S) { mode_auto_set(steps[up].band, steps[up].mode); return; }
    } else {
        mode_auto_up_s = 0;
    }
    if (down >= 0 && (lq < MODE_AUTO_DOWN_LQ || rssi_now - sens < MODE_AUTO_DOWN_MARGIN_DB)) {
        if (++mode_auto_down_s >= MODE_AUTO_DOWN_S) { mode_auto_set(steps[down].band, steps[down].mode); return; }
    } else {
        mode_auto_down_s = 0;
    }
}


// for the CLI: the mode in use
uint8_t tx_mode_current(void) { return Config.Mode; }


#endif // TX_MODE_AUTO_H
