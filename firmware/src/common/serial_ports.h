//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Serial ports
//*******************************************************
// The board's ports behind one interface, and which of them has the data and which the command line. The names of the
// drivers are the library's: B the data port, D the second one or the wireless module's, C the command line's, F debug.
//*******************************************************
#ifndef SERIAL_PORTS_H
#define SERIAL_PORTS_H
#pragma once


#include "common_types.h"
#include "event_log.h"


class tUartBPort : public tSerialBase
{
#if defined USE_SERIAL || defined USE_COM_ON_SERIAL
  public:
    void Init(void) override { uartb_init(); }
    void SetBaudRate(uint32_t baud) override { uartb_setprotocol(baud, XUART_PARITY_NO, UART_STOPBIT_1); }
    bool full(void) override { return !uartb_tx_notfull(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { uartb_putbuf(buf, len); }
    uint16_t tx_room(void) override { return uartb_tx_room(); }
    bool available(void) override { return uartb_rx_available(); }
    char getc(void) override { return uartb_getc(); }
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) override
    {
        uint16_t len = uartb_rx_bytesavailable();
        if (len > len_max) len = len_max;
        uartb_getbuf(buf, len);
        return len;
    }
    void flush(void) override { uartb_rx_flush(); uartb_tx_flush(); }
    uint16_t bytes_available(void) override { return uartb_rx_bytesavailable(); }
    bool has_systemboot(void) override { return uartb_has_systemboot(); }
#endif
};


class tUartCPort : public tSerialBase
{
#if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
  public:
    void Init(void) override { uartc_init(); }
    bool full(void) override { return !uartc_tx_notfull(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { uartc_putbuf(buf, len); }
    uint16_t tx_room(void) override { return uartc_tx_room(); }
    bool available(void) override { return uartc_rx_available(); }
    char getc(void) override { return uartc_getc(); }
#endif
};


class tUartDPort : public tSerialBase
{
#ifdef USE_SERIAL2
  public:
    bool taken; // the wireless module is being set up: what comes are its answers, and what goes out would be a command

    void Init(void) override { taken = false; uartd_init(); }
    void SetBaudRate(uint32_t baud) override { uartd_setprotocol(baud, XUART_PARITY_NO, UART_STOPBIT_1); }
    bool full(void) override { return !uartd_tx_notfull(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { if (!taken) uartd_putbuf(buf, len); }
    uint16_t tx_room(void) override { return uartd_tx_room(); }
    bool available(void) override { return !taken && uartd_rx_available(); }
    char getc(void) override { return uartd_getc(); }
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) override
    {
        uint16_t len = bytes_available();
        if (len > len_max) len = len_max;
        uartd_getbuf(buf, len);
        return len;
    }
    void flush(void) override { if (!taken) { uartd_rx_flush(); uartd_tx_flush(); } }
    uint16_t bytes_available(void) override { return (taken) ? 0 : uartd_rx_bytesavailable(); }
    bool has_systemboot(void) override { return uartd_has_systemboot(); }
#endif
};


class tUsbPort : public tSerialBase
{
#ifdef USE_USB
  public:
    void InitOnce(void) override { usb_init(); }
    bool full(void) override { return usb_tx_full(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { usb_putbuf(buf, len); }
    uint16_t tx_room(void) override { return usb_tx_room(); }
    bool available(void) override { return usb_rx_available(); }
    char getc(void) override { return usb_getc(); }
    void flush(void) override { usb_flush(); }
    uint16_t bytes_available(void) override { return usb_rx_bytesavailable(); }
#endif
};


class tDebugPort : public tSerialBase
{
#ifdef USE_DEBUG
  public:
#ifdef DEVICE_HAS_DEBUG_SWUART
    void Init(void) override { swuart_init(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { swuart_putbuf(buf, len); }
#else
    void Init(void) override { uartf_init(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { uartf_putbuf(buf, len); }
#endif
#endif
};


tUartBPort uartb_port;
tUsbPort usb_port;
tDebugPort dbg;


// each millisecond from the main loop: an ESP's ports take what came in and pass on what goes out, see
// esp-uart-template.h, an STM32's are looked after, see stm32-uart.h
static inline void serial_poll(void)
{
#if defined ESP32 || defined ESP8266
  #if defined USE_SERIAL || defined USE_COM_ON_SERIAL
    uartb_poll();
  #endif
  #if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
    uartc_poll();
  #endif
  #ifdef USE_SERIAL2
    uartd_poll();
  #endif
#else
  #if defined USE_SERIAL || defined USE_COM_ON_SERIAL
    if (uartb_poll()) event_log.Add(EVENT_SERIAL_NO_DMA);
  #endif
  #ifdef USE_SERIAL2
    if (uartd_poll()) event_log.Add(EVENT_SERIAL_NO_DMA);
  #endif
#endif
}


// a data port's queue is full: what comes in now is lost
static inline bool serial_rx_full(void)
{
#ifdef USE_SERIAL
    if (uartb_rx_bytesavailable() >= UARTB_RXBUFSIZE - 1) return true;
#endif
#ifdef USE_SERIAL2
    if (uartd_rx_bytesavailable() >= UARTD_RXBUFSIZE - 1) return true;
#endif
    return false;
}


//-------------------------------------------------------
// Ground radio
//-------------------------------------------------------
#ifdef DEVICE_IS_TRANSMITTER

#include "serial_auto.h"
#ifdef USE_SERIAL_ESCAPE
#include "serial_escape.h"
tSerialEscape serial_escape;
tSerialEscapeDataPort serial_escape_data;
tSerialEscapeComPort serial_escape_com;
#endif

tUartCPort uartc_port;
tUartDPort uartd_port;
tSerialAuto serial_auto;

#ifdef DEVICE_HAS_COM_ON_USB
#define SERIAL_COM_PORT  usb_port
#else
#define SERIAL_COM_PORT  uartc_port
#endif

#if defined USE_COM_ON_SERIAL && defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
  #error The command line has a port of its own, so the serial port must not be its too!
#endif


class tSerialPorts
{
  public:
    // Tx Ser Port has the data; the command line is on its own port, or on the serial port when the data have that one.
    // Tx Ser Port2 carries the same data and can be none
    void Init(uint8_t serial_port, uint32_t _baud, bool find_baud, uint8_t serial_port2, uint32_t baud2)
    {
#if defined USE_COM_ON_SERIAL // a button gives the serial port to the command line
        if (!ser_or_com_init()) serial_port = TX_SERIAL_PORT_COM;
#elif defined DEVICE_HAS_SERIAL_OR_COM // or its own port back
        if (!ser_or_com_init()) serial_port = TX_SERIAL_PORT_SERIAL;
#endif

        serial = &uartb_port;
        com = &SERIAL_COM_PORT;
        switch (serial_port) {
        case TX_SERIAL_PORT_SERIAL2:
        case TX_SERIAL_PORT_WIRELESS_BRIDGE:
            serial = &uartd_port;
            break;
        case TX_SERIAL_PORT_COM:
            serial = &SERIAL_COM_PORT;
            com = &uartb_port;
            break;
#ifdef USE_USB
        case TX_SERIAL_PORT_USB:
            serial = &usb_port;
            com = &uartb_port;
            break;
#endif
        }

        serial2 = nullptr;
        switch (serial_port2) {
        case TX_SERIAL_PORT2_SERIAL:
            serial2 = &uartb_port;
            break;
        case TX_SERIAL_PORT2_SERIAL2:
        case TX_SERIAL_PORT2_WIRELESS_BRIDGE:
            serial2 = &uartd_port;
            break;
        }

        baud = _baud;
        baud_auto = false;
#ifdef USE_SERIAL
        if (serial == &uartb_port) {
#ifdef TX_ELRS_RADIOMASTER_INTERNAL_AX12_ESP32
            baud = 460800; // its radio runs the port at this speed only
#else
            baud_auto = find_baud;
#endif
        }
#endif
        if (baud_auto) baud = serial_auto.Baud(); // a restart with new settings keeps the speed it found

#ifdef USE_SERIAL_ESCAPE // the serial port has the data and the command line, +++ switches
        if (serial == &uartb_port) {
            serial_escape.Init(&uartb_port);
            serial = &serial_escape_data;
            com = &serial_escape_com;
        }
#endif

        serial->SetBaudRate(baud);
        if (serial2) serial2->SetBaudRate(baud2);
        com->SetBaudRate(TX_COM_BAUDRATE);
    }

    void Tick_ms(void)
    {
#ifdef USE_SERIAL
        if (!baud_auto) return;

        uint16_t count = uartb_rx_count();
        uint16_t bytes = (count - rx_count) & (UARTB_RXBUFSIZE - 1);
        rx_count = count;
        uint32_t found = serial_auto.BaudFound();
        bool changed = serial_auto.Tick_ms(bytes, uartb_rx_frameerror());
        if (serial_auto.BaudFound() != found) event_log.Add(EVENT_SERIAL_SPEED, serial_auto.BaudFound() / 100);
        if (!changed) return;

        baud = serial_auto.Baud();
        uartb_changebaudrate(baud);
        serial->flush(); // read at another speed it is nothing
#endif
    }

#ifdef USE_COM_ON_SERIAL
    tSerialBase* ser_or_com_set_to_com(void)
    {
        serial = &SERIAL_COM_PORT;
        com = &uartb_port;
        return com;
    }
#endif

    tSerialBase* serial; // the data
    tSerialBase* com; // the command line
    tSerialBase* serial2; // the data once more, or nullptr
    uint32_t baud; // of the data

  private:
    bool baud_auto;
    uint16_t rx_count;
};

#endif
//-------------------------------------------------------
// Receiver
//-------------------------------------------------------
#ifdef DEVICE_IS_RECEIVER

#include "../rx/dronecan_port.h"

tSerialBase* serial; // the data


class tSerialPorts
{
  public:
    void Init(uint8_t serial_port, uint32_t baud)
    {
        serial = &uartb_port;
        switch (serial_port) {
#ifdef USE_DRONECAN
        case RX_SERIAL_PORT_CAN:
        case RX_SERIAL_PORT_CANFD:
            serial = &dronecan;
            break;
#ifndef USE_SERIAL
        default:
            serial = &dronecan;
#endif
#endif
#ifdef USE_USB
        case RX_SERIAL_PORT_USB:
            serial = &usb_port;
            break;
#endif
        }
        serial->SetBaudRate(baud);
    }
};

#endif


tSerialPorts Serials;


#endif // SERIAL_PORTS_H
