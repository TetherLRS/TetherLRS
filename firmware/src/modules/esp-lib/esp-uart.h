//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UART
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UART_H
#define ESPLIB_UART_H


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

#ifdef UART_USE_SERIAL
  #define UART_SERIAL_NO       Serial
#elif defined UART_USE_SERIAL1
  #define UART_SERIAL_NO       Serial1
#elif defined UART_USE_SERIAL2
  #define UART_SERIAL_NO       Serial2
#else
  #error UART_SERIAL_NO must be defined!
#endif

#ifdef UART_USE_SERIAL
  #define UART_NO              0
#elif defined UART_USE_SERIAL1
  #define UART_NO              1
#else
  #define UART_NO              2
#endif

#ifndef UART_TXBUFSIZE
  #define UART_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UART_RXBUFSIZE
  #define UART_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UART_TXBUFSIZE > 0) && (UART_TXBUFSIZE < 256)
    #error UART_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UART_RXBUFSIZE > 0) && (UART_RXBUFSIZE < 256)
    #error UART_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

#if UART_TXBUFSIZE > 0
// What goes out waits here, and the hardware's 128 bytes are filled up from it with every write and each millisecond.
// The ESP8266 core has no queue at all: more than those 128 bytes held the main loop up, the frame after it went out
// late and was lost, one in two (measured on an ESP8285). The ESP32's driver has one, but cannot tell what still fits.
static uint8_t uart_txbuf[UART_TXBUFSIZE];
static uint16_t uart_txwrite = 0;
static uint16_t uart_txread = 0;


void uart_tx_poll(void)
{
    while (uart_txread != uart_txwrite) {
        int room = UART_SERIAL_NO.availableForWrite() - 1; // for the last one the ESP8266 core would wait
        if (room <= 0) return;
        uint16_t len = ((uart_txwrite > uart_txread) ? uart_txwrite : UART_TXBUFSIZE) - uart_txread;
        if (len > room) len = room;
        UART_SERIAL_NO.write(&uart_txbuf[uart_txread], len);
        uart_txread = (uart_txread + len) & (UART_TXBUFSIZE - 1);
    }
}


uint16_t uart_tx_room(void)
{
    return (uart_txread - uart_txwrite - 1) & (UART_TXBUFSIZE - 1);
}


// what finds no room waits for it, uart_tx_room() tells before
void uart_putbuf(uint8_t* buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uart_txwrite + 1) & (UART_TXBUFSIZE - 1);
        while (next == uart_txread) {
            if (!UART_SERIAL_NO) return; // not started, it never empties
            uart_tx_poll();
        }
        uart_txbuf[uart_txwrite] = buf[i];
        uart_txwrite = next;
    }
    uart_tx_poll();
}

#else

void uart_tx_poll(void) {}


uint16_t uart_tx_room(void)
{
    int room = UART_SERIAL_NO.availableForWrite();
    return (room > 0) ? room : 0;
}


void uart_putbuf(uint8_t* buf, uint16_t len)
{
    UART_SERIAL_NO.write(buf, len);
}

#endif


uint16_t uart_tx_notfull(void)
{
    return 1; // uart_putbuf() waits
}


void uart_tx_flush(void)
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
static uint8_t uart_rxbuf[UART_RXBUFSIZE];
static uint16_t uart_rxwrite = 0;
static uint16_t uart_rxread = 0;
static uint16_t uart_rxcount = 0; // all bytes which came, runs over


void uart_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UART_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        uart_rxcount += len;
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uart_rxwrite + 1) & (UART_RXBUFSIZE - 1);
            if (next == uart_rxread) break;
            uart_rxbuf[uart_rxwrite] = buf[i];
            uart_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uart_getc(void)
{
    if (uart_rxread == uart_rxwrite) return -1;
    char c = uart_rxbuf[uart_rxread];
    uart_rxread = (uart_rxread + 1) & (UART_RXBUFSIZE - 1);
    return c;
}


void uart_getbuf(uint8_t* buf, uint16_t len)
{
    while (len--) *(buf++) = uart_getc();
}


void uart_rx_flush(void)
{
    uart_rx_poll();
    uart_rxread = uart_rxwrite;
}


uint16_t uart_rx_bytesavailable(void)
{
    uart_rx_poll();
    return (uart_rxwrite - uart_rxread) & (UART_RXBUFSIZE - 1);
}


uint16_t uart_rx_available(void)
{
    if (uart_rxread == uart_rxwrite) uart_rx_poll();
    return (uart_rxread != uart_rxwrite) ? 1 : 0;
}


// a byte came without its stop bit since the last call. The driver leaves this interrupt off, so its flag stays for us
bool uart_rx_frameerror(void)
{
    uart_dev_t* hw = UART_LL_GET_HW(UART_NO);
    if (!(uart_ll_get_intraw_mask(hw) & UART_INTR_FRAM_ERR)) return false;
    uart_ll_clr_intsts_mask(hw, UART_INTR_FRAM_ERR);
    return true;
}

#else

static uint16_t uart_rxtaken = 0; // all bytes which were read, runs over


IRAM_ATTR char uart_getc(void)
{
    uart_rxtaken++;
    return (char)UART_SERIAL_NO.read();
}

IRAM_ATTR void uart_getbuf(uint8_t* buf, uint16_t len)
{
    uart_rxtaken += len;
    UART_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uart_rx_flush(void)
{
    while (UART_SERIAL_NO.available() > 0) uart_getc();
}


IRAM_ATTR uint16_t uart_rx_bytesavailable(void)
{
    int available = UART_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uart_rx_available(void)
{
    return (UART_SERIAL_NO.available() > 0) ? 1 : 0;
}


// as on the ESP32. The core's own error flag tells every pause too, so it is kept from this one
bool uart_rx_frameerror(void)
{
    USIE(UART0) &=~ (1 << UIFR);
    if (!(USIR(UART0) & (1 << UIFR))) return false;
    USIC(UART0) = (1 << UIFR);
    return true;
}

#endif


uint16_t uart_rx_count(void) // all bytes which came, runs over
{
#ifdef ESP32
    return uart_rxcount;
#else
    return uart_rxtaken + uart_rx_bytesavailable();
#endif
}


// each millisecond from the main loop
void uart_poll(void)
{
#ifdef ESP32
    uart_rx_poll(); // the ESP8266 core drops by itself what finds no room
#endif
    uart_tx_poll();
}


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
void _uart_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#if UART_TXBUFSIZE > 0
    uart_txread = uart_txwrite;
#endif

#ifdef ESP32
    UART_SERIAL_NO.setTxBufferSize(0); // only the hardware's, the queue is ours
    UART_SERIAL_NO.setRxBufferSize(UART_RXBUFSIZE);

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
#if defined UART_USE_TX_IO || defined UART_USE_RX_IO // both need to be defined
    UART_SERIAL_NO.begin(baud, config, UART_USE_RX_IO, UART_USE_TX_IO);
#else
    UART_SERIAL_NO.begin(baud, config);
#endif

    UART_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UART_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UART_SERIAL_NO.setRxBufferSize(UART_RXBUFSIZE);
    UART_SERIAL_NO.begin(baud);
#endif
}


void uart_setbaudrate(uint32_t baud)
{
    UART_SERIAL_NO.end();
    _uart_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


// while it runs, both queues stay
void uart_changebaudrate(uint32_t baud)
{
    UART_SERIAL_NO.updateBaudRate(baud);
}


void uart_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UART_SERIAL_NO.end();
    _uart_initit(baud, parity, stopbits);
}


void uart_init_isroff(void)
{
    UART_SERIAL_NO.end();
    _uart_initit(UART_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uart_init(void)
{
    uart_init_isroff();
    // isr is enabled !
}

void uart_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uart_has_systemboot(void)
{
#if defined UART_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UART_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UART_USE_TX_IO || (UART_USE_TX_IO == IO_P21 && UART_USE_RX_IO == IO_P20))
    return 1;
#elif defined UART_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UART_USE_TX_IO || (UART_USE_TX_IO == IO_P43 && UART_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UART_H
