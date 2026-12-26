// Link simulation: as much of the ESP32's Arduino core and IDF as the firmware calls. The functions are in ../node.cpp.
#ifndef FAKE_ARDUINO_H
#define FAKE_ARDUINO_H
#pragma once

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

#define _Static_assert       static_assert // as newlib has it for C++
#define IRAM_ATTR
#define DRAM_ATTR
#define _NOP()               sim_advance(50)
#define RTC_NOINIT_ATTR      __attribute__((section("rtcnoinit")))
#define CONFIG_IDF_TARGET_ESP32 1

void sim_advance(int64_t ns);

#define LOW                  0
#define HIGH                 1
#define INPUT                1
#define OUTPUT               3
#define INPUT_PULLUP         5
#define RISING               1
#define FALLING              2

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t v);
int digitalRead(uint8_t pin);
void attachInterrupt(uint8_t pin, void (*isr)(void), int mode);
void detachInterrupt(uint8_t pin);
unsigned long micros(void);
unsigned long millis(void);
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);

void sim_pins(uint64_t mask, bool high);

template <int SHIFT, bool LEVEL>
struct tFakeGpioReg { void operator=(uint32_t v) { sim_pins((uint64_t)v << SHIFT, LEVEL); } };
typedef struct
{
    tFakeGpioReg<0, true> out_w1ts;
    tFakeGpioReg<0, false> out_w1tc;
    struct { tFakeGpioReg<32, true> data; } out1_w1ts;
    struct { tFakeGpioReg<32, false> data; } out1_w1tc;
} tFakeGpio;
extern tFakeGpio GPIO;

typedef struct { uint64_t pin_bit_mask; int mode, pull_up_en, pull_down_en, intr_type; } gpio_config_t;
enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT, GPIO_PULLUP_DISABLE, GPIO_PULLUP_ENABLE, GPIO_PULLDOWN_DISABLE, GPIO_INTR_DISABLE };
static inline int gpio_config(const gpio_config_t*) { return 0; }

typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED  0
void sim_irq_off(void);
void sim_irq_on(void);
#define taskENTER_CRITICAL_ISR(m)     (void)(m)
#define taskEXIT_CRITICAL_ISR(m)      (void)(m)
#define taskENTER_CRITICAL(m)         do { (void)(m); sim_irq_off(); } while (0)
#define taskEXIT_CRITICAL(m)          do { (void)(m); sim_irq_on(); } while (0)

typedef int hw_timer_t;
hw_timer_t* timerBegin(uint8_t num, uint16_t divider, bool up);
void timerAttachInterrupt(hw_timer_t* t, void (*isr)(void), bool edge);
void timerAlarmWrite(hw_timer_t* t, uint64_t us, bool reload);
void timerAlarmEnable(hw_timer_t* t);

typedef int esp_err_t;
#define ESP_OK 0
typedef enum {
    ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT,
    ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, ESP_RST_SDIO,
} esp_reset_reason_t;
esp_reset_reason_t esp_reset_reason(void);
void esp_restart(void);
uint32_t esp_random(void);
void esp_efuse_mac_get_default(uint8_t* mac);

#ifdef DEVICE_HAS_I2C_DISPLAY // the ground radio has a display and keys
#define HAL_I2C_MODULE_ENABLED
#define I2C_SDA_IO           21
#define I2C_SCL_IO           22
#define I2C_CLOCKSPEED       400000
static inline void fiveway_init(void) {}
uint8_t fiveway_read(void);
#endif

#define SERIAL_8N1 0
#define SERIAL_8N2 1
#define SERIAL_8E1 2
#define SERIAL_8E2 3
#define SERIAL_8O1 4
#define SERIAL_8O2 5

class HardwareSerial
{
  public:
    HardwareSerial(int _port) : port(_port) {}
    void begin(uint32_t baud, uint32_t config = SERIAL_8N1, int rx = -1, int tx = -1);
    void end(void) { started = false; }
    void updateBaudRate(uint32_t baud);
    void setTxBufferSize(size_t) {}
    void setRxBufferSize(size_t n) { rx_size = n; }
    void setRxFIFOFull(int) {}
    void setRxTimeout(int) {}
    int available(void);
    int read(void);
    size_t read(uint8_t* buf, size_t len);
    int availableForWrite(void);
    size_t write(const uint8_t* buf, size_t len);
    operator bool() const { return started; }
    bool rx_error(void) { rx_poll(); return error; } // a byte without its stop bit
    void rx_error_clear(void) { error = false; }

  private:
    void rx_poll(void);
    int port;
    bool started = false;
    uint32_t rate = 0;
    size_t rx_size = 256;
    bool error = false;
    uint8_t fifo[8192];
    uint32_t fifo_in = 0, fifo_out = 0;
    uint32_t line_i = 0; // the next byte of the line
    int64_t line_free = 0; // the receiver looks for a start bit from here on
    int64_t tx_free = 0; // the last byte is out
};
extern HardwareSerial Serial, Serial1, Serial2;

class HWCDC // the chip's own USB, with no cable in
{
  public:
    void begin(void) {}
    void setRxBufferSize(size_t) {}
    void setTxBufferSize(size_t) {}
    void setTxTimeoutMs(uint32_t) {}
    int available(void) { return 0; }
    int read(void) { return -1; }
    int availableForWrite(void) { return 0; }
    size_t write(const uint8_t*, size_t len) { return len; }
    operator bool() const { return false; }
};
extern HWCDC USBSerial;

#endif
