//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// Some Utilities
//*******************************************************
#ifndef UTILS_H
#define UTILS_H
#pragma once


#include <inttypes.h>


//-- string functions

void strbufstrcpy(char* const res, const char* const src, uint16_t len);
void strstrbufcpy(char* const res, const char* const src, uint16_t len);
bool strbufeq(char* const s1, const char* const s2, uint16_t len);
bool optstr_is(const char* opt, const char* name);

void remove_leading_zeros(char* const s);


#endif // UTILS_H
