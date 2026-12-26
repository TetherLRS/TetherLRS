//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the short form's compression (mLRS/Common/thirdparty/mavlinkx.h): what was packed comes back, and what is
// damaged or made up never unpacks to more than a payload has. Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <unistd.h>
#define DEBUG_ENABLED // as the firmware has it: its range checks stop the processor
#include "../mLRS/Common/mavlink/fmav.h"
#include "../mLRS/Common/thirdparty/mavlinkx.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-66s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static std::mt19937 rng(1);

static uint8_t buf[70000]; // far more than the parsers have

static int unpacked(uint8_t len) // the bytes of buf it wrote to
{
    uint16_t out;
    memset(buf + len, 0x5A, sizeof(buf) - len);
    _fmavX_payload_decompress(buf, &out, len);
    int end = sizeof(buf);
    while (end > len && buf[end - 1] == 0x5A) end--;
    return (out > end) ? out : end;
}

int main()
{
    alarm(60); // a range check which is met never ends

    int wrong = 0;
    for (int i = 0; i < 60000; i++) {
        uint8_t plain[255], len = 1 + rng() % 255;
        for (int k = 0; k < len;) { // runs of 0 and 255 between others, as messages have
            uint8_t c = (rng() % 3) ? rng() : (rng() % 2) ? 0 : 255;
            for (int n = (rng() % 2) ? 1 : 1 + rng() % 40; n && k < len; n--) plain[k++] = c;
        }
        uint16_t packed;
        if (!_fmavX_payload_compress(buf, &packed, plain, len)) continue; // it would not be shorter
        uint16_t out;
        _fmavX_payload_decompress(buf, &out, packed);
        if (out != len || memcmp(buf, plain, len)) wrong++;
    }
    check("what was packed comes back", !wrong);

    int most = 0;
    for (int i = 0; i < 40000; i++) {
        uint8_t len = 1 + rng() % 255;
        for (int k = 0; k < len; k++) buf[k] = rng();
        most = std::max(most, unpacked(len));
    }
    printf("random bytes unpack to %d at most\n", most);
    check("random bytes unpack to a payload at most", most <= 255);

    memset(buf, 0b00110111, 255); // 00110 and a run's length, again and again: every one as long as can be
    for (int shift = 0; shift < 13; shift++) {
        for (int bit = 0; bit < 8 * 255; bit++) {
            static const char run[] = "0011011111111";
            if (run[(bit + shift) % 13] == '1') buf[bit / 8] |= 0x80 >> (bit % 8); else buf[bit / 8] &= ~(0x80 >> (bit % 8));
        }
        most = std::max(most, unpacked(255));
    }
    check("runs as long as can be unpack to a payload at most", most <= 255);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
