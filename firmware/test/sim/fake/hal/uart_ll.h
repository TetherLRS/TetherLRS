#pragma once
#include "../Arduino.h"

typedef struct { int no; } uart_dev_t;
#define UART_INTR_FRAM_ERR  (1 << 3)
static uart_dev_t sim_uart[3] = { { 0 }, { 1 }, { 2 } };
#define UART_LL_GET_HW(n)  (&sim_uart[n])
static inline HardwareSerial* sim_serial(uart_dev_t* hw) { return (hw->no == 0) ? &Serial : (hw->no == 1) ? &Serial1 : &Serial2; }
static inline uint32_t uart_ll_get_intraw_mask(uart_dev_t* hw) { return (sim_serial(hw)->rx_error()) ? UART_INTR_FRAM_ERR : 0; }
static inline void uart_ll_clr_intsts_mask(uart_dev_t* hw, uint32_t mask) { if (mask & UART_INTR_FRAM_ERR) sim_serial(hw)->rx_error_clear(); }
