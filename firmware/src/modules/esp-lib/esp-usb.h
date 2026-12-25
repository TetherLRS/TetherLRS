//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// ESP32-C3 and S3 native USB CDC as a port (HWCDC, built with ARDUINO_USB_MODE=1 and no CDC on boot)
//*******************************************************
#ifndef ESPLIB_USB_H
#define ESPLIB_USB_H


#define USB_RXBUFSIZE  2048
#define USB_TXBUFSIZE  1024


void usb_init(void)
{
    USBSerial.setRxBufferSize(USB_RXBUFSIZE); // the core's 256 bytes are full within a millisecond, and drop the rest
    USBSerial.setTxBufferSize(USB_TXBUFSIZE);
    USBSerial.setTxTimeoutMs(0); // no host, or one not reading: the bytes are dropped, the link never waits
    USBSerial.begin();
}


// with a host that does not read the core's write() waits for ever once the queue is full, whatever the timeout; with
// none it has to be called, it drops the oldest bytes and finds the host when there is one
uint16_t usb_tx_room(void)
{
    return (USBSerial) ? USBSerial.availableForWrite() : UINT16_MAX;
}


void usb_putbuf(uint8_t* const buf, uint16_t len)
{
    uint16_t room = usb_tx_room();
    if (len > room) len = room;
    if (len) USBSerial.write(buf, len);
}


IRAM_ATTR uint8_t usb_tx_full(void)
{
    return (usb_tx_room() == 0) ? 1 : 0;
}


IRAM_ATTR uint8_t usb_rx_available(void)
{
    return (USBSerial.available() > 0) ? 1 : 0;
}


IRAM_ATTR uint16_t usb_rx_bytesavailable(void)
{
    int available = USBSerial.available();
    return (available > 0) ? available : 0;
}


IRAM_ATTR char usb_getc(void)
{
    return (char)USBSerial.read();
}


IRAM_ATTR void usb_flush(void)
{
    while (USBSerial.available() > 0) USBSerial.read();
}


#endif // ESPLIB_USB_H
