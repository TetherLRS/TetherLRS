//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Safe Start
//*******************************************************
// A radio out of reach must come back by itself:
// - a watchdog restarts it when the main loop hangs
// - after SAFE_START_CNT starts in a row that ended in a hang or a crash it runs with the defaults of its serial side;
//   what the link needs stays as stored, so the other radio still finds it
// - on the ESP32 family an update counts as good only after SAFE_START_OK_MS of running, until then a restart goes
//   back to the firmware before it. One that came over the link has to hear the ground radio too, rx_update.h
//*******************************************************
#ifndef SAFE_START_H
#define SAFE_START_H
#pragma once


#include <stdint.h>


#define SAFE_START_CNT          3
#define SAFE_START_OK_MS        5000
#define SAFE_START_MAGIC        0x53544152
#define SAFE_START_LEFT         0x4C454654 // in its place: the program went to the boot loader


extern volatile uint32_t millis32(void);


typedef struct {
    uint32_t magic;
    uint32_t cnt; // bad starts in a row
} tSafeStart;


#if defined ESP32

RTC_NOINIT_ATTR tSafeStart safe_start; // survives a reset, not a power up
bool safe_start_hold = false; // somebody else decides whether the new firmware is good

// asked by the Arduino core at start, which else calls every update good at once
extern "C" bool verifyRollbackLater(void) { return true; }

bool safe_start_was_bad(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return true;
    default: return false;
    }
}

bool safe_start_supply(void) { return (esp_reset_reason() == ESP_RST_BROWNOUT); }

void safe_start_load(void) {}
void safe_start_store(void) {}
void watchdog_init(void) { esp_task_wdt_add(NULL); } // the core has it running, 5 s

void watchdog_refresh(void)
{
    static uint32_t tlast_ms;
    if (millis32() - tlast_ms < 100) return; // the reset takes a lock
    tlast_ms = millis32();
    esp_task_wdt_reset();
}

bool safe_start_is_new(void) // an update that does not count as good yet
{
    esp_ota_img_states_t state;
    return (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY);
}

void safe_start_good(void)
{
    if (safe_start_is_new()) esp_ota_mark_app_valid_cancel_rollback();
}

void safe_start_ran(void) { if (!safe_start_hold) safe_start_good(); }

#elif defined ESP8266

tSafeStart safe_start;

#define SAFE_START_RTC_OFS      64 // in words, the first 32 belong to the boot loader

bool safe_start_was_bad(void)
{
    uint32_t reason = ESP.getResetInfoPtr()->reason;
    return (reason == REASON_WDT_RST || reason == REASON_EXCEPTION_RST || reason == REASON_SOFT_WDT_RST);
}

bool safe_start_supply(void) { return false; } // it does not tell

void safe_start_load(void) { ESP.rtcUserMemoryRead(SAFE_START_RTC_OFS, (uint32_t*)&safe_start, sizeof(safe_start)); }
void safe_start_store(void) { ESP.rtcUserMemoryWrite(SAFE_START_RTC_OFS, (uint32_t*)&safe_start, sizeof(safe_start)); }
void watchdog_init(void) {} // runs since power up, and the core feeds it between two loops
void watchdog_refresh(void) { ESP.wdtFeed(); }
void safe_start_ran(void) {}

#else // STM32

// in the SysTick: the hardware one cannot be stopped again, and would cut the system boot loader short
#define WATCHDOG_TMO_MS         5000

__attribute__((noinit)) tSafeStart safe_start;
__attribute__((noinit)) uint32_t safe_start_crashed; // SAFE_START_MAGIC: the reset was ours
volatile uint32_t watchdog_ms = 0; // 0: not running

void safe_start_crash(void)
{
    safe_start_crashed = SAFE_START_MAGIC;
    NVIC_SystemReset();
}

extern "C" void HardFault_Handler(void) { safe_start_crash(); }

// Power lost while the flash is written may leave a place whose two bit error correction fails: reading it raises an NMI.
// Who reads there gets whatever it finds, and checks it; without this the radio would stand still at every start
extern "C" void NMI_Handler(void)
{
#ifdef FLASH_ECCR_ECCD
    if (FLASH->ECCR & FLASH_ECCR_ECCD) {
        FLASH->ECCR |= FLASH_ECCR_ECCD; // a 1 clears it
        return;
    }
#endif
    safe_start_crash();
}

bool safe_start_was_bad(void)
{
    bool bad = (safe_start_crashed == SAFE_START_MAGIC);
    safe_start_crashed = 0;
    return bad;
}

bool safe_start_supply(void) { return false; }

void safe_start_load(void) {}
void safe_start_store(void) {}
void watchdog_init(void) { watchdog_ms = 1; }
void watchdog_refresh(void) { if (watchdog_ms) watchdog_ms = 1; }

void watchdog_tick_ms(void)
{
    if (watchdog_ms && ++watchdog_ms > WATCHDOG_TMO_MS) safe_start_crash();
}

void safe_start_ran(void) {}

#endif


bool safe_start_bad; // this start came after a hang or a crash


// once, at the start
void safe_start_init(void)
{
    bool bad = safe_start_was_bad();
    safe_start_load();
    if (safe_start.magic == SAFE_START_LEFT) bad = false; // the boot loader ends in a watchdog's reset
    safe_start_bad = bad;
    if (!bad || safe_start.magic != SAFE_START_MAGIC) safe_start.cnt = 0;
    if (bad) safe_start.cnt++;
    safe_start.magic = SAFE_START_MAGIC;
    safe_start_store();
    watchdog_init();
}


// before the restart into the boot loader
void safe_start_leave(void)
{
    safe_start.magic = SAFE_START_LEFT;
    safe_start_store();
}


bool safe_start_active(void)
{
    return (safe_start.cnt >= SAFE_START_CNT);
}


// each loop
void safe_start_do(void)
{
    static bool done = false;

    watchdog_refresh();

    if (done || millis32() < SAFE_START_OK_MS) return;
    done = true;
    if (!safe_start_active()) safe_start.cnt = 0; // else it stays until the power goes: the stored setup hangs
    safe_start_store();
    safe_start_ran();
}


#endif // SAFE_START_H
