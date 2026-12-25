//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Serial Auto
//*******************************************************
// Finds the speed of whatever is on the ground radio's serial port, for Tx Ser Baudrate = auto. At another speed than
// the port's bytes come without their stop bit: a ground station's heartbeat has such bytes 999 times out of 1000,
// data at the port's speed never. So it needs to know nothing of what the data are, and it cannot tell without any:
// for a program which only listens the port stays at the speed it had, 115200 from the start. The speeds above 230400 are
// not looked for: data that much faster than the port can look whole, or as nothing at all.
//*******************************************************
#ifndef SERIAL_AUTO_H
#define SERIAL_AUTO_H
#pragma once


#include <stdint.h>


#define SERIAL_AUTO_BAD_MS      2 // with a byte without its stop bit, before another speed is tried
#define SERIAL_AUTO_GOOD_BYTES  64 // without any such byte in between, for the speed to be the right one
#define SERIAL_AUTO_SETTLE_MS   3 // after a change it starts in the middle of a byte
#define SERIAL_AUTO_QUIET_MS    3000 // nothing came: what was tried last is not kept, and old errors do not count


class tSerialAuto
{
  public:
    uint32_t Baud(void) { return 57600UL << speed(); }
    uint32_t BaudFound(void) { return 57600UL << home; } // the last one which was right

    // each millisecond, with the bytes which came in it and if one was without its stop bit. True: the speed changed
    bool Tick_ms(uint16_t bytes, bool bad)
    {
        if (settle_ms) { settle_ms--; return false; }

        if (!bytes && !bad) {
            if (quiet_ms < SERIAL_AUTO_QUIET_MS) { quiet_ms++; return false; }
            bad_ms = 0;
            return (tries) ? change(0) : false;
        }
        quiet_ms = 0;

        if (!bad) {
            good_bytes += bytes;
            if (good_bytes < SERIAL_AUTO_GOOD_BYTES) return false;
            good_bytes = SERIAL_AUTO_GOOD_BYTES;
            bad_ms = 0;
            home = speed();
            tries = 0;
            return false;
        }

        good_bytes = 0;
        if (++bad_ms < SERIAL_AUTO_BAD_MS && !tries) return false; // one is enough for a speed only tried
        return change((tries + 1) % 3);
    }

  private:
    uint8_t speed(void) // as SERIAL_BAUDRATE_ENUM
    {
        static const uint8_t order[3][3] = { { 0, 1, 2 }, { 1, 0, 2 }, { 2, 1, 0 } }; // home, then the likelier first
        return order[home][tries];
    }

    bool change(uint8_t _tries)
    {
        tries = _tries;
        settle_ms = SERIAL_AUTO_SETTLE_MS;
        bad_ms = 0;
        good_bytes = 0;
        quiet_ms = 0;
        return true;
    }

    uint8_t home = 1; // 115200 from the start
    uint8_t tries = 0; // how far from home the port is
    uint8_t settle_ms = 0;
    uint8_t bad_ms = 0;
    uint16_t good_bytes = 0;
    uint16_t quiet_ms = 0;
};


#endif // SERIAL_AUTO_H
