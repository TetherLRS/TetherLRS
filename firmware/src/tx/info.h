//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// What the Tx knows of its wireless module: the name a phone or a PC sees it under
//*******************************************************
#ifndef INFO_H
#define INFO_H
#pragma once


#include <string.h>


class tTxInfo
{
  public:
    void Init(void) { wireless[0] = '\0'; }

    void SetWireless(const char* const name)
    {
        strncpy(wireless, name, sizeof(wireless) - 1);
        wireless[sizeof(wireless) - 1] = '\0';
    }

    const char* Wireless(void) const { return wireless; } // empty: not known

    // for the display: "mLRS-12345" of "mLRS-12345 AP UDP", "TLRS-12345" of an HC04's "Matek-TLRS-12345-BT"
    void WirelessShort(char s[10 + 1]) const
    {
        const char* name = wireless;
        if (!strncmp(name, "Matek-", 6)) name += 6;
        uint8_t n = 0;
        while (n < 10 && name[n] && name[n] != ' ') { s[n] = name[n]; n++; }
        s[n] = '\0';
    }

  private:
    char wireless[48];
};


#endif // INFO_H
