//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Setup Storage
//*******************************************************
// The setup in flash. It ends with its CRC, so a spoiled copy is refused instead of run, and power lost while it is
// written leaves the previous one: two flash sectors in turn on the ESP8266, NVS on the ESP32 family, the two pages of
// stdstm32-eeprom.h on STM32.
//
// bool setup_storage_read(void* data, uint16_t len)   false: nothing valid there, data is not to be used
// bool setup_storage_write(void* data, uint16_t len)  fills in the CRC, the last two bytes of data
//*******************************************************
#ifndef SETUP_STORAGE_H
#define SETUP_STORAGE_H
#pragma once


#include <stdint.h>


bool setup_crc_ok(const void* const data, uint16_t len)
{
    uint16_t crc = fmav_crc_calculate((const uint8_t*)data, len - 2);
    return !memcmp((const uint8_t*)data + len - 2, &crc, 2);
}


void setup_crc_set(void* const data, uint16_t len)
{
    uint16_t crc = fmav_crc_calculate((const uint8_t*)data, len - 2);
    memcpy((uint8_t*)data + len - 2, &crc, 2);
}


#if defined ESP8266

extern "C" uint32_t _EEPROM_start;

#ifndef SETUP_STORAGE_SECTOR_A // a host test sets its own
#define SETUP_STORAGE_SECTOR_A    ((((uint32_t)&_EEPROM_start) - 0x40200000) / 4096) // the core's EEPROM sector
#endif
#define SETUP_STORAGE_SECTOR_B    (SETUP_STORAGE_SECTOR_A - 1) // the last one of the file system, which is not used
#define SETUP_STORAGE_MAGIC       0x54524C54 // "TLRT"

typedef struct {
    uint32_t magic;
    uint32_t count; // the higher is the newer
} tSetupStorageHeader;


// 0: nothing valid in it, else its count
uint32_t setup_storage_check(uint32_t sector, uint16_t len)
{
    tSetupStorageHeader head;
    uint8_t buf[64]; // the whole setup would be a fifth of the stack

    if (!ESP.flashRead(sector * 4096, (uint32_t*)&head, sizeof(head)) || head.magic != SETUP_STORAGE_MAGIC) return 0;

    uint16_t crc;
    fmav_crc_init(&crc);
    for (uint16_t pos = 0; pos < len; pos += sizeof(buf)) {
        uint16_t n = (len - pos < (uint16_t)sizeof(buf)) ? len - pos : sizeof(buf);
        if (!ESP.flashRead(sector * 4096 + sizeof(head) + pos, buf, n)) return 0;
        fmav_crc_accumulate_buf(&crc, buf, (pos + n == len) ? n - 2 : n);
        if (pos + n == len && memcmp(buf + n - 2, &crc, 2)) return 0;
    }
    return head.count;
}


bool setup_storage_read(void* const data, uint16_t len)
{
    uint32_t a = setup_storage_check(SETUP_STORAGE_SECTOR_A, len);
    uint32_t b = setup_storage_check(SETUP_STORAGE_SECTOR_B, len);
    if (!a && !b) return false;

    uint32_t sector = (a > b) ? SETUP_STORAGE_SECTOR_A : SETUP_STORAGE_SECTOR_B;
    return ESP.flashRead(sector * 4096 + sizeof(tSetupStorageHeader), (uint8_t*)data, len);
}


bool setup_storage_write(void* const data, uint16_t len)
{
    setup_crc_set(data, len);

    uint32_t a = setup_storage_check(SETUP_STORAGE_SECTOR_A, len);
    uint32_t b = setup_storage_check(SETUP_STORAGE_SECTOR_B, len);
    uint32_t sector = (a > b) ? SETUP_STORAGE_SECTOR_B : SETUP_STORAGE_SECTOR_A;
    uint32_t magic = SETUP_STORAGE_MAGIC;
    uint32_t count = ((a > b) ? a : b) + 1;

    noInterrupts(); // a handler that lives in flash must not run while the flash is busy
    bool ok = ESP.flashEraseSector(sector) &&
              ESP.flashWrite(sector * 4096 + sizeof(tSetupStorageHeader), (const uint8_t*)data, len) &&
              ESP.flashWrite(sector * 4096 + 4, &count, 4) &&
              ESP.flashWrite(sector * 4096, &magic, 4); // last and alone: only now the copy counts
    interrupts();
    return ok;
}


#elif defined ESP32

#include <nvs.h>

bool setup_storage_read(void* const data, uint16_t len)
{
    nvs_handle_t nvs;
    if (nvs_open("tlrs", NVS_READONLY, &nvs) != ESP_OK) return false;
    size_t size = len;
    bool ok = (nvs_get_blob(nvs, "setup", data, &size) == ESP_OK) && (size == len) && setup_crc_ok(data, len);
    nvs_close(nvs);
    return ok;
}


bool setup_storage_write(void* const data, uint16_t len)
{
    setup_crc_set(data, len);

    nvs_handle_t nvs;
    if (nvs_open("tlrs", NVS_READWRITE, &nvs) != ESP_OK) return false;
    bool ok = (nvs_set_blob(nvs, "setup", data, len) == ESP_OK) && (nvs_commit(nvs) == ESP_OK);
    nvs_close(nvs);
    return ok;
}


#else // STM32

bool setup_storage_read(void* const data, uint16_t len)
{
    if (ee_init() != EE_STATUS_OK) return false;
    if (ee_readdata(data, len) == EE_STATUS_OK && setup_crc_ok(data, len)) return true;

    // power lost while the first page was erased may leave its header: the second has the setup of before
    memcpy(data, (const uint8_t*)EE_PAGE1_BASE_ADDRESS + 16, len);
    return setup_crc_ok(data, len);
}


bool setup_storage_write(void* const data, uint16_t len)
{
    setup_crc_set(data, len);
    return (ee_writedata(data, len) == EE_STATUS_OK);
}

#endif


#endif // SETUP_STORAGE_H
