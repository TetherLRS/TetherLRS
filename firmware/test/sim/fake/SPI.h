#pragma once
#include "Arduino.h"
#define SPI_MSBFIRST 1
#define SPI_MODE0    0
typedef int spi_t;
void spiTransferBytesNL(spi_t* bus, const uint8_t* out, uint8_t* in, uint32_t len);
static inline void spiEndTransaction(spi_t*) {}
static inline void spiSimpleTransaction(spi_t*) {}
struct tFakeSpi {
    spi_t* bus(void) { return nullptr; }
    void begin(int, int, int, int) {}
    void setFrequency(uint32_t) {}
    void setBitOrder(int) {}
    void setDataMode(int) {}
};
extern tFakeSpi SPI;
