//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Receiver hop count
//*******************************************************
// The receiver hops when it starts to listen. A loop that stood still, or an answer that did not get out, leaves out
// hops which the Tx did: from then on it listens beside the Tx's channel, and hears it only when close.
//*******************************************************
#ifndef RX_HOPS_H
#define RX_HOPS_H
#pragma once


bool hopped; // since the last cycle


// called in each doPostReceive cycle. True: it was behind, and the moment for an answer is gone
bool hops_catch_up(bool listen)
{
    uint16_t cycles = cycles_missed + (hopped ? 0 : 1);
    cycles_missed = 0;
    hopped = false;
    if (listen || !cycles) return false; // in listen it does not hop with the Tx yet
    while (cycles--) fhss.HopToNext();
    return true;
}


#endif // RX_HOPS_H
