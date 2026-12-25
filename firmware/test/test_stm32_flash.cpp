//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of what an STM32 radio writes into its flash, over the library's real stdstm32-eeprom.h: the setup
// (src/common/setup_storage.h) and the power-ups that start a bind (src/rx/powerup.h). The flash is a model with the
// chip's rules, at the chip's address, and the power goes at any step. Run with test/run_tests.sh.
// build: -DSTM32G4 -Wno-int-to-pointer-cast
// build: -DSTM32F3 -Wno-int-to-pointer-cast
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>

#define __IO volatile
#define EE_START_PAGE           60
#define PAGE                    0x0800
#define FLASH_AT                0x08000000
#define PAGES                   (EE_START_PAGE + 3)

//-- the chip

static uint8_t* const chip = (uint8_t*)FLASH_AT;
static int power = -1; // steps left until the power goes, -1: it stays
static int broken_rules = 0;
static int unlocked = 0;
static int irq_off = 0;
struct tPowerGone {};
static uint32_t weak_adr; // a write cut short there left it reading as erased, and it is not

static bool goes(void) { if (power == 0) return true; if (power > 0) power--; return false; }

typedef enum { HAL_OK = 0, HAL_ERROR } HAL_StatusTypeDef;
typedef struct { uint32_t TypeErase, Banks, Page, PageAddress, NbPages; } FLASH_EraseInitTypeDef;
#define FLASH_TYPEERASE_PAGES   0
#define FLASH_BANK_1            1
#define FLASH_TYPEPROGRAM_WORD  2
#define FLASH_TYPEPROGRAM_DOUBLEWORD 3

static void __disable_irq(void) { irq_off++; }
static void __enable_irq(void) { irq_off--; }
static HAL_StatusTypeDef HAL_FLASH_Unlock(void) { unlocked = 1; return HAL_OK; }
static HAL_StatusTypeDef HAL_FLASH_Lock(void) { unlocked = 0; return HAL_OK; }

// cut short, a page has old bytes, erased ones and others
static HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef* e, uint32_t* error)
{
#ifdef STM32F3
    uint8_t* at = (uint8_t*)(uintptr_t)e->PageAddress;
#else
    uint8_t* at = chip + e->Page * PAGE;
#endif
    if (!unlocked) { broken_rules++; return HAL_ERROR; }
    if (weak_adr >= (uintptr_t)at && weak_adr < (uintptr_t)at + PAGE) weak_adr = 0;
    for (int i = 0; i < 8; i++) {
        if (goes()) {
            for (int n = 0; n < PAGE; n++) {
                int what = rand() % 8;
                if (what < i) at[n] = 0xFF; else if (what == 7 && i > 3) at[n] = rand();
            }
            throw tPowerGone();
        }
    }
    memset(at, 0xFF, PAGE);
    *error = 0xFFFFFFFF;
    return HAL_OK;
}

// a place takes one write after an erase, and zero at any time
static HAL_StatusTypeDef program(uint32_t adr, const void* data, int len)
{
    uint8_t* at = (uint8_t*)(uintptr_t)adr;
    if (!unlocked || adr % len || adr < FLASH_AT + EE_START_PAGE * PAGE || adr >= FLASH_AT + PAGES * PAGE) { broken_rules++; return HAL_ERROR; }
    bool erased = (adr != weak_adr), zero = true;
    for (int i = 0; i < len; i++) { if (at[i] != 0xFF) erased = false; if (((uint8_t*)data)[i]) zero = false; }
    if (!erased && !zero) return HAL_ERROR;
    if (goes()) {
        if (!(rand() % 4)) weak_adr = adr;
        else for (int i = 0; i < len; i++) if (rand() % 2) at[i] = rand();
        throw tPowerGone();
    }
    if (adr == weak_adr) weak_adr = 0; // zeroed
    memcpy(at, data, len);
    return HAL_OK;
}

static HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t adr, uint64_t data)
{
#ifdef STM32F3 // half-words
    for (int i = 0; i < ((type == FLASH_TYPEPROGRAM_WORD) ? 2 : 4); i++) {
        uint16_t half = data >> (16 * i);
        if (program(adr + 2 * i, &half, 2) != HAL_OK) return HAL_ERROR;
    }
    return HAL_OK;
#else
    if (type != FLASH_TYPEPROGRAM_DOUBLEWORD) { broken_rules++; return HAL_ERROR; }
    return program(adr, &data, 8);
#endif
}

#include "../src/modules/stm32ll-lib/src/stdstm32-eeprom.h"
#include "../src/modules/fastmavlink/c_library/lib/fastmavlink_crc.h"
#include "setup_storage.h"

static uint32_t now_ms;
volatile uint32_t millis32(void) { return now_ms; }
#include "../src/rx/powerup.h"

//-- the test

static int fails = 0;
static void check(const char* name, bool ok) { printf("%-74s %s\n", name, ok ? "ok" : "FAIL"); if (!ok) fails++; }

#define LEN 772
static void fill(uint8_t* d, uint8_t seed) { for (int i = 0; i < LEN; i++) d[i] = (uint8_t)(i * 7 + seed); }
static bool same(const uint8_t* a, const uint8_t* b) { return !memcmp(a, b, LEN - 2); }
static void wipe(void) { memset(chip + EE_START_PAGE * PAGE, 0xFF, 3 * PAGE); weak_adr = 0; }

static void test_setup(void)
{
    static uint8_t a[LEN + 4], b[LEN + 4], r[LEN]; // the library reads whole double words, a little past the setup

    wipe();
    check("erased flash holds no setup", !setup_storage_read(r, LEN));
    bool ok = true;
    for (int i = 0; i < 10; i++) {
        fill(a, i);
        ok = ok && setup_storage_write(a, LEN) && setup_storage_read(r, LEN) && same(a, r);
    }
    check("10 writes in a row, each read back", ok);

    int none = 0, other = 0, old_kept = 0, cuts = 0, next_bad = 0;
    for (int seed = 0; seed < 20; seed++) {
        for (int cut = 0; ; cut++) {
            srand(seed * 1000 + cut);
            wipe();
            fill(a, 10);
            setup_storage_write(a, LEN);
            fill(b, 99);
            power = cut;
            bool done = false;
            try { done = setup_storage_write(b, LEN); } catch (tPowerGone&) {}
            power = -1;
            irq_off = 0;
            if (!setup_storage_read(r, LEN)) none++;
            else if (same(a, r)) old_kept++;
            else if (!same(b, r)) other++;
            fill(b, 55);
            if (!setup_storage_write(b, LEN) || !setup_storage_read(r, LEN) || !same(b, r)) next_bad++;
            if (done) break;
            cuts++;
        }
    }
    printf("the power went at %d places, the setup of before was kept %d times\n", cuts, old_kept);
    check("power cut at any step: a whole setup is always there", none == 0 && other == 0);
    check("and the next write works", next_bad == 0);
}


// a power-up that lasts so long; true: it starts a bind
static bool powers_up(uint32_t ms, bool power_on = true)
{
    tPowerup powerup;
    memset((void*)&powerup, 0x5A, sizeof(powerup));
    powerup.Init(power_on);
    bool binds = powerup.StartsBind();
    if (powerup.StartsBind()) fails++; // once
    for (now_ms = 0; now_ms <= ms; now_ms += 100) powerup.Do();
    return binds;
}

static int row(void) { int n = 1; while (n < 20 && !powers_up(500)) n++; return n; }


static void test_powerup(void)
{
    wipe();
    check("the fourth short power-up starts a bind", row() == 4);
    check("the next one does not", !powers_up(5000));
    bool ok = true;
    for (int i = 0; i < 20; i++) {
        for (int n = 0; n < 2; n++) ok = ok && !powers_up(500);
        ok = ok && !powers_up(2500);
    }
    check("nor do two short ones with a long one after them", ok);

    ok = true;
    for (int i = 0; i < 20; i++) ok = ok && !powers_up(500, false);
    check("nor restarts after a crash", ok);

    int wrong = 0, erases = 0;
    for (int i = 0; i < 3000; i++) { // wherever in the page the row begins
        for (int n = rand() % 7; n; n--) if (powers_up(2500)) wrong++;
        if (row() != 4) wrong++;
        if (((uint32_t*)(FLASH_AT + (EE_START_PAGE + 2) * PAGE))[8] == 0xFFFFFFFF) erases++;
    }
    check("wherever in the page the row begins, also over its end", wrong == 0 && erases > 0);

    wipe(); // as the firmware of before left it: two places for each row
    memset(chip + (EE_START_PAGE + 2) * PAGE, 0, 48);
    check("after the firmware of before", row() == 4);

    // the power goes while it writes: that may cost a row, never what comes after it
    int stuck = 0, early = 0;
    for (int i = 0; i < 20000; i++) {
        power = rand() % 12;
        try { if (powers_up(2500)) early++; } catch (tPowerGone&) {}
        power = -1;
        irq_off = 0;
        if (i % 10) continue;
        powers_up(2500);
        if (row() != 4) stuck++;
    }
    check("the power goes while it writes: the next row counts again", stuck == 0);
    printf("binds nobody asked for in 20000 such power-ups: %d\n", early);
}


int main(void)
{
    if (mmap(chip, PAGES * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != chip) {
        printf("no memory at the flash's address\n");
        return 1;
    }
    test_setup();
    test_powerup();
    check("the flash's rules are kept", broken_rules == 0 && irq_off == 0 && !unlocked);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
