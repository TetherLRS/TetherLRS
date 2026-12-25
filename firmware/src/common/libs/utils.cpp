//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Texts
//*******************************************************

#include <string.h>
#include "utils.h"


void strbufstrcpy(char* const field, const char* const s, uint16_t len)
{
    strncpy(field, s, len); // fills up with zeros
}


void strstrbufcpy(char* const s, const char* const field, uint16_t len)
{
    strncpy(s, field, len);
    s[len] = '\0';
}


char to_lower(char c) { return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c; }


// as one types a name: case, blanks and '_' do not count
bool same_text(const char* a, const char* b)
{
    while (true) {
        while (*a == ' ' || *a == '_') a++;
        while (*b == ' ' || *b == '_') b++;
        if (to_lower(*a) != to_lower(*b)) return false;
        if (!*a) return true;
        a++;
        b++;
    }
}


// false: there is something else than up to 9 digits, or nothing. Blanks at the ends do not count
bool text_to_number(uint32_t* const n, const char* s)
{
    while (*s == ' ') s++;
    *n = 0;
    uint8_t num = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
        if (++num > 9) return false;
        *n = 10 * *n + (*s - '0');
    }
    while (*s == ' ') s++;
    return num && !*s;
}
