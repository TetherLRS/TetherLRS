//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
//*******************************************************
// ESP MCU
//********************************************************
#ifndef ESPLIB_MCU_H
#define ESPLIB_MCU_H


#ifdef ESP8266
#include "user_interface.h"
#endif


//-------------------------------------------------------
// ESP Device Information
//-------------------------------------------------------

#define ESP_MCU_UID_LEN  12 // must be same as that for STM32


void mcu_uid(uint8_t uid[ESP_MCU_UID_LEN])
{
uint8_t mac[6];

#ifdef ESP8266
    wifi_get_macaddr(STATION_IF, mac);
#else
    esp_efuse_mac_get_default(mac);
#endif

    memcpy(uid, mac, 6);
    memcpy(uid + 6, mac, 6);
}


//-------------------------------------------------------
// BootLoaderInit
//-------------------------------------------------------

#if defined CONFIG_IDF_TARGET_ESP32C3 || defined CONFIG_IDF_TARGET_ESP32S3
#include "soc/rtc_cntl_reg.h"
#endif

void BootLoaderInit(void)
{
#if defined CONFIG_IDF_TARGET_ESP32C3 || defined CONFIG_IDF_TARGET_ESP32S3
    // ROM download mode on the next reset, as holding the boot pin at power up does; flashed through UART0
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
#elif defined ESP8266
    // the core turns the flash cache off before the ROM takes over, and a radio interrupt still pending then ran its
    // handler from flash: an IllegalInstruction and a restart into the application, every time on the bench
    timer1_disable();
    timer1_detachInterrupt();
    for (uint8_t pin = 0; pin < 16; pin++) detachInterrupt(pin); // also clears what is pending
    ESP.rebootIntoUartDownloadMode(); // the Arduino core does it as ExpressLRS's "bl", flashed through UART0
#endif
    // the classic ESP32 has no such register: only a hard reset with the boot pin held
};


//-------------------------------------------------------
// Flash QIO, from mLRS
//-------------------------------------------------------
// A boot loader set up for DIO, as ExpressLRS's kept by an update over its wifi, never turns QIO on, and NVS then reads
// wrong in our QIO build. Does what the QIO boot loader does; the quad enable bit is set by the IDF flash driver

#if defined CONFIG_IDF_TARGET_ESP32 && defined CONFIG_ESPTOOLPY_FLASHMODE_QIO
#include "bootloader_flash_config.h"
#include "esp32/rom/efuse.h"
#include "esp32/rom/spi_flash.h"
#include "esp_spi_flash.h"
#include "soc/spi_reg.h"

// as a constructor it runs after the flash driver's init and before the first nvs_flash_init(), in initArduino()
IRAM_ATTR __attribute__((constructor)) void esp_flash_qio_init(void)
{
    if (REG_READ(SPI_CTRL_REG(0)) & SPI_FREAD_QIO) return; // the boot loader did it

    esp_rom_spiflash_select_qio_pins(bootloader_flash_get_wp_pin(), ets_efuse_get_spiconfig());

    // the flash cache is off in between: only code in IRAM and ROM
    g_flash_guard_default_ops.start();
    esp_rom_spiflash_config_readmode(ESP_ROM_SPIFLASH_QIO_MODE);
    g_flash_guard_default_ops.end();
}
#endif


#endif // ESPLIB_MCU_H