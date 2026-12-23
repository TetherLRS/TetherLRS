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

IRAM_ATTR void uartd_putbuf(uint8_t* buf, uint16_t len)
{
    UARTD_SERIAL_NO.write((uint8_t*)buf, len);
}


IRAM_ATTR uint16_t uartd_tx_notfull(void)
{
    return 1; // fifo not full
}


IRAM_ATTR void uartd_tx_flush(void)
{
#ifdef ESP32
    // flush of tx buffer not available
#elif defined ESP8266
    UARTD_SERIAL_NO.flush();
#endif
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


void uartd_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UARTD_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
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


void uartd_getbuf(char* buf, uint16_t len)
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

#else

void uartd_rx_poll(void) {} // the ESP8266 core drops what finds no room by itself


IRAM_ATTR char uartd_getc(void)
{
    return (char)UARTD_SERIAL_NO.read();
}

IRAM_ATTR void uartd_getbuf(char* buf, uint16_t len)
{
    UARTD_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uartd_rx_flush(void)
{
    while (UARTD_SERIAL_NO.available() > 0) UARTD_SERIAL_NO.read();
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

#endif


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
// Note: ESP32 has a hardware fifo for tx, which is 128 bytes in size. However, MAVLink messages
// can be larger than this, and data would thus be lost when put only into the fifo. It is therefore
// crucial to set a Tx buffer size of sufficient size. setTxBufferSize() is not available for ESP82xx.

void _uartd_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#ifdef ESP32
    UARTD_SERIAL_NO.setTxBufferSize(UARTD_TXBUFSIZE);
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
