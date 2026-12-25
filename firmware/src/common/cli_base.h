//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What the command lines of both ends share: the line as it is typed, its parts, and the parameters as text
//*******************************************************
// The tool reads what is printed here: tool/src/lib/device/cli-parse.ts
#ifndef CLI_BASE_H
#define CLI_BASE_H
#pragma once


#include "params.h"


#define CLI_LINEND     "\r\n"
#define CLI_LINE_LEN   90 // with the end; a link key's line has 74
#define CLI_LINE_ROOM  110 // what a line that is printed may need of the port's queue, the smallest of them holds 255


class tCliBase
{
  protected:
    tSerialBase* com;
    tParams params;

    char line[CLI_LINE_LEN]; // without blanks at its ends once it is complete
    uint8_t len;
    char last; // character that came


    void LineClear(void) { len = 0; line[0] = '\0'; }
    bool LineOk(void) const { return len < sizeof(line); } // false: it was longer

    // false: there is none. A line end of two of them counts once
    bool CharTake(char* const c)
    {
        while (com->available()) {
            char before = last;
            *c = last = com->getc();
            if (*c != '\n' || before != '\r') return true;
        }
        return false;
    }

    // a character comes, and is echoed; true: the line is complete
    bool LineTake(char c)
    {
        switch (c) {
        case '\r': case '\n': case ',': case ';':
            if (!LineOk()) return true;
            while (len && line[len - 1] == ' ') len--;
            line[len] = '\0';
            return true;
        case '\b': case 0x7F:
            if (len) { len--; puts("\b \b"); }
            return false;
        }
        if (c < 0x20 || c > 0x7E) return false; // part of something else
        putc(c);
        if (c == ' ' && !len) return false;
        if (len < sizeof(line) - 1) line[len] = c;
        if (len < sizeof(line)) len++;
        return false;
    }

    // what comes after a command's name, nullptr: this is another command
    char* After(const char* name)
    {
        char* s = line;
        for (; *name; name++, s++) {
            if (tolower((uint8_t)*s) != *name) return nullptr;
            if (*name == ' ') while (s[1] == ' ') s++; // one or several
        }
        if (*s && *s != ' ' && *s != '=') return nullptr;
        while (*s == ' ') s++;
        return s;
    }

    bool Is(const char* const name) { const char* const s = After(name); return s && !*s; }

    // the '=' and the blanks behind it do not count; nullptr: there is no '='
    static char* Value(const char* s)
    {
        s = strchr(s, '=');
        if (!s) return nullptr;
        do { s++; } while (*s == ' ');
        return (char*)s; // as strchr() does
    }

    // of a 'p name = value': "?" when the value is what one wants to know; nullptr: there is no such parameter
    const char* ParamValue(uint8_t* const idx, char* const text)
    {
        char* const value = Value(text);
        if (value) *strchr(text, '=') = '\0';
        if (!params.Find(idx, text)) { putsn("err: invalid parameter name"); return nullptr; }
        return (value) ? value : "?";
    }

    PARAM_SET_ENUM ParamSet(uint8_t idx, const char* const value)
    {
        PARAM_SET_ENUM res = params.SetText(idx, value);
        if (res == PARAM_REFUSED) {
            if (idx == PARAM_OF(Common[0].Privacy) && !key_shared()) {
                putsn("err: the receiver does not have this radio's key, bind them first or set the same link key in both");
            } else {
                putsn((*value) ? "err: invalid value" : "err: no value specified");
            }
        } else
        if (params.KeyWanting(idx)) putsn("warn: no link without a key, bind the radios or set the same link key in both");
        return res;
    }

    void PrintParam(uint8_t idx)
    {
        static const char* const skips[] = { " /--", " /e1", " /e6", " /e11", " /e13" }; // of WiFi's channels

        puts("  "); puts(param_table[idx].name); puts(" = ");
        uint8_t choices = params.Choices(idx);
        if (!choices) { putsn("- (unavailable)"); return; }

        char s[PARAM_OPTION_LEN];
        params.Text(s, idx);
        puts(s);
        if (param_table[idx].kind == PARAM_PHRASE) {
            if (*params.Value(PARAM_OF(Common[0].FrequencyBand)) == SETUP_FREQUENCY_BAND_2P4_GHZ) puts(skips[except_from_bindphrase(s)]);
        } else {
            puts(" ["); puts(utoBCD_s(*params.Value(idx))); putc(']');
            if (choices == 1) puts("(unchangeable)");
        }
        putsn("");
    }

    void PrintOptions(uint8_t idx)
    {
        if (param_table[idx].kind == PARAM_PHRASE) { putsn("  [a-z0-9#-._]"); return; }

        char s[PARAM_OPTION_LEN];
        uint16_t allowed = params.Allowed(idx);
        for (uint8_t i = 0; params.Option(s, idx, i); i++) {
            if (!(allowed & (1 << i))) continue;
            puts("  "); puts(utoBCD_s(i)); puts(" = "); putsn(s);
        }
    }

    void putc(char c) { com->putc(c); }
    void puts(const char* const s) { com->puts(s); }
    void putsn(const char* const s) { com->puts(s); com->puts(CLI_LINEND); }
};


#endif // CLI_BASE_H
