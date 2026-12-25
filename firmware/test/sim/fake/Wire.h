// Link simulation: I2C with a display on it, see ../node.cpp
#pragma once
#include "Arduino.h"
class TwoWire
{
  public:
    bool begin(int, int, uint32_t _hz) { hz = _hz; return true; }
    size_t setBufferSize(size_t n) { size = n; return n; }
    void setTimeout(uint16_t) {}
    void beginTransmission(uint8_t _adr) { adr = _adr; num = 0; }
    size_t write(uint8_t c) { if (num >= size) return 0; buf[num++] = c; return 1; }
    size_t write(const uint8_t* b, size_t len) { size_t n = 0; while (n < len && write(b[n])) n++; return n; }
    uint8_t endTransmission(bool stop);

  private:
    uint32_t hz = 100000;
    uint8_t adr;
    uint8_t buf[512];
    size_t size = 128, num = 0;
};
extern TwoWire Wire;

typedef int BaseType_t;
typedef struct tFakeTask* TaskHandle_t;
#define pdTRUE         1
#define pdPASS         1
#define portMAX_DELAY  0xFFFFFFFF
BaseType_t xTaskCreatePinnedToCore(void (*f)(void*), const char* name, uint32_t stack, void* arg, int priority, TaskHandle_t* t, int core);
void xTaskNotifyGive(TaskHandle_t t);
uint32_t ulTaskNotifyTake(int clear, uint32_t wait);
