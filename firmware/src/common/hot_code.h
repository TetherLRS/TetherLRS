//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What an ESP32-C3 runs from its RAM. Its cache is small, and what runs once per frame has to come from the flash each time,
// just when the frame is due
//*******************************************************
#ifndef HOT_CODE_H
#define HOT_CODE_H


#ifdef __riscv
#include <esp_attr.h>
#define HOT_CODE  IRAM_ATTR
#else
#define HOT_CODE
#endif


#endif // HOT_CODE_H
