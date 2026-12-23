//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the setup's storage on the ESP8266 (src/common/setup_storage.h): power lost at any step of a write leaves
// the setup of before or the new one, never a third thing, and a spoiled copy is refused. Run with test/run_tests.sh.
#define ESP8266
#include <cstdint>
#include <cstdio>
#include <cstring>

#define SETUP_STORAGE_SECTOR_A  1
#define FLASH_SIZE              (2 * 4096)

static uint8_t flash[FLASH_SIZE];
static int power = -1; // steps left until the power goes, -1: it stays

static bool step(void) { if (power == 0) return false; if (power > 0) power--; return true; }

// NOR flash: an erase sets all bits, a write only clears them. Erase counts as 64 steps, a write as one per byte
struct tEsp {
    bool flashRead(uint32_t a, uint8_t* d, size_t n) { memcpy(d, &flash[a], n); return true; }
    bool flashRead(uint32_t a, uint32_t* d, size_t n) { memcpy(d, &flash[a], n); return true; }
    bool flashEraseSector(uint32_t s) {
        for (int i = 0; i < 64; i++) { if (!step()) return false; memset(&flash[s * 4096 + i * 64], 0xFF, 64); }
        return true;
    }
    bool flashWrite(uint32_t a, const uint8_t* d, size_t n) {
        for (size_t i = 0; i < n; i++) { if (!step()) return false; flash[a + i] &= d[i]; }
        return true;
    }
    bool flashWrite(uint32_t a, const uint32_t* d, size_t n) { return flashWrite(a, (const uint8_t*)d, n); }
} ESP;

static void noInterrupts(void) {}
static void interrupts(void) {}

#include "../src/modules/fastmavlink/c_library/lib/fastmavlink_crc.h"
#include "setup_storage.h"

#define LEN 772 // as the real one, not a multiple of the 64 the check reads at a time

static int fails = 0;
static void check(const char* name, bool ok) { printf("%-66s %s\n", name, ok ? "ok" : "FAIL"); if (!ok) fails++; }

static void fill(uint8_t* d, uint8_t seed) { for (int i = 0; i < LEN; i++) d[i] = (uint8_t)(i * 7 + seed); }
static bool same(const uint8_t* a, const uint8_t* b) { return !memcmp(a, b, LEN - 2); }

int main(void)
{
    static uint8_t a[LEN], b[LEN], r[LEN];

    memset(flash, 0xFF, sizeof(flash));
    check("erased flash holds no setup", !setup_storage_read(r, LEN));
    memset(flash, 0x00, sizeof(flash));
    check("nor does a zeroed one", !setup_storage_read(r, LEN));

    memset(flash, 0xFF, sizeof(flash));
    bool ok = true;
    for (int i = 0; i < 20; i++) {
        fill(a, i);
        ok = ok && setup_storage_write(a, LEN) && setup_storage_read(r, LEN) && same(a, r);
    }
    check("20 writes in a row, each read back", ok);
    fill(b, 18);
    flash[4096 * (setup_storage_check(1, LEN) > setup_storage_check(0, LEN) ? 1 : 0) + 100] ^= 0x10;
    check("one bit of the newer copy flipped: the older is used", setup_storage_read(r, LEN) && same(b, r));

    // one byte flipped anywhere, the only copy
    int accepted = 0;
    for (int i = 0; i < LEN + 8; i++) {
        memset(flash, 0xFF, sizeof(flash));
        fill(a, 1);
        setup_storage_write(a, LEN);
        uint32_t sector = setup_storage_check(1, LEN) ? 1 : 0;
        flash[sector * 4096 + i] ^= 0x01;
        if (i >= 4 && i < 8) continue; // the count, which only says which is the newer
        if (setup_storage_read(r, LEN)) accepted++;
    }
    check("a copy with one bit flipped, each byte tried, is refused", accepted == 0);

    // the power goes at each step of the second write, then of the third
    int bad = 0, old_kept = 0, steps = 0;
    for (int before = 1; before <= 2; before++) {
        for (int cut = 0; ; cut++) {
            memset(flash, 0xFF, sizeof(flash));
            for (int i = 0; i < before; i++) { fill(a, 10 + i); setup_storage_write(a, LEN); }
            fill(b, 99);
            power = cut;
            bool done = setup_storage_write(b, LEN);
            power = -1;
            if (!setup_storage_read(r, LEN)) bad++;
            else if (same(a, r)) old_kept++;
            else if (!same(b, r)) bad++;
            // and the next write works
            fill(b, 55);
            if (!setup_storage_write(b, LEN) || !setup_storage_read(r, LEN) || !same(b, r)) bad++;
            if (done) break;
            steps++;
        }
    }
    printf("power cut at %d steps, the setup of before kept %d times\n", steps, old_kept);
    check("power cut at any step: a whole setup is always there", bad == 0);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
