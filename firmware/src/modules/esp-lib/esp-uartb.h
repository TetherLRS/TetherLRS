//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UARTB
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UARTB_H
#define ESPLIB_UARTB_H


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

#ifdef UARTB_USE_SERIAL
  #define UARTB_SERIAL_NO       Serial
#elif defined UARTB_USE_SERIAL1
  #define UARTB_SERIAL_NO       Serial1
#elif defined UARTB_USE_SERIAL2
  #define UARTB_SERIAL_NO       Serial2
#else
  #error UARTB_SERIAL_NO must be defined!
#endif

#ifdef UARTB_USE_SERIAL
  #define UARTB_NO              0
#elif defined UARTB_USE_SERIAL1
  #define UARTB_NO              1
#else
  #define UARTB_NO              2
#endif

#ifndef UARTB_TXBUFSIZE
  #define UARTB_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UARTB_RXBUFSIZE
  #define UARTB_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UARTB_TXBUFSIZE > 0) && (UARTB_TXBUFSIZE < 256)
    #error UARTB_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UARTB_RXBUFSIZE > 0) && (UARTB_RXBUFSIZE < 256)
    #error UARTB_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

#if UARTB_TXBUFSIZE > 0
// What goes out waits here, and the hardware's 128 bytes are filled up from it with every write and each millisecond.
// The ESP8266 core has no queue at all: more than those 128 bytes held the main loop up, the frame after it went out
// late and was lost, one in two (measured on an ESP8285). The ESP32's driver has one, but cannot tell what still fits.
static uint8_t uartb_txbuf[UARTB_TXBUFSIZE];
static uint16_t uartb_txwrite = 0;
static uint16_t uartb_txread = 0;


void uartb_tx_poll(void)
{
    while (uartb_txread != uartb_txwrite) {
        int room = UARTB_SERIAL_NO.availableForWrite() - 1; // for the last one the ESP8266 core would wait
        if (room <= 0) return;
        uint16_t len = ((uartb_txwrite > uartb_txread) ? uartb_txwrite : UARTB_TXBUFSIZE) - uartb_txread;
        if (len > room) len = room;
        UARTB_SERIAL_NO.write(&uartb_txbuf[uartb_txread], len);
        uartb_txread = (uartb_txread + len) & (UARTB_TXBUFSIZE - 1);
    }
}


uint16_t uartb_tx_room(void)
{
    return (uartb_txread - uartb_txwrite - 1) & (UARTB_TXBUFSIZE - 1);
}


// what finds no room waits for it, uartb_tx_room() tells before
void uartb_putbuf(uint8_t* buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uartb_txwrite + 1) & (UARTB_TXBUFSIZE - 1);
        while (next == uartb_txread) {
            if (!UARTB_SERIAL_NO) return; // not started, it never empties
            uartb_tx_poll();
        }
        uartb_txbuf[uartb_txwrite] = buf[i];
        uartb_txwrite = next;
    }
    uartb_tx_poll();
}

#else

void uartb_tx_poll(void) {}


uint16_t uartb_tx_room(void)
{
    int room = UARTB_SERIAL_NO.availableForWrite();
    return (room > 0) ? room : 0;
}


void uartb_putbuf(uint8_t* buf, uint16_t len)
{
    UARTB_SERIAL_NO.write(buf, len);
}

#endif


uint16_t uartb_tx_notfull(void)
{
    return 1; // uartb_putbuf() waits
}


void uartb_tx_flush(void)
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
static uint8_t uartb_rxbuf[UARTB_RXBUFSIZE];
static uint16_t uartb_rxwrite = 0;
static uint16_t uartb_rxread = 0;
static uint16_t uartb_rxcount = 0; // all bytes which came, runs over


void uartb_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UARTB_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        uartb_rxcount += len;
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uartb_rxwrite + 1) & (UARTB_RXBUFSIZE - 1);
            if (next == uartb_rxread) break;
            uartb_rxbuf[uartb_rxwrite] = buf[i];
            uartb_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uartb_getc(void)
{
    if (uartb_rxread == uartb_rxwrite) return -1;
    char c = uartb_rxbuf[uartb_rxread];
    uartb_rxread = (uartb_rxread + 1) & (UARTB_RXBUFSIZE - 1);
    return c;
}


void uartb_getbuf(uint8_t* buf, uint16_t len)
{
    while (len--) *(buf++) = uartb_getc();
}


void uartb_rx_flush(void)
{
    uartb_rx_poll();
    uartb_rxread = uartb_rxwrite;
}


uint16_t uartb_rx_bytesavailable(void)
{
    uartb_rx_poll();
    return (uartb_rxwrite - uartb_rxread) & (UARTB_RXBUFSIZE - 1);
}


uint16_t uartb_rx_available(void)
{
    if (uartb_rxread == uartb_rxwrite) uartb_rx_poll();
    return (uartb_rxread != uartb_rxwrite) ? 1 : 0;
}


// a byte came without its stop bit since the last call. The driver leaves this interrupt off, so its flag stays for us
bool uartb_rx_frameerror(void)
{
    uart_dev_t* hw = UART_LL_GET_HW(UARTB_NO);
    if (!(uart_ll_get_intraw_mask(hw) & UART_INTR_FRAM_ERR)) return false;
    uart_ll_clr_intsts_mask(hw, UART_INTR_FRAM_ERR);
    return true;
}

#else

static uint16_t uartb_rxtaken = 0; // all bytes which were read, runs over


IRAM_ATTR char uartb_getc(void)
{
    uartb_rxtaken++;
    return (char)UARTB_SERIAL_NO.read();
}

IRAM_ATTR void uartb_getbuf(uint8_t* buf, uint16_t len)
{
    uartb_rxtaken += len;
    UARTB_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uartb_rx_flush(void)
{
    while (UARTB_SERIAL_NO.available() > 0) uartb_getc();
}


IRAM_ATTR uint16_t uartb_rx_bytesavailable(void)
{
    int available = UARTB_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uartb_rx_available(void)
{
    return (UARTB_SERIAL_NO.available() > 0) ? 1 : 0;
}


// as on the ESP32. The core's own error flag tells every pause too, so it is kept from this one
bool uartb_rx_frameerror(void)
{
    USIE(UART0) &=~ (1 << UIFR);
    if (!(USIR(UART0) & (1 << UIFR))) return false;
    USIC(UART0) = (1 << UIFR);
    return true;
}

#endif


uint16_t uartb_rx_count(void) // all bytes which came, runs over
{
#ifdef ESP32
    return uartb_rxcount;
#else
    return uartb_rxtaken + uartb_rx_bytesavailable();
#endif
}


// each millisecond from the main loop
void uartb_poll(void)
{
#ifdef ESP32
    uartb_rx_poll(); // the ESP8266 core drops by itself what finds no room
#endif
    uartb_tx_poll();
}


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
void _uartb_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#if UARTB_TXBUFSIZE > 0
    uartb_txread = uartb_txwrite;
#endif

#ifdef ESP32
    UARTB_SERIAL_NO.setTxBufferSize(0); // only the hardware's, the queue is ours
    UARTB_SERIAL_NO.setRxBufferSize(UARTB_RXBUFSIZE);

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
#if defined UARTB_USE_TX_IO || defined UARTB_USE_RX_IO // both need to be defined
    UARTB_SERIAL_NO.begin(baud, config, UARTB_USE_RX_IO, UARTB_USE_TX_IO);
#else
    UARTB_SERIAL_NO.begin(baud, config);
#endif

    UARTB_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UARTB_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UARTB_SERIAL_NO.setRxBufferSize(UARTB_RXBUFSIZE);
    UARTB_SERIAL_NO.begin(baud);
#endif
}


void uartb_setbaudrate(uint32_t baud)
{
    UARTB_SERIAL_NO.end();
    _uartb_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


// while it runs, both queues stay
void uartb_changebaudrate(uint32_t baud)
{
    UARTB_SERIAL_NO.updateBaudRate(baud);
}


void uartb_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UARTB_SERIAL_NO.end();
    _uartb_initit(baud, parity, stopbits);
}


void uartb_init_isroff(void)
{
    UARTB_SERIAL_NO.end();
    _uartb_initit(UARTB_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uartb_init(void)
{
    uartb_init_isroff();
    // isr is enabled !
}

void uartb_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uartb_has_systemboot(void)
{
#if defined UARTB_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UARTB_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UARTB_USE_TX_IO || (UARTB_USE_TX_IO == IO_P21 && UARTB_USE_RX_IO == IO_P20))
    return 1;
#elif defined UARTB_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UARTB_USE_TX_IO || (UARTB_USE_TX_IO == IO_P43 && UARTB_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UARTB_H
