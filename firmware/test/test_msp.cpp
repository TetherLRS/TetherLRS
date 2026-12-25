//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the MSP parser (src/common/msp.h): what it takes for a message, and that it takes none it has no room for.
// Run with test/run_tests.sh.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "../src/common/common_types.cpp"
#include "../src/common/libs/utils.cpp"
#include "../src/modules/stm32ll-lib/src/stdstm32.c"
#include "../src/common/msp.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-76s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static struct { tMspParser msp; uint8_t behind[70000]; } mem;

static int put(const uint8_t* data, int len) // how many messages came
{
    int num = 0;
    for (int i = 0; i < len; i++) if (mem.msp.Put(data[i])) num++;
    return num;
}

static bool behind_clean(void) { for (uint8_t b : mem.behind) if (b != 0xA5) return false; return true; }

int main(void)
{
    memset(mem.behind, 0xA5, sizeof(mem.behind));
    mem.msp.Init();

    uint8_t payload[MSP_PAYLOAD_LEN_MAX], buf[2 * MSP_FRAME_LEN_MAX];
    for (size_t i = 0; i < sizeof(payload); i++) payload[i] = '$' + i % 7;
    bool all = true;
    for (uint16_t len : { 0, 1, 254, 255, 256, 767, 768 }) {
        uint16_t n = msp_message(buf, MSP_TYPE_RESPONSE, 0, MSP2_INAV_STATUS, payload, len);
        if (put(buf, n) != 1 || mem.msp.Function() != MSP2_INAV_STATUS || mem.msp.PayloadLen() != len || memcmp(mem.msp.Payload(), payload, len)) all = false;
    }
    check("v2 messages of every length", all);

    uint8_t v1[] = { '$', 'M', '<', 0, MSP_ALTITUDE, MSP_ALTITUDE };
    check("a v1 request", put(v1, 6) == 1 && mem.msp.Function() == MSP_ALTITUDE && !mem.msp.PayloadLen());
    uint8_t jumbo[7 + 300 + 1] = { '$', 'M', '>', 255, MSP_BOXIDS, 300 & 0xFF, 300 >> 8 };
    for (int i = 3; i < 307; i++) jumbo[307] ^= jumbo[i];
    check("  and one longer than 255 bytes", put(jumbo, sizeof(jumbo)) == 1 && mem.msp.PayloadLen() == 300);

    // lengths it has no room for: close to 65535 the whole message's went round to 0, and the byte after the header could end it
    int taken = 0;
    for (int v2 = 0; v2 < 2; v2++) {
        for (uint32_t len = 65535; len > 768; len -= (len > 65500) ? 1 : 977) {
            uint8_t head2[] = { '$', 'X', '<', 0, 0, 0x20, (uint8_t)len, (uint8_t)(len >> 8) };
            uint8_t head1[] = { '$', 'M', '<', 255, 1, (uint8_t)len, (uint8_t)(len >> 8) };
            for (int c = 0; c < 256; c++) {
                mem.msp.Init();
                taken += (v2) ? put(head2, sizeof(head2)) : put(head1, sizeof(head1));
                for (int i = 0; i < 4; i++) taken += mem.msp.Put(c);
            }
            for (int i = 0; i < 1000; i++) taken += mem.msp.Put(0x55);
        }
    }
    check("a message without room is dropped", !taken && behind_clean());
    uint16_t n = msp_message(buf, MSP_TYPE_REQUEST, 0, MSP2_INAV_ANALOG, nullptr, 0);
    check("  and the next one is read", put(buf, n) == 1 && mem.msp.Function() == MSP2_INAV_ANALOG);

    srand(1);
    for (int i = 0; i < 3000000; i++) mem.msp.Put((rand() & 7) ? rand() : "$XM<>"[rand() % 5]);
    check("noise: nothing past the buffer", behind_clean());

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
