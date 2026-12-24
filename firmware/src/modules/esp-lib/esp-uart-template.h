//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UART$
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UART$_H
#define ESPLIB_UART$_H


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

#ifdef UART$_USE_SERIAL
  #define UART$_SERIAL_NO       Serial
#elif defined UART$_USE_SERIAL1
  #define UART$_SERIAL_NO       Serial1
#elif defined UART$_USE_SERIAL2
  #define UART$_SERIAL_NO       Serial2
#else
  #error UART$_SERIAL_NO must be defined!
#endif

#ifdef UART$_USE_SERIAL
  #define UART$_NO              0
#elif defined UART$_USE_SERIAL1
  #define UART$_NO              1
#else
  #define UART$_NO              2
#endif

#ifndef UART$_TXBUFSIZE
  #define UART$_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UART$_RXBUFSIZE
  #define UART$_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UART$_TXBUFSIZE > 0) && (UART$_TXBUFSIZE < 256)
    #error UART$_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UART$_RXBUFSIZE > 0) && (UART$_RXBUFSIZE < 256)
    #error UART$_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

#if UART$_TXBUFSIZE > 0
// What goes out waits here, and the hardware's 128 bytes are filled up from it with every write and each millisecond.
// The ESP8266 core has no queue at all: more than those 128 bytes held the main loop up, the frame after it went out
// late and was lost, one in two (measured on an ESP8285). The ESP32's driver has one, but cannot tell what still fits.
static uint8_t uart$_txbuf[UART$_TXBUFSIZE];
static uint16_t uart$_txwrite = 0;
static uint16_t uart$_txread = 0;


void uart$_tx_poll(void)
{
    while (uart$_txread != uart$_txwrite) {
        int room = UART$_SERIAL_NO.availableForWrite() - 1; // for the last one the ESP8266 core would wait
        if (room <= 0) return;
        uint16_t len = ((uart$_txwrite > uart$_txread) ? uart$_txwrite : UART$_TXBUFSIZE) - uart$_txread;
        if (len > room) len = room;
        UART$_SERIAL_NO.write(&uart$_txbuf[uart$_txread], len);
        uart$_txread = (uart$_txread + len) & (UART$_TXBUFSIZE - 1);
    }
}


uint16_t uart$_tx_room(void)
{
    return (uart$_txread - uart$_txwrite - 1) & (UART$_TXBUFSIZE - 1);
}


// what finds no room waits for it, uart$_tx_room() tells before
void uart$_putbuf(uint8_t* buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uart$_txwrite + 1) & (UART$_TXBUFSIZE - 1);
        while (next == uart$_txread) {
            if (!UART$_SERIAL_NO) return; // not started, it never empties
            uart$_tx_poll();
        }
        uart$_txbuf[uart$_txwrite] = buf[i];
        uart$_txwrite = next;
    }
    uart$_tx_poll();
}

#else

void uart$_tx_poll(void) {}


uint16_t uart$_tx_room(void)
{
    int room = UART$_SERIAL_NO.availableForWrite();
    return (room > 0) ? room : 0;
}


void uart$_putbuf(uint8_t* buf, uint16_t len)
{
    UART$_SERIAL_NO.write(buf, len);
}

#endif


uint16_t uart$_tx_notfull(void)
{
    return 1; // uart$_putbuf() waits
}


void uart$_tx_flush(void)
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
static uint8_t uart$_rxbuf[UART$_RXBUFSIZE];
static uint16_t uart$_rxwrite = 0;
static uint16_t uart$_rxread = 0;
static uint16_t uart$_rxcount = 0; // all bytes which came, runs over


void uart$_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UART$_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        uart$_rxcount += len;
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uart$_rxwrite + 1) & (UART$_RXBUFSIZE - 1);
            if (next == uart$_rxread) break;
            uart$_rxbuf[uart$_rxwrite] = buf[i];
            uart$_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uart$_getc(void)
{
    if (uart$_rxread == uart$_rxwrite) return -1;
    char c = uart$_rxbuf[uart$_rxread];
    uart$_rxread = (uart$_rxread + 1) & (UART$_RXBUFSIZE - 1);
    return c;
}


void uart$_getbuf(uint8_t* buf, uint16_t len)
{
    while (len--) *(buf++) = uart$_getc();
}


void uart$_rx_flush(void)
{
    uart$_rx_poll();
    uart$_rxread = uart$_rxwrite;
}


uint16_t uart$_rx_bytesavailable(void)
{
    uart$_rx_poll();
    return (uart$_rxwrite - uart$_rxread) & (UART$_RXBUFSIZE - 1);
}


uint16_t uart$_rx_available(void)
{
    if (uart$_rxread == uart$_rxwrite) uart$_rx_poll();
    return (uart$_rxread != uart$_rxwrite) ? 1 : 0;
}


// a byte came without its stop bit since the last call. The driver leaves this interrupt off, so its flag stays for us
bool uart$_rx_frameerror(void)
{
    uart_dev_t* hw = UART_LL_GET_HW(UART$_NO);
    if (!(uart_ll_get_intraw_mask(hw) & UART_INTR_FRAM_ERR)) return false;
    uart_ll_clr_intsts_mask(hw, UART_INTR_FRAM_ERR);
    return true;
}

#else

static uint16_t uart$_rxtaken = 0; // all bytes which were read, runs over


IRAM_ATTR char uart$_getc(void)
{
    uart$_rxtaken++;
    return (char)UART$_SERIAL_NO.read();
}

IRAM_ATTR void uart$_getbuf(uint8_t* buf, uint16_t len)
{
    uart$_rxtaken += len;
    UART$_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uart$_rx_flush(void)
{
    while (UART$_SERIAL_NO.available() > 0) uart$_getc();
}


IRAM_ATTR uint16_t uart$_rx_bytesavailable(void)
{
    int available = UART$_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uart$_rx_available(void)
{
    return (UART$_SERIAL_NO.available() > 0) ? 1 : 0;
}


// as on the ESP32. The core's own error flag tells every pause too, so it is kept from this one
bool uart$_rx_frameerror(void)
{
    USIE(UART0) &=~ (1 << UIFR);
    if (!(USIR(UART0) & (1 << UIFR))) return false;
    USIC(UART0) = (1 << UIFR);
    return true;
}

#endif


uint16_t uart$_rx_count(void) // all bytes which came, runs over
{
#ifdef ESP32
    return uart$_rxcount;
#else
    return uart$_rxtaken + uart$_rx_bytesavailable();
#endif
}


// each millisecond from the main loop
void uart$_poll(void)
{
#ifdef ESP32
    uart$_rx_poll(); // the ESP8266 core drops by itself what finds no room
#endif
    uart$_tx_poll();
}


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
void _uart$_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#if UART$_TXBUFSIZE > 0
    uart$_txread = uart$_txwrite;
#endif

#ifdef ESP32
    UART$_SERIAL_NO.setTxBufferSize(0); // only the hardware's, the queue is ours
    UART$_SERIAL_NO.setRxBufferSize(UART$_RXBUFSIZE);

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
#if defined UART$_USE_TX_IO || defined UART$_USE_RX_IO // both need to be defined
    UART$_SERIAL_NO.begin(baud, config, UART$_USE_RX_IO, UART$_USE_TX_IO);
#else
    UART$_SERIAL_NO.begin(baud, config);
#endif

    UART$_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UART$_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UART$_SERIAL_NO.setRxBufferSize(UART$_RXBUFSIZE);
    UART$_SERIAL_NO.begin(baud);
#endif
}


void uart$_setbaudrate(uint32_t baud)
{
    UART$_SERIAL_NO.end();
    _uart$_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


// while it runs, both queues stay
void uart$_changebaudrate(uint32_t baud)
{
    UART$_SERIAL_NO.updateBaudRate(baud);
}


void uart$_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UART$_SERIAL_NO.end();
    _uart$_initit(baud, parity, stopbits);
}


void uart$_init_isroff(void)
{
    UART$_SERIAL_NO.end();
    _uart$_initit(UART$_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uart$_init(void)
{
    uart$_init_isroff();
    // isr is enabled !
}

void uart$_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uart$_has_systemboot(void)
{
#if defined UART$_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UART$_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UART$_USE_TX_IO || (UART$_USE_TX_IO == IO_P21 && UART$_USE_RX_IO == IO_P20))
    return 1;
#elif defined UART$_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UART$_USE_TX_IO || (UART$_USE_TX_IO == IO_P43 && UART$_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UART$_H
