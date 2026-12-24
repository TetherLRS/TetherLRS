//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Bonded radios on the Tx: two lanes, or one frame on both while a channel is poor
//*******************************************************
// Two lanes carry twice the data, a frame out of both radios gets through where one of them does not. The Tx chooses by
// how each antenna hears and what the receiver acks of each lane, and says so in every frame; the receiver follows.
#ifndef TX_BOND_H
#define TX_BOND_H
#pragma once


bool bond_single; // the Tx's choice, in every frame's link header; the receiver follows it
bool bond_single_rx; // how the receiver's frames came last
uint8_t bond_cnt; // seconds the condition for a switch has held
uint8_t bond_connected_s; // seconds since the connect, the lanes are judged after a few
tStatsLQ ant_lq[2]; // valid frames by antenna: a lane's health, also when one frame goes out on both
tStatsLQ lane_ack_lq[2]; // with lanes, cycles whose payload the receiver acked: the way there too, which ant_lq misses
tBondReorder bond; // the receiver's lanes, put out in order


void bond_emit(uint8_t* const data, uint8_t len) { sx_serial.putbuf(data, len); }


bool tx_lanes(void) { return Config.Bonded && !bond_single; }


void bond_init(void)
{
    bond_single = true;
    bond_single_rx = true;
    bond_cnt = BOND_LANES_AFTER_S - 1;
    bond_connected_s = 0;
    for (uint8_t l = 0; l < 2; l++) { ant_lq[l].Init(Config.frame_rate_hz); lane_ack_lq[l].Init(Config.frame_rate_hz); }
    bond.Init(bond_emit);
}


// called at 1 Hz
void bond_update_1hz(void)
{
    for (uint8_t l = 0; l < 2; l++) { ant_lq[l].Update1Hz(); lane_ack_lq[l].Update1Hz(); }
    if (!Config.Bonded) return;

    if (!slot_connected(0)) { // a connect starts on both, lane A alone may not get there; good ones become lanes at once
        if (!bond_single) sender.ToSingle();
        bond_single = true;
        bond_cnt = BOND_LANES_AFTER_S - 1;
        bond_connected_s = 0;
        return;
    }
    if (bond_connected_s < BOND_GRACE_S) { bond_connected_s++; return; }

    uint8_t lq = (ant_lq[0].GetLQ() < ant_lq[1].GetLQ()) ? ant_lq[0].GetLQ() : ant_lq[1].GetLQ();
    if (!bond_single) { // a lane the receiver does not get, the way there, shows in its acks
        for (uint8_t l = 0; l < 2; l++) if (lane_ack_lq[l].GetLQ() < lq) lq = lane_ack_lq[l].GetLQ();
    }
    if (!bond_single) {
        if (lq < BOND_LANE_LQ_MIN) {
            if (++bond_cnt >= BOND_SINGLE_AFTER_S) {
                bond_single = true;
                bond_cnt = 0;
                sender.ToSingle(); // a payload of lane B that has not arrived goes next, on both radios
            }
        } else bond_cnt = 0;
    } else {
        if (lq > BOND_LANES_LQ_MIN) {
            if (++bond_cnt >= BOND_LANES_AFTER_S) {
                bond_single = false;
                bond_cnt = 0;
                sender.ToLanes();
            }
        } else bond_cnt = 0;
    }
}


// for the CLI: 0 not bonded, 1 one frame on both radios, 2 lanes; and an antenna's LQ
uint8_t tx_bond_lanes(void) { return (!Config.Bonded) ? 0 : (bond_single) ? 1 : 2; }
uint8_t tx_antenna_lq(uint8_t antenna) { return ant_lq[antenna].GetLQ(); }


#endif // TX_BOND_H
