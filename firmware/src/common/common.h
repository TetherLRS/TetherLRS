//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// common
//*******************************************************
#ifndef COMMON_H
#define COMMON_H
#pragma once


#include "common_conf.h"
#include "sx-drivers/sx12xx_driver.h"
#include "fhss.h"
#include "frames.h"
#include "frame_types.h"
#include "link_types.h"
#include "link_stats.h"
#include "bind.h"
#include "fail.h"
#include "event_log.h"
#include "buzzer.h"
#include "fan.h"
#include "leds.h"
#include "rf_power.h"
#include "setup_types.h"


//-------------------------------------------------------
// Serial Classes
//-------------------------------------------------------

// tx: serial
// rx: serial
class tUartBPort : public tSerialBase
{
#if defined USE_SERIAL || defined USE_COM_ON_SERIAL
  public:
    void Init(void) override { uartb_init(); }
    void SetBaudRate(uint32_t baud) override { uartb_setprotocol(baud, XUART_PARITY_NO, UART_STOPBIT_1); }
    bool full(void) override { return !uartb_tx_notfull(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { uartb_putbuf(buf, len); }
#ifdef ESPLIB_UARTB_H
    uint16_t tx_room(void) override { return uartb_tx_room(); }
#else
    uint16_t tx_room(void) override { return (uartb_txreadpos - uartb_txwritepos - 1) & UARTB_TXBUFSIZEMASK; }
#endif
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

#ifdef DEVICE_IS_TRANSMITTER // for serial_auto
#ifdef ESPLIB_UARTB_H
    uint16_t rx_count(void) { return uartb_rx_count(); }
    bool rx_frameerror(void) { return uartb_rx_frameerror(); }
    void change_baudrate(uint32_t baud) { uartb_changebaudrate(baud); }
#else
    uint16_t rx_count(void) { return uartb_rxwritepos; }
    bool rx_frameerror(void)
    {
        static uint16_t last = 0;
        uint16_t cnt = uartb_errorcnt_rxframe;
        bool bad = (cnt != last);
        last = cnt;
        return bad;
    }
    void change_baudrate(uint32_t baud) { SetBaudRate(baud); }
#endif
#endif
#endif
};


// tx: com
class tUartCPort : public tSerialBase
{
#if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
  public:
    void Init(void) override { uartc_init(); }
    bool full(void) override { return !uartc_tx_notfull(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { uartc_putbuf(buf, len); }
#ifdef ESPLIB_UARTC_H
    uint16_t tx_room(void) override { return uartc_tx_room(); }
#else
    uint16_t tx_room(void) override { return (uartc_txreadpos - uartc_txwritepos - 1) & UARTC_TXBUFSIZEMASK; }
#endif
    bool available(void) override { return uartc_rx_available(); }
    char getc(void) override { return uartc_getc(); }
#endif
};


// tx: com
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


// tx: serial2 or wireless bridge
class tUartDPort : public tSerialBase
{
#ifdef USE_SERIAL2 // DEVICE_HAS_SERIAL2 || USE_WIRELESS_BRIDGE
  public:
    void Init(void) override { uartd_init(); }
    void SetBaudRate(uint32_t baud) override { uartd_setprotocol(baud, XUART_PARITY_NO, UART_STOPBIT_1); }
    bool full(void) override { return !uartd_tx_notfull(); }
    void putbuf(uint8_t* const buf, uint16_t len) override { uartd_putbuf(buf, len); }
#ifdef ESPLIB_UARTD_H
    uint16_t tx_room(void) override { return uartd_tx_room(); }
#else
    uint16_t tx_room(void) override { return (uartd_txreadpos - uartd_txwritepos - 1) & UARTD_TXBUFSIZEMASK; }
#endif
    bool available(void) override { return uartd_rx_available(); }
    char getc(void) override { return uartd_getc(); }
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) override
    {
        uint16_t len = uartd_rx_bytesavailable();
        if (len > len_max) len = len_max;
        uartd_getbuf(buf, len);
        return len;
    }
    void flush(void) override { uartd_rx_flush(); uartd_tx_flush(); }
    uint16_t bytes_available(void) override { return uartd_rx_bytesavailable(); }
    bool has_systemboot(void) override { return uartd_has_systemboot(); }
#endif
};


// each millisecond from the main loop: an ESP's ports take what came in and pass on what goes out, see esp-uart-template.h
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


// is always uartf (or swuart)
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


// rx: dronecan // TODO: make tRxDroneCan a child of tSerialBase
#if defined USE_DRONECAN && defined DEVICE_IS_RECEIVER
#include "../rx/dronecan_interface_rx_types.h"
extern tRxDroneCan dronecan;
#endif

class tDroneCANPort : public tSerialBase
{
#ifdef USE_DRONECAN
  public:
    // no Init()
    void putbuf(uint8_t* buf, uint16_t len) override { dronecan.putbuf(buf, len); }
    bool available(void) override { return dronecan.available(); }
    char getc(void) override { return dronecan.getc(); }
    void flush(void) override { dronecan.flush(); }
    uint16_t bytes_available(void) override { return dronecan.bytes_available(); }
#endif
};


//-------------------------------------------------------
// SerialPorts Class
//-------------------------------------------------------

#ifdef DEVICE_IS_TRANSMITTER
tUartBPort uartb_port;
tUartCPort uartc_port;
tUartDPort uartd_port;
tUsbPort usb_port;

#include "serial_auto.h"
tSerialAuto serial_auto;

#ifdef USE_SERIAL_ESCAPE
#include "serial_escape.h"
tSerialEscape serial_escape;
tSerialEscapeDataPort serial_escape_data;
tSerialEscapeComPort serial_escape_com;
#endif

typedef struct
{
    tSerialBase* serial; // assigned according to TxSerPort
    tSerialBase* com; // assigned according to TxSerPort
    tSerialBase* serial2; // can be nullptr!
    tSerialBase* uartb; // serial port
    tSerialBase* uartd; // serial2 or wireless bridge port
    tSerialBase* uartc; // com port
    tSerialBase* usb; // com port if on USB

    void Init(uint8_t serial_port, uint32_t _baud, bool find_baud, uint8_t serial_port2, uint32_t baud2);
    void Tick_ms(void);

    tSerialBase* com_port(void);

    uint32_t baud; // of serial
    bool baud_auto;
    uint16_t rx_count_last;

#ifdef USE_COM_ON_SERIAL
    tSerialBase* ser_or_com_set_to_com(void);
#endif
} tSerialPorts;


tSerialBase* tSerialPorts::com_port(void) // uartc or usb
{
#ifdef DEVICE_HAS_COM_ON_USB
    return &usb_port;
#else
    return &uartc_port;
#endif
}


#ifdef USE_COM_ON_SERIAL
// device does not have an extra com port, but allows us to use the serial port as com by e.g. a button thing
// is determined at startup
// note: in that case, UARTC is not used and tUartCPort is a dummy port
// let's check that
#if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
  #error UARTC is not a dummy port!
#endif

tSerialBase* tSerialPorts::ser_or_com_set_to_com(void)
{
    serial = com_port();
    com = &uartb_port;
    return com;
}
#endif

// 2\1      | SERIAL          | WBRIDGE/SERIAL2 | COM
// -----------------------------------------------------------------
// NONE     | serial = uartb  | serial = uartd  | serial = uartc/usb
//          | com = uartc/usb | com = uartc/usb | com = uartb
//          | serial2 = null  | serial2 = null  | serial2 = null
// -----------------------------------------------------------------
// SERIAL   | should not      | serial = uartd  | should not
//          | happen          | com = uartc/usb | happen
//          |                 | serial2 = uartb |
// -----------------------------------------------------------------
// WBRIDGE/ | serial = uartb  | should not      | serial = uartc/usb
// SERIAL2  | com = uartc/usb | happen          | com = uartb
//          | serial2 = uartd |                 | serial2 = uartd
// -----------------------------------------------------------------

void tSerialPorts::Init(uint8_t serial_port, uint32_t _baud, bool find_baud, uint8_t serial_port2, uint32_t baud2)
{
#if defined USE_COM_ON_SERIAL // button forces com onto uartB serial pins (no separate com port)
    if (!ser_or_com_init()) { serial_port = TX_SERIAL_PORT_COM; } // force swap
#elif defined DEVICE_HAS_SERIAL_OR_COM // button forces com onto uartC or usb
    if (!ser_or_com_init()) { serial_port = 0; } // force default, note: gets serial wrong if it should be uartd
#endif

    switch (serial_port) {
    case TX_SERIAL_PORT_SERIAL2:
    case TX_SERIAL_PORT_WIRELESS_BRIDGE:
        serial = &uartd_port;
        com = com_port();
        break;
    case TX_SERIAL_PORT_COM:
        serial = com_port();
        com = &uartb_port;
        break;
#ifdef USE_USB
    case TX_SERIAL_PORT_USB: // the data on the native USB, the CLI on the serial pins
        serial = &usb_port;
        com = &uartb_port;
        break;
#endif
    default:
        serial = &uartb_port;
        com = com_port();
    }

#if defined USE_SERIAL && !defined TX_ELRS_RADIOMASTER_INTERNAL_AX12_ESP32
    baud_auto = (find_baud && serial == &uartb_port);
#else
    baud_auto = false;
#endif

#ifdef USE_SERIAL_ESCAPE // the uartb pins carry serial and com, switched with +++
    if (serial == &uartb_port) {
        serial_escape.Init(&uartb_port);
        serial = &serial_escape_data;
        com = &serial_escape_com;
    }
#endif

    switch (serial_port2) {
    case TX_SERIAL_PORT2_SERIAL:
        serial2 = &uartb_port;
        break;
    case TX_SERIAL_PORT2_SERIAL2:
    case TX_SERIAL_PORT2_WIRELESS_BRIDGE:
        serial2 = &uartd_port;
        break;
    default:
        serial2 = nullptr;
    }

    uartb = &uartb_port;
    uartc = &uartc_port;
    uartd = &uartd_port;
    usb = &usb_port;

    baud = (baud_auto) ? serial_auto.Baud() : _baud; // a restart with new settings keeps the speed it found
#ifdef TX_ELRS_RADIOMASTER_INTERNAL_AX12_ESP32
    if (serial == &uartb_port) baud = 460800; // its radio runs the port at this speed only
#endif
    serial->SetBaudRate(baud);
    if (serial2) { serial2->SetBaudRate(baud2); }
    // ensure com has correct baud rate
    com->SetBaudRate(TX_COM_BAUDRATE);
}


void tSerialPorts::Tick_ms(void)
{
#ifdef USE_SERIAL
    if (!baud_auto) return;

    uint16_t cnt = uartb_port.rx_count();
    uint16_t bytes = (cnt - rx_count_last) & (UARTB_RXBUFSIZE - 1);
    rx_count_last = cnt;
    uint32_t found = serial_auto.BaudFound();
    bool changed = serial_auto.Tick_ms(bytes, uartb_port.rx_frameerror());
    if (serial_auto.BaudFound() != found) event_log.Add(EVENT_SERIAL_SPEED, serial_auto.BaudFound() / 100);
    if (!changed) return;

    baud = serial_auto.Baud();
    uartb_port.change_baudrate(baud);
    serial->flush(); // read at another speed it is nothing
#endif
}

#endif // DEVICE_IS_TRANSMITTER
#ifdef DEVICE_IS_RECEIVER
tUartBPort uartb_port;
tDroneCANPort dronecan_port;
tUsbPort usb_port;
// in contrast to the tx code, in the rx code we directly use the pointer to serial
// works here since we only have one serial, and makes the higher level code simpler
tSerialBase* serial; // assigned according to RxSerPort

typedef struct
{
    void Init(uint8_t serial_port, uint32_t baud);
} tSerialPorts;


void tSerialPorts::Init(uint8_t serial_port, uint32_t baud)
{
#if defined USE_DRONECAN && !defined USE_SERIAL
    serial = &dronecan_port;
#else // USE_SERIAL or DEVICE_HAS_NO_SERIAL, uartb_port is always defined
    serial = &uartb_port;
#endif
#ifdef USE_DRONECAN
    if (serial_port == RX_SERIAL_PORT_CAN || serial_port == RX_SERIAL_PORT_CANFD) serial = &dronecan_port;
#endif
#ifdef USE_USB
    if (serial_port == RX_SERIAL_PORT_USB) serial = &usb_port;
#endif

    serial->SetBaudRate(baud);
}
#endif // DEVICE_IS_RECEIVER


//-------------------------------------------------------
// Common Variables
//-------------------------------------------------------

tSerialPorts Serials;
tDebugPort dbg;

tFrame outFrame[LINK_LANE_NUM]; // what goes out, one on both radios or a lane out of each
tFrame inFrame[LINK_LANE_NUM]; // what the radios brought

tRadio1 sx;
tRadio2 sx2;

tStats stats;
tFhss fhss;
tBindBase bind;

#ifdef DEVICE_IS_TRANSMITTER
tBuzzer buzzer;
#endif
tFan fan;
tLEDs leds;
tRfPower rfpower;


//-------------------------------------------------------
//-- the radios
//-------------------------------------------------------

#include "radios.h"


//-------------------------------------------------------
//-- check some sizes
//-------------------------------------------------------

STATIC_ASSERT(sizeof(tTxFrameStatus) == FRAME_STATUS_LEN, "tTxFrameStatus len missmatch")
STATIC_ASSERT(sizeof(tRxFrameStatus) == FRAME_STATUS_LEN, "tRxFrameStatus len missmatch")
STATIC_ASSERT(sizeof(tFrameStatus) == FRAME_STATUS_LEN, "tFrameStatus len missmatch")
STATIC_ASSERT(sizeof(tFrame) == FRAME_LEN_MAX + 2, "tFrame len missmatch")
STATIC_ASSERT(FRAME_HALF_LEN_MAX <= FRAME_LEN_MAX || FRAME_LEN_MAX == FRAME_TX_RX_LEN, "the fastest mode's frame does not fit")

STATIC_ASSERT(sizeof(tTxBindFrame) == FRAME_TX_RX_LEN, "tTxBindFrame len missmatch")
STATIC_ASSERT(sizeof(tRxBindFrame) == FRAME_TX_RX_LEN, "tRxBindFrame len missmatch")

STATIC_ASSERT(sizeof(tTxCmdFrameRxParams) <= FRAME_CMD_PAYLOAD_LEN, "tTxCmdFrameRxParams len missmatch")
STATIC_ASSERT(sizeof(tRxCmdFrameRxSetupData) == FRAME_CMD_PAYLOAD_LEN, "tRxCmdFrameRxSetupData len missmatch")

STATIC_ASSERT(sizeof(tRxCmdFrameRxLog) <= FRAME_CMD_PAYLOAD_LEN, "tRxCmdFrameRxLog len missmatch")

STATIC_ASSERT(sizeof(tRxSetup) == 16, "tRxSetup len missmatch")
STATIC_ASSERT(sizeof(tTxSetup) == 16, "tTxSetup len missmatch")
STATIC_ASSERT(sizeof(tCommonSetup) == 28, "tCommonSetup len missmatch")
STATIC_ASSERT(RX_SLOT_NUM <= CRYPTO_SLOT_NUM, "more receiver slots than crypto keys")
STATIC_ASSERT(RX_SLOT_NUM <= 4, "the link header has two bits for the slot")
STATIC_ASSERT(FRAME_HEADER_LEN + 1 + 3 + 1 + CRYPTO_MAC_MAX_LEN + FRAME_CMD_PAYLOAD_LEN + FRAME_CRC_LEN <= FRAME_TX_RX_LEN, "a command has to fit half a cycle")
STATIC_ASSERT(sizeof(tSetup) == 22+18+16+(16+28+CRYPTO_BIND_KEY_LEN)*SETUP_CONFIG_NUM+32+8, "tSetup len missmatch")
STATIC_ASSERT(sizeof(((tTxBindFrame*)0)->key) == BIND_KEY_FIELD_LEN && sizeof(((tRxBindFrame*)0)->key) == BIND_KEY_FIELD_LEN, "bind key len missmatch")

STATIC_ASSERT(RFPOWER_LIST_NUM <= sizeof(((tRxCmdFrameRxSetupData *)0)->Power_list)/sizeof(int16_t), "too many power options")

#endif // COMMON_H
