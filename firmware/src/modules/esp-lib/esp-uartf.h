//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP UARTF
//********************************************************
// For ESP32:
// usefull resource
// - https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/uart.html
//********************************************************
#ifndef ESPLIB_UARTF_H
#define ESPLIB_UARTF_H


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

#ifdef UARTF_USE_SERIAL
  #define UARTF_SERIAL_NO       Serial
#elif defined UARTF_USE_SERIAL1
  #define UARTF_SERIAL_NO       Serial1
#elif defined UARTF_USE_SERIAL2
  #define UARTF_SERIAL_NO       Serial2
#else
  #error UARTF_SERIAL_NO must be defined!
#endif

#ifndef UARTF_TXBUFSIZE
  #define UARTF_TXBUFSIZE       256 // MUST be 2^N
#endif
#ifndef UARTF_RXBUFSIZE
  #define UARTF_RXBUFSIZE       256 // MUST be 2^N
#endif

#ifdef ESP32
  #if (UARTF_TXBUFSIZE > 0) && (UARTF_TXBUFSIZE < 256)
    #error UARTF_TXBUFSIZE must be 0 or >= 256
  #endif
  #if (UARTF_RXBUFSIZE > 0) && (UARTF_RXBUFSIZE < 256)
    #error UARTF_TXBUFSIZE must be 0 or >= 256
  #endif
#endif


//-------------------------------------------------------
// TX routines
//-------------------------------------------------------

IRAM_ATTR void uartf_putbuf(uint8_t* buf, uint16_t len)
{
    UARTF_SERIAL_NO.write((uint8_t*)buf, len);
}


IRAM_ATTR uint16_t uartf_tx_notfull(void)
{
    return 1; // fifo not full
}


IRAM_ATTR void uartf_tx_flush(void)
{
#ifdef ESP32
    // flush of tx buffer not available
#elif defined ESP8266
    UARTF_SERIAL_NO.flush();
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
static uint8_t uartf_rxbuf[UARTF_RXBUFSIZE];
static uint16_t uartf_rxwrite = 0;
static uint16_t uartf_rxread = 0;


void uartf_rx_poll(void)
{
    uint8_t buf[128];
    size_t len;

    do {
        len = UARTF_SERIAL_NO.read(buf, sizeof(buf)); // what is there, it does not wait
        for (size_t i = 0; i < len; i++) {
            uint16_t next = (uartf_rxwrite + 1) & (UARTF_RXBUFSIZE - 1);
            if (next == uartf_rxread) break;
            uartf_rxbuf[uartf_rxwrite] = buf[i];
            uartf_rxwrite = next;
        }
    } while (len == sizeof(buf));
}


char uartf_getc(void)
{
    if (uartf_rxread == uartf_rxwrite) return -1;
    char c = uartf_rxbuf[uartf_rxread];
    uartf_rxread = (uartf_rxread + 1) & (UARTF_RXBUFSIZE - 1);
    return c;
}


void uartf_getbuf(char* buf, uint16_t len)
{
    while (len--) *(buf++) = uartf_getc();
}


void uartf_rx_flush(void)
{
    uartf_rx_poll();
    uartf_rxread = uartf_rxwrite;
}


uint16_t uartf_rx_bytesavailable(void)
{
    uartf_rx_poll();
    return (uartf_rxwrite - uartf_rxread) & (UARTF_RXBUFSIZE - 1);
}


uint16_t uartf_rx_available(void)
{
    if (uartf_rxread == uartf_rxwrite) uartf_rx_poll();
    return (uartf_rxread != uartf_rxwrite) ? 1 : 0;
}

#else

void uartf_rx_poll(void) {} // the ESP8266 core drops what finds no room by itself


IRAM_ATTR char uartf_getc(void)
{
    return (char)UARTF_SERIAL_NO.read();
}

IRAM_ATTR void uartf_getbuf(char* buf, uint16_t len)
{
    UARTF_SERIAL_NO.readBytes(buf, len);
}


IRAM_ATTR void uartf_rx_flush(void)
{
    while (UARTF_SERIAL_NO.available() > 0) UARTF_SERIAL_NO.read();
}


IRAM_ATTR uint16_t uartf_rx_bytesavailable(void)
{
    int available = UARTF_SERIAL_NO.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR uint16_t uartf_rx_available(void)
{
    return (UARTF_SERIAL_NO.available() > 0) ? 1 : 0;
}

#endif


//-------------------------------------------------------
// INIT routines
//-------------------------------------------------------
// Note: ESP32 has a hardware fifo for tx, which is 128 bytes in size. However, MAVLink messages
// can be larger than this, and data would thus be lost when put only into the fifo. It is therefore
// crucial to set a Tx buffer size of sufficient size. setTxBufferSize() is not available for ESP82xx.

void _uartf_initit(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
#ifdef ESP32
    UARTF_SERIAL_NO.setTxBufferSize(UARTF_TXBUFSIZE);
    UARTF_SERIAL_NO.setRxBufferSize(UARTF_RXBUFSIZE);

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
#if defined UARTF_USE_TX_IO || defined UARTF_USE_RX_IO // both need to be defined
    UARTF_SERIAL_NO.begin(baud, config, UARTF_USE_RX_IO, UARTF_USE_TX_IO);
#else
    UARTF_SERIAL_NO.begin(baud, config);
#endif

    UARTF_SERIAL_NO.setRxFIFOFull(8);  // > 57600 baud sets to 120 which is too much, buffer only 128 bytes
    UARTF_SERIAL_NO.setRxTimeout(1);   // wait for 1 symbol (~11 bits) to trigger Rx ISR, default 2

#elif defined ESP8266
    UARTF_SERIAL_NO.setRxBufferSize(UARTF_RXBUFSIZE);
    UARTF_SERIAL_NO.begin(baud);
#endif
}


void uartf_setbaudrate(uint32_t baud)
{
    UARTF_SERIAL_NO.end();
    _uartf_initit(baud, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uartf_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    UARTF_SERIAL_NO.end();
    _uartf_initit(baud, parity, stopbits);
}


void uartf_init_isroff(void)
{
    UARTF_SERIAL_NO.end();
    _uartf_initit(UARTF_BAUD, XUART_PARITY_NO, UART_STOPBIT_1);
}


void uartf_init(void)
{
    uartf_init_isroff();
    // isr is enabled !
}

void uartf_rx_enableisr(FunctionalState flag)
{
    // not supported on ESP, allows in functionality without lots of ifdefs
}


//-------------------------------------------------------
// System bootloader
//-------------------------------------------------------
// The ROM bootloader listens on UART0 on its default pins. The ESP8266, C3 and S3 restart into it in software
// (BootLoaderInit()), the classic ESP32 does not.

IRAM_ATTR uint8_t uartf_has_systemboot(void)
{
#if defined UARTF_USE_SERIAL && defined ESP8266
    return 1;
#elif defined UARTF_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32C3 && \
      (!defined UARTF_USE_TX_IO || (UARTF_USE_TX_IO == IO_P21 && UARTF_USE_RX_IO == IO_P20))
    return 1;
#elif defined UARTF_USE_SERIAL && defined CONFIG_IDF_TARGET_ESP32S3 && \
      (!defined UARTF_USE_TX_IO || (UARTF_USE_TX_IO == IO_P43 && UARTF_USE_RX_IO == IO_P44))
    return 1;
#else
    return 0;
#endif
}


#endif // ESPLIB_UARTF_H
