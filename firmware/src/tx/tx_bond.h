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
bool bond_soon; // one frame only for the start, here or in another mode: lanes as soon as both radios do well
uint8_t bond_well_cycles; // in a row
uint16_t lane_lost_cycles[2]; // in a row without a frame, or with a payload not acked
tStatsLQ ant_lq[2]; // valid frames by antenna: a lane's health, also when one frame goes out on both
tStatsLQ lane_ack_lq[2]; // with lanes, cycles whose payload the receiver acked: the way there too, which ant_lq misses
tBondReorder bond; // the receiver's lanes, put out in order
tStreamLink stream;


// a receiver's data
void tx_output(uint8_t slot, uint8_t* const data, uint8_t len, bool packed)
{
    if (packed) {
        stream.Put(slot, data, len);
    } else {
        sx_serial.putbuf_from(slot, data, len);
        stats.bytes_received.Add(len);
    }
}

void bond_emit(uint8_t* const data, uint8_t len, bool packed) { tx_output(0, data, len, packed); }


bool tx_lanes(void) { return Config.Lanes && !bond_single; }


// a payload of lane B that has not arrived goes next, on both radios
void bond_to_single(void)
{
    if (bond_single) return;
    bond_single = true;
    bond_cnt = 0;
    sender.ToSingle();
    bond.GiveUp(&rarq[BOND_LANE_B]);
}


void bond_to_lanes(void)
{
    if (!Config.Lanes) return;
    bond_single = false;
    bond_soon = false;
    bond_cnt = 0;
    lane_lost_cycles[0] = lane_lost_cycles[1] = 0;
    sender.ToLanes();
}


// each cycle with one frame on both radios: whether both ends had it from both
void bond_single_cycle(bool well)
{
    bond_well_cycles = (!well) ? 0 : (bond_well_cycles < UINT8_MAX) ? bond_well_cycles + 1 : UINT8_MAX;
    if (bond_soon && bond_well_cycles >= BOND_WELL_CYCLES) bond_to_lanes();
}


// each cycle with two lanes, whether each was good both ways. One that brings nothing holds the other one up
void bond_cycle(bool a_ok, bool b_ok)
{
    lane_lost_cycles[0] = (a_ok) ? 0 : lane_lost_cycles[0] + 1;
    lane_lost_cycles[1] = (b_ok) ? 0 : lane_lost_cycles[1] + 1;
    if (a_ok) lane_ack_lq[0].Inc();
    if (b_ok) lane_ack_lq[1].Inc();
    uint16_t cycles = (lane_lost_cycles[0] > lane_lost_cycles[1]) ? lane_lost_cycles[0] : lane_lost_cycles[1];
    if (cycles >= BOND_LOST_CYCLES && (uint32_t)cycles * Config.frame_rate_ms >= BOND_LOST_MS) bond_to_single();
}


void bond_init(void)
{
    bond_single = true;
    bond_single_rx = true;
    bond_cnt = 0;
    bond_connected_s = 0;
    bond_soon = true;
    bond_well_cycles = 0;
    for (uint8_t l = 0; l < 2; l++) { ant_lq[l].Init(Config.frame_rate_hz); lane_ack_lq[l].Init(Config.frame_rate_hz); }
    bond.Init(bond_emit);
}


// called at 1 Hz
void bond_update_1hz(void)
{
    for (uint8_t l = 0; l < 2; l++) { ant_lq[l].Update1Hz(); lane_ack_lq[l].Update1Hz(); }
    if (!Config.Bonded) return;

    if (!slot_connected(0)) { // a connect starts on both, lane A alone may not get there
        bond_to_single();
        bond_cnt = 0;
        bond_connected_s = 0;
        bond_soon = true;
        return;
    }
    if (bond_connected_s < BOND_GRACE_S) { bond_connected_s++; return; }

    uint8_t lq = (ant_lq[0].GetLQ() < ant_lq[1].GetLQ()) ? ant_lq[0].GetLQ() : ant_lq[1].GetLQ();
    if (!bond_single) { // a lane the receiver does not get, the way there, shows in its acks
        for (uint8_t l = 0; l < 2; l++) if (lane_ack_lq[l].GetLQ() < lq) lq = lane_ack_lq[l].GetLQ();
    }
    if (!bond_single) {
        if (lq < BOND_LANE_LQ_MIN) {
            if (++bond_cnt >= BOND_SINGLE_AFTER_S) bond_to_single();
        } else bond_cnt = 0;
    } else {
        if (lq > BOND_LANES_LQ_MIN) {
            if (++bond_cnt >= BOND_LANES_AFTER_S) bond_to_lanes();
        } else bond_cnt = 0;
    }
}


// for the CLI: 0 no lanes here, 1 one frame on both radios, 2 lanes; and an antenna's LQ
uint8_t tx_bond_lanes(void) { return (!Config.Lanes) ? 0 : (bond_single) ? 1 : 2; }
uint8_t tx_antenna_lq(uint8_t antenna) { return ant_lq[antenna].GetLQ(); }


#endif // TX_BOND_H
