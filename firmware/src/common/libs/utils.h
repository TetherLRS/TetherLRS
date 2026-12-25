//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Texts
//*******************************************************
#ifndef UTILS_H
#define UTILS_H
#pragma once


#include <inttypes.h>


// a field of a message has len characters, and no end when all of them are used
void strbufstrcpy(char* const field, const char* const s, uint16_t len);
void strstrbufcpy(char* const s, const char* const field, uint16_t len); // s has room for one more

char to_lower(char c); // the C library's has a table of 257 bytes
bool same_text(const char* a, const char* b);
bool text_to_number(uint32_t* const n, const char* s);


#endif // UTILS_H
