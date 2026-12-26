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


#include <stdarg.h>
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
            if (to_lower(*s) != *name) return nullptr;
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

    // what is set or stops the link now would come between the store and the receivers
    bool Storing(void)
    {
        if (!setup_storing()) return false;
        putsn("err: storing, try again");
        return true;
    }

    PARAM_SET_ENUM ParamSet(uint8_t idx, const char* const value)
    {
        PARAM_SET_ENUM res = params.SetText(idx, value);
        if (res == PARAM_REFUSED) {
            if (Storing()) return res;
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

        say("  %s = ", param_table[idx].name);
        uint8_t choices = params.Choices(idx);
        if (!choices) { putsn("- (unavailable)"); return; }

        char s[PARAM_OPTION_LEN];
        params.Text(s, idx);
        puts(s);
        if (param_table[idx].kind == PARAM_PHRASE) {
            if (*params.Value(PARAM_OF(Common[0].FrequencyBand)) == SETUP_FREQUENCY_BAND_2P4_GHZ) puts(skips[except_from_bindphrase(s)]);
        } else {
            say(" [%u]", *params.Value(idx));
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
            say("  %u = %s\n", i, s);
        }
    }

    void putc(char c) { com->putc(c); }
    void puts(const char* const s) { com->puts(s); }
    void putsn(const char* const s) { com->puts(s); com->puts(CLI_LINEND); }

    // as printf(), a '\n' ends the line: %s, %c, %% and %u, %03u with zeros in front, % 04d with its sign or a blank too
    void say(const char* f, ...)
    {
        va_list args;
        va_start(args, f);
        while (*f) {
            const char* const text = f;
            while (*f && *f != '%' && *f != '\n') f++;
            com->putbuf((uint8_t*)text, f - text);
            if (!*f) break;
            if (*f++ == '\n') { puts(CLI_LINEND); continue; }

            bool sign = (*f == ' ');
            if (sign) f++;
            uint8_t digits = 0;
            while (*f >= '0' && *f <= '9') digits = 10 * digits + *f++ - '0';
            char what = *f++;
            if (what == '%') { putc(what); continue; }
            if (what == 's') { puts(va_arg(args, const char*)); continue; }
            uint32_t v = va_arg(args, uint32_t);
            if (what == 'c') { putc(v); continue; }

            char s[11]; // from its end: 10 digits and a sign
            uint8_t i = sizeof(s);
            bool minus = (sign && (int32_t)v < 0);
            if (minus) v = -v;
            do { s[--i] = '0' + v % 10; v /= 10; } while (v || sizeof(s) - i + sign < digits);
            if (sign) s[--i] = (minus) ? '-' : ' ';
            com->putbuf((uint8_t*)&s[i], sizeof(s) - i);
        }
        va_end(args);
    }
};


#endif // CLI_BASE_H
