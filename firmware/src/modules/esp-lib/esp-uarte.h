//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UARTE
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UARTE_H
#define ESPLIB_UARTE_H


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

#ifdef UARTE_USE_SERIAL
  #define UARTE_SERIAL_NO       Serial
#elif defined UARTE_USE_SERIAL1
  #define UARTE_SERIAL_NO       Serial1
#elif defined UARTE_USE_SERIAL2
  #define UARTE_SERIAL_NO       Serial2
#else
  #error UARTE_SERIAL_NO must be defined!
#endif

#ifdef UARTE_USE_SERIAL
  #define UARTE_NO              0
#elif defined UARTE_USE_SERIAL1
  #define UARTE_NO              1
#else
  #define UARTE_NO              2
#endif

#ifndef UARTE_TXBUFSIZE
  #define UARTE_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UARTE_RXBUFSIZE
  #define UARTE_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UARTE_TXBUFSIZE > 0) && (UARTE_TXBUFSIZE < 256)
    #error UARTE_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UARTE_RXBUFSIZE > 0) && (UARTE_RXBUFSIZE < 256)
    #error UARTE_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

#if UARTE_TXBUFSIZE > 0
// What goes out waits here, and the hardware's 128 bytes are filled up from it with every write and each millisecond.
// The ESP8266 core has no queue at all: more than those 128 bytes held the main loop up, the frame after it went out
// late and was lost, one in two (measured on an ESP8285). The ESP32's driver has one, but cannot tell what still fits.
static uint8_t uarte_txbuf[UARTE_TXBUFSIZE];
static uint16_t uarte_txwrite = 0;
static uint16_t uarte_txread = 0;


void uarte_tx_poll(void)
{
    while (uarte_txread != uarte_txwrite) {
        int room = UARTE_SERIAL_NO.availableForWrite() - 1; // for the last one the ESP8266 core would wait
        if (room <= 0) return;
        uint16_t len = ((uarte_txwrite > uarte_txread) ? uarte_txwrite : UARTE_TXBUFSIZE) - uarte_txread;
        if (len > room) len = room;
        UARTE_SERIAL_NO.write(&uarte_txbuf[uarte_txread], len);
        uarte_txread = (uarte_txread + len) & (UARTE_TXBUFSIZE - 1);
    }
}


uint16_t uarte_tx_room(void)
{
    return (uarte_txread - uarte_txwrite - 1) & (UARTE_TXBUFSIZE - 1);
}


// what finds no room waits for it, uarte_tx_room() tells before
void uarte_putbuf(uint8_t* buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uarte_txwrite + 1) & (UARTE_TXBUFSIZE - 1);
        while (next == uarte_txread) {
            if (!UARTE_SERIAL_NO) return; // not started, it never empties
            uarte_tx_poll();
        }
        uarte_txbuf[uarte_txwrite] = buf[i];
        uarte_txwrite = next;
    }
    uarte_tx_poll();
}

#else

void uarte_tx_poll(void) {}


uint16_t uarte_tx_room(void)
{
    int room = UARTE_SERIAL_NO.availableForWrite();
    return (room > 0) ? room : 0;
}


void uarte_putbuf(uint8_t* buf, uint16_t len)
{
    UARTE_SERIAL_NO.write(buf, len);
}

#endif


uint16_t uarte_tx_notfull(void)
{
    return 1; // uarte_putbuf() waits
}


void uarte_tx_flush(void)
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
static uint8_t uarte_rxbuf[UARTE_RXBUFSIZE];
static uint16_t uarte_rxwrite = 0;
static uint16_t uarte_rxread = 0;
static uint16_t uarte_rxcount = 0; // all bytes which came, runs over


void uarte_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UARTE_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        uarte_rxcount += len;
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uarte_rxwrite + 1) & (UARTE_RXBUFSIZE - 1);
            if (next == uarte_rxread) break;
            uarte_rxbuf[uarte_rxwrite] = buf[i];
            uarte_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uarte_getc(void)
{
    if (uarte_rxread == uarte_rxwrite) return -1;
    char c = uarte_rxbuf[uarte_rxread];
    uarte_rxread = (uarte_rxread + 1) & (UARTE_RXBUFSIZE - 1);
    return c;
}


void uarte_getbuf(uint8_t* buf, uint16_t len)
{
    while (len--) *(buf++) = uarte_getc();
}


void uarte_rx_flush(void)
{
    uarte_rx_poll();
    uarte_rxread = uarte_rxwrite;
}


uint16_t uarte_rx_bytesavailable(void)
{
    uarte_rx_poll();
    return (uarte_rxwrite - uarte_rxread) & (UARTE_RXBUFSIZE - 1);
}


uint16_t uarte_rx_available(void)
{
    if (uarte_rxread == uarte_rxwrite) uarte_rx_poll();
    return (uarte_rxread != uarte_rxwrite) ? 1 : 0;
}


// a byte came without its stop bit since the last call. The driver leaves this interrupt off, so its flag stays for us
bool uarte_rx_frameerror(void)
{
    uart_dev_t* hw = UART_LL_GET_HW(UARTE_NO);
    if (!(uart_ll_get_intraw_mask(hw) & UART_INTR_FRAM_ERR)) return false;
    uart_ll_clr_intsts_mask(hw, UART_INTR_FRAM_ERR);
    return true;
}

#else

static uint16_t uarte_rxtaken = 0; // all bytes which were read, runs over


IRAM_ATTR char uarte_getc(void)
{
    uarte_rxtaken++;
    return (char)UARTE_SERIAL_NO.read();
}

IRAM_ATTR void uarte_getbuf(uint8_t* buf, uint16_t len)
{
    uarte_rxtaken += len;
    UARTE_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uarte_rx_flush(void)
{
    while (UARTE_SERIAL_NO.available() > 0) uarte_getc();
}


IRAM_ATTR uint16_t uarte_rx_bytesavailable(void)
{
    int available = UARTE_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uarte_rx_available(void)
{
    return (UARTE_SERIAL_NO.available() > 0) ? 1 : 0;
}


// as on the ESP32. The core's own error flag tells every pause too, so it is kept from this one
bool uarte_rx_frameerror(void)
{
    USIE(UART0) &=~ (1 << UIFR);
    if (!(USIR(UART0) & (1 << UIFR))) return false;
    USIC(UART0) = (1 << UIFR);
    return true;
}

#endif


uint16_t uarte_rx_count(void) // all bytes which came, runs over
{
#ifdef ESP32
    return uarte_rxcount;
#else
    return uarte_rxtaken + uarte_rx_bytesavailable();
#endif
}


// each millisecond from the main loop
void uarte_poll(void)
{
#ifdef ESP32
    uarte_rx_poll(); // the ESP8266 core drops by itself what finds no room
#endif
    uarte_tx_poll();
}


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
void _uarte_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#if UARTE_TXBUFSIZE > 0
    uarte_txread = uarte_txwrite;
#endif

#ifdef ESP32
    UARTE_SERIAL_NO.setTxBufferSize(0); // only the hardware's, the queue is ours
    UARTE_SERIAL_NO.setRxBufferSize(UARTE_RXBUFSIZE);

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
#if defined UARTE_USE_TX_IO || defined UARTE_USE_RX_IO // both need to be defined
    UARTE_SERIAL_NO.begin(baud, config, UARTE_USE_RX_IO, UARTE_USE_TX_IO);
#else
    UARTE_SERIAL_NO.begin(baud, config);
#endif

    UARTE_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UARTE_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UARTE_SERIAL_NO.setRxBufferSize(UARTE_RXBUFSIZE);
    UARTE_SERIAL_NO.begin(baud);
#endif
}


void uarte_setbaudrate(uint32_t baud)
{
    UARTE_SERIAL_NO.end();
    _uarte_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


// while it runs, both queues stay
void uarte_changebaudrate(uint32_t baud)
{
    UARTE_SERIAL_NO.updateBaudRate(baud);
}


void uarte_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UARTE_SERIAL_NO.end();
    _uarte_initit(baud, parity, stopbits);
}


void uarte_init_isroff(void)
{
    UARTE_SERIAL_NO.end();
    _uarte_initit(UARTE_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uarte_init(void)
{
    uarte_init_isroff();
    // isr is enabled !
}

void uarte_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uarte_has_systemboot(void)
{
#if defined UARTE_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UARTE_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UARTE_USE_TX_IO || (UARTE_USE_TX_IO == IO_P21 && UARTE_USE_RX_IO == IO_P20))
    return 1;
#elif defined UARTE_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UARTE_USE_TX_IO || (UARTE_USE_TX_IO == IO_P43 && UARTE_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UARTE_H
