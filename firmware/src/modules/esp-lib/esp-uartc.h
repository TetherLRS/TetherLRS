//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UARTC
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UARTC_H
#define ESPLIB_UARTC_H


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

#ifdef UARTC_USE_SERIAL
  #define UARTC_SERIAL_NO       Serial
#elif defined UARTC_USE_SERIAL1
  #define UARTC_SERIAL_NO       Serial1
#elif defined UARTC_USE_SERIAL2
  #define UARTC_SERIAL_NO       Serial2
#else
  #error UARTC_SERIAL_NO must be defined!
#endif

#ifdef UARTC_USE_SERIAL
  #define UARTC_NO              0
#elif defined UARTC_USE_SERIAL1
  #define UARTC_NO              1
#else
  #define UARTC_NO              2
#endif

#ifndef UARTC_TXBUFSIZE
  #define UARTC_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UARTC_RXBUFSIZE
  #define UARTC_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UARTC_TXBUFSIZE > 0) && (UARTC_TXBUFSIZE < 256)
    #error UARTC_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UARTC_RXBUFSIZE > 0) && (UARTC_RXBUFSIZE < 256)
    #error UARTC_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

#if UARTC_TXBUFSIZE > 0
// What goes out waits here, and the hardware's 128 bytes are filled up from it with every write and each millisecond.
// The ESP8266 core has no queue at all: more than those 128 bytes held the main loop up, the frame after it went out
// late and was lost, one in two (measured on an ESP8285). The ESP32's driver has one, but cannot tell what still fits.
static uint8_t uartc_txbuf[UARTC_TXBUFSIZE];
static uint16_t uartc_txwrite = 0;
static uint16_t uartc_txread = 0;


void uartc_tx_poll(void)
{
    while (uartc_txread != uartc_txwrite) {
        int room = UARTC_SERIAL_NO.availableForWrite() - 1; // for the last one the ESP8266 core would wait
        if (room <= 0) return;
        uint16_t len = ((uartc_txwrite > uartc_txread) ? uartc_txwrite : UARTC_TXBUFSIZE) - uartc_txread;
        if (len > room) len = room;
        UARTC_SERIAL_NO.write(&uartc_txbuf[uartc_txread], len);
        uartc_txread = (uartc_txread + len) & (UARTC_TXBUFSIZE - 1);
    }
}


uint16_t uartc_tx_room(void)
{
    return (uartc_txread - uartc_txwrite - 1) & (UARTC_TXBUFSIZE - 1);
}


// what finds no room waits for it, uartc_tx_room() tells before
void uartc_putbuf(uint8_t* buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uartc_txwrite + 1) & (UARTC_TXBUFSIZE - 1);
        while (next == uartc_txread) {
            if (!UARTC_SERIAL_NO) return; // not started, it never empties
            uartc_tx_poll();
        }
        uartc_txbuf[uartc_txwrite] = buf[i];
        uartc_txwrite = next;
    }
    uartc_tx_poll();
}

#else

void uartc_tx_poll(void) {}


uint16_t uartc_tx_room(void)
{
    int room = UARTC_SERIAL_NO.availableForWrite();
    return (room > 0) ? room : 0;
}


void uartc_putbuf(uint8_t* buf, uint16_t len)
{
    UARTC_SERIAL_NO.write(buf, len);
}

#endif


uint16_t uartc_tx_notfull(void)
{
    return 1; // uartc_putbuf() waits
}


void uartc_tx_flush(void)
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
static uint8_t uartc_rxbuf[UARTC_RXBUFSIZE];
static uint16_t uartc_rxwrite = 0;
static uint16_t uartc_rxread = 0;
static uint16_t uartc_rxcount = 0; // all bytes which came, runs over


void uartc_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UARTC_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        uartc_rxcount += len;
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uartc_rxwrite + 1) & (UARTC_RXBUFSIZE - 1);
            if (next == uartc_rxread) break;
            uartc_rxbuf[uartc_rxwrite] = buf[i];
            uartc_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uartc_getc(void)
{
    if (uartc_rxread == uartc_rxwrite) return -1;
    char c = uartc_rxbuf[uartc_rxread];
    uartc_rxread = (uartc_rxread + 1) & (UARTC_RXBUFSIZE - 1);
    return c;
}


void uartc_getbuf(uint8_t* buf, uint16_t len)
{
    while (len--) *(buf++) = uartc_getc();
}


void uartc_rx_flush(void)
{
    uartc_rx_poll();
    uartc_rxread = uartc_rxwrite;
}


uint16_t uartc_rx_bytesavailable(void)
{
    uartc_rx_poll();
    return (uartc_rxwrite - uartc_rxread) & (UARTC_RXBUFSIZE - 1);
}


uint16_t uartc_rx_available(void)
{
    if (uartc_rxread == uartc_rxwrite) uartc_rx_poll();
    return (uartc_rxread != uartc_rxwrite) ? 1 : 0;
}


// a byte came without its stop bit since the last call. The driver leaves this interrupt off, so its flag stays for us
bool uartc_rx_frameerror(void)
{
    uart_dev_t* hw = UART_LL_GET_HW(UARTC_NO);
    if (!(uart_ll_get_intraw_mask(hw) & UART_INTR_FRAM_ERR)) return false;
    uart_ll_clr_intsts_mask(hw, UART_INTR_FRAM_ERR);
    return true;
}

#else

static uint16_t uartc_rxtaken = 0; // all bytes which were read, runs over


IRAM_ATTR char uartc_getc(void)
{
    uartc_rxtaken++;
    return (char)UARTC_SERIAL_NO.read();
}

IRAM_ATTR void uartc_getbuf(uint8_t* buf, uint16_t len)
{
    uartc_rxtaken += len;
    UARTC_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uartc_rx_flush(void)
{
    while (UARTC_SERIAL_NO.available() > 0) uartc_getc();
}


IRAM_ATTR uint16_t uartc_rx_bytesavailable(void)
{
    int available = UARTC_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uartc_rx_available(void)
{
    return (UARTC_SERIAL_NO.available() > 0) ? 1 : 0;
}


// as on the ESP32. The core's own error flag tells every pause too, so it is kept from this one
bool uartc_rx_frameerror(void)
{
    USIE(UART0) &=~ (1 << UIFR);
    if (!(USIR(UART0) & (1 << UIFR))) return false;
    USIC(UART0) = (1 << UIFR);
    return true;
}

#endif


uint16_t uartc_rx_count(void) // all bytes which came, runs over
{
#ifdef ESP32
    return uartc_rxcount;
#else
    return uartc_rxtaken + uartc_rx_bytesavailable();
#endif
}


// each millisecond from the main loop
void uartc_poll(void)
{
#ifdef ESP32
    uartc_rx_poll(); // the ESP8266 core drops by itself what finds no room
#endif
    uartc_tx_poll();
}


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
void _uartc_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#if UARTC_TXBUFSIZE > 0
    uartc_txread = uartc_txwrite;
#endif

#ifdef ESP32
    UARTC_SERIAL_NO.setTxBufferSize(0); // only the hardware's, the queue is ours
    UARTC_SERIAL_NO.setRxBufferSize(UARTC_RXBUFSIZE);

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
#if defined UARTC_USE_TX_IO || defined UARTC_USE_RX_IO // both need to be defined
    UARTC_SERIAL_NO.begin(baud, config, UARTC_USE_RX_IO, UARTC_USE_TX_IO);
#else
    UARTC_SERIAL_NO.begin(baud, config);
#endif

    UARTC_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UARTC_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UARTC_SERIAL_NO.setRxBufferSize(UARTC_RXBUFSIZE);
    UARTC_SERIAL_NO.begin(baud);
#endif
}


void uartc_setbaudrate(uint32_t baud)
{
    UARTC_SERIAL_NO.end();
    _uartc_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


// while it runs, both queues stay
void uartc_changebaudrate(uint32_t baud)
{
    UARTC_SERIAL_NO.updateBaudRate(baud);
}


void uartc_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UARTC_SERIAL_NO.end();
    _uartc_initit(baud, parity, stopbits);
}


void uartc_init_isroff(void)
{
    UARTC_SERIAL_NO.end();
    _uartc_initit(UARTC_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uartc_init(void)
{
    uartc_init_isroff();
    // isr is enabled !
}

void uartc_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uartc_has_systemboot(void)
{
#if defined UARTC_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UARTC_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UARTC_USE_TX_IO || (UARTC_USE_TX_IO == IO_P21 && UARTC_USE_RX_IO == IO_P20))
    return 1;
#elif defined UARTC_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UARTC_USE_TX_IO || (UARTC_USE_TX_IO == IO_P43 && UARTC_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UARTC_H
