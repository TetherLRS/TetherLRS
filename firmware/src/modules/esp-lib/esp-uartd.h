//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UARTD
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UARTD_H
#define ESPLIB_UARTD_H


#ifdef ESP32
#include <hal/uart_ll.h>
#endif


//-------------------------------------------------------
// Enums
//-------------------------------------------------------
#ifndef ESPLIB_UART_ENUMS
#define ESPLIB_UART_ENUMS

typedef enum {
    XUART_PARITY_NO = 0,
    XUART_PARITY_EVEN,
    XUART_PARITY_ODD,
} UARTPARITYENUM;

typedef enum {
//    UART_STOPBIT_0_5 = 0, // not supported by ESP
    UART_STOPBIT_1 = 0,
    UART_STOPBIT_2,
} UARTSTOPBITENUM;

#endif


//-------------------------------------------------------
// Defines
//-------------------------------------------------------

#ifdef UARTD_USE_SERIAL
  #define UARTD_SERIAL_NO       Serial
#elif defined UARTD_USE_SERIAL1
  #define UARTD_SERIAL_NO       Serial1
#elif defined UARTD_USE_SERIAL2
  #define UARTD_SERIAL_NO       Serial2
#else
  #error UARTD_SERIAL_NO must be defined!
#endif

#ifdef UARTD_USE_SERIAL
  #define UARTD_NO              0
#elif defined UARTD_USE_SERIAL1
  #define UARTD_NO              1
#else
  #define UARTD_NO              2
#endif

#ifndef UARTD_TXBUFSIZE
  #define UARTD_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UARTD_RXBUFSIZE
  #define UARTD_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UARTD_TXBUFSIZE > 0) && (UARTD_TXBUFSIZE < 256)
    #error UARTD_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UARTD_RXBUFSIZE > 0) && (UARTD_RXBUFSIZE < 256)
    #error UARTD_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

#if UARTD_TXBUFSIZE > 0
// What goes out waits here, and the hardware's 128 bytes are filled up from it with every write and each millisecond.
// The ESP8266 core has no queue at all: more than those 128 bytes held the main loop up, the frame after it went out
// late and was lost, one in two (measured on an ESP8285). The ESP32's driver has one, but cannot tell what still fits.
static uint8_t uartd_txbuf[UARTD_TXBUFSIZE];
static uint16_t uartd_txwrite = 0;
static uint16_t uartd_txread = 0;


void uartd_tx_poll(void)
{
    while (uartd_txread != uartd_txwrite) {
        int room = UARTD_SERIAL_NO.availableForWrite() - 1; // for the last one the ESP8266 core would wait
        if (room <= 0) return;
        uint16_t len = ((uartd_txwrite > uartd_txread) ? uartd_txwrite : UARTD_TXBUFSIZE) - uartd_txread;
        if (len > room) len = room;
        UARTD_SERIAL_NO.write(&uartd_txbuf[uartd_txread], len);
        uartd_txread = (uartd_txread + len) & (UARTD_TXBUFSIZE - 1);
    }
}


uint16_t uartd_tx_room(void)
{
    return (uartd_txread - uartd_txwrite - 1) & (UARTD_TXBUFSIZE - 1);
}


// what finds no room waits for it, uartd_tx_room() tells before
void uartd_putbuf(uint8_t* buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uartd_txwrite + 1) & (UARTD_TXBUFSIZE - 1);
        while (next == uartd_txread) {
            if (!UARTD_SERIAL_NO) return; // not started, it never empties
            uartd_tx_poll();
        }
        uartd_txbuf[uartd_txwrite] = buf[i];
        uartd_txwrite = next;
    }
    uartd_tx_poll();
}

#else

void uartd_tx_poll(void) {}


uint16_t uartd_tx_room(void)
{
    int room = UARTD_SERIAL_NO.availableForWrite();
    return (room > 0) ? room : 0;
}


void uartd_putbuf(uint8_t* buf, uint16_t len)
{
    UARTD_SERIAL_NO.write(buf, len);
}

#endif


uint16_t uartd_tx_notfull(void)
{
    return 1; // uartd_putbuf() waits
}


void uartd_tx_flush(void)
{
    // what is queued goes out by itself
}


//-------------------------------------------------------
// RX routines
//-------------------------------------------------------

#ifdef ESP32
// The driver's buffer is emptied into this one each millisecond, all at once, for it must never fill: it frees no room
// until all it holds is read, and until then each byte read waits up to 1 ms for room for what its interrupt still
// has. With more data coming in than the link carries the main loop missed its frames and the link was lost (measured
// on a C3). What finds no room here is dropped.
static uint8_t uartd_rxbuf[UARTD_RXBUFSIZE];
static uint16_t uartd_rxwrite = 0;
static uint16_t uartd_rxread = 0;
static uint16_t uartd_rxcount = 0; // all bytes which came, runs over


void uartd_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UARTD_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        uartd_rxcount += len;
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uartd_rxwrite + 1) & (UARTD_RXBUFSIZE - 1);
            if (next == uartd_rxread) break;
            uartd_rxbuf[uartd_rxwrite] = buf[i];
            uartd_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uartd_getc(void)
{
    if (uartd_rxread == uartd_rxwrite) return -1;
    char c = uartd_rxbuf[uartd_rxread];
    uartd_rxread = (uartd_rxread + 1) & (UARTD_RXBUFSIZE - 1);
    return c;
}


void uartd_getbuf(uint8_t* buf, uint16_t len)
{
    while (len--) *(buf++) = uartd_getc();
}


void uartd_rx_flush(void)
{
    uartd_rx_poll();
    uartd_rxread = uartd_rxwrite;
}


uint16_t uartd_rx_bytesavailable(void)
{
    uartd_rx_poll();
    return (uartd_rxwrite - uartd_rxread) & (UARTD_RXBUFSIZE - 1);
}


uint16_t uartd_rx_available(void)
{
    if (uartd_rxread == uartd_rxwrite) uartd_rx_poll();
    return (uartd_rxread != uartd_rxwrite) ? 1 : 0;
}


// a byte came without its stop bit since the last call. The driver leaves this interrupt off, so its flag stays for us
bool uartd_rx_frameerror(void)
{
    uart_dev_t* hw = UART_LL_GET_HW(UARTD_NO);
    if (!(uart_ll_get_intraw_mask(hw) & UART_INTR_FRAM_ERR)) return false;
    uart_ll_clr_intsts_mask(hw, UART_INTR_FRAM_ERR);
    return true;
}

#else

static uint16_t uartd_rxtaken = 0; // all bytes which were read, runs over


IRAM_ATTR char uartd_getc(void)
{
    uartd_rxtaken++;
    return (char)UARTD_SERIAL_NO.read();
}

IRAM_ATTR void uartd_getbuf(uint8_t* buf, uint16_t len)
{
    uartd_rxtaken += len;
    UARTD_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uartd_rx_flush(void)
{
    while (UARTD_SERIAL_NO.available() > 0) uartd_getc();
}


IRAM_ATTR uint16_t uartd_rx_bytesavailable(void)
{
    int available = UARTD_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uartd_rx_available(void)
{
    return (UARTD_SERIAL_NO.available() > 0) ? 1 : 0;
}


// as on the ESP32. The core's own error flag tells every pause too, so it is kept from this one
bool uartd_rx_frameerror(void)
{
    USIE(UART0) &=~ (1 << UIFR);
    if (!(USIR(UART0) & (1 << UIFR))) return false;
    USIC(UART0) = (1 << UIFR);
    return true;
}

#endif


uint16_t uartd_rx_count(void) // all bytes which came, runs over
{
#ifdef ESP32
    return uartd_rxcount;
#else
    return uartd_rxtaken + uartd_rx_bytesavailable();
#endif
}


// each millisecond from the main loop
void uartd_poll(void)
{
#ifdef ESP32
    uartd_rx_poll(); // the ESP8266 core drops by itself what finds no room
#endif
    uartd_tx_poll();
}


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
void _uartd_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#if UARTD_TXBUFSIZE > 0
    uartd_txread = uartd_txwrite;
#endif

#ifdef ESP32
    UARTD_SERIAL_NO.setTxBufferSize(0); // only the hardware's, the queue is ours
    UARTD_SERIAL_NO.setRxBufferSize(UARTD_RXBUFSIZE);

    uint32_t config = SERIAL_8N1;
    switch (parity) {
        case XUART_PARITY_NO:
            switch (stopbits) {
                case UART_STOPBIT_1: config = SERIAL_8N1; break;
                case UART_STOPBIT_2: config = SERIAL_8N2; break;
            }
            break;
        case XUART_PARITY_EVEN:
            switch (stopbits) {
                case UART_STOPBIT_1: config = SERIAL_8E1; break;
                case UART_STOPBIT_2: config = SERIAL_8E2; break;
            }
            break;
        case XUART_PARITY_ODD:
            switch (stopbits) {
                case UART_STOPBIT_1: config = SERIAL_8O1; break;
                case UART_STOPBIT_2: config = SERIAL_8O2; break;
            }
            break;
    }
#if defined UARTD_USE_TX_IO || defined UARTD_USE_RX_IO // both need to be defined
    UARTD_SERIAL_NO.begin(baud, config, UARTD_USE_RX_IO, UARTD_USE_TX_IO);
#else
    UARTD_SERIAL_NO.begin(baud, config);
#endif

    UARTD_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UARTD_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UARTD_SERIAL_NO.setRxBufferSize(UARTD_RXBUFSIZE);
    UARTD_SERIAL_NO.begin(baud);
#endif
}


void uartd_setbaudrate(uint32_t baud)
{
    UARTD_SERIAL_NO.end();
    _uartd_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


// while it runs, both queues stay
void uartd_changebaudrate(uint32_t baud)
{
    UARTD_SERIAL_NO.updateBaudRate(baud);
}


void uartd_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UARTD_SERIAL_NO.end();
    _uartd_initit(baud, parity, stopbits);
}


void uartd_init_isroff(void)
{
    UARTD_SERIAL_NO.end();
    _uartd_initit(UARTD_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uartd_init(void)
{
    uartd_init_isroff();
    // isr is enabled !
}

void uartd_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uartd_has_systemboot(void)
{
#if defined UARTD_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UARTD_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UARTD_USE_TX_IO || (UARTD_USE_TX_IO == IO_P21 && UARTD_USE_RX_IO == IO_P20))
    return 1;
#elif defined UARTD_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UARTD_USE_TX_IO || (UARTD_USE_TX_IO == IO_P43 && UARTD_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UARTD_H
