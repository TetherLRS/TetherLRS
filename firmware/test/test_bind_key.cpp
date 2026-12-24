//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the key exchange of a bind (src/common/bind_key.h): the receiver gets the Tx's key, who listens does not.
// Run with test/run_tests.sh.
#include <cstdio>
#include <cstring>
#include "bind_key.h"
extern "C" {
#include "thirdparty/monocypher/src/monocypher.c"
}

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-96s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

int main(void)
{
    uint8_t r1[32], r2[32], r3[32], link[16], got[16], field[32];
    for (int i = 0; i < 32; i++) { r1[i] = 3 * i + 1; r2[i] = 5 * i + 2; r3[i] = 7 * i + 3; }
    for (int i = 0; i < 16; i++) link[i] = 0xA0 + i;

    tBindKey tx, rx, other;
    tx.Start(r1); rx.Start(r2); other.Start(r3);
    check("nothing agreed before the other's half came", !tx.Agreed() && !rx.Agreed() && !rx.Open(got, field));
    check("both halves", rx.Peer(tx.Public(), false) && tx.Peer(rx.Public(), true) && tx.Agreed() && rx.Agreed());
    tx.Seal(field, link);
    check("the link's key is not to be read in the frame", memcmp(field, link, 16) != 0);
    check("  and the receiver has it", rx.Open(got, field) && !memcmp(got, link, 16));

    bool refused = true;
    for (int i = 0; i < 32; i++) {
        uint8_t bad[32];
        memcpy(bad, field, 32);
        bad[i] ^= 1;
        if (rx.Open(got, bad)) refused = false;
    }
    check("one bit changed, and it is refused", refused);

    other.Peer(tx.Public(), false); // it heard the Tx's half, and has one of its own
    check("another one who heard it all cannot open it", !other.Open(got, field));

    uint8_t none[32] = {};
    tBindKey fresh;
    fresh.Start(r3);
    check("a half that is none is refused", !fresh.Peer(none, false) && !fresh.Agreed());

    rx.Start(r3); // the receiver starts again in the middle of the bind
    check("a receiver that started again does not open the old one", !rx.Open(got, field));
    rx.Peer(tx.Public(), false);
    tx.Peer(rx.Public(), true);
    tx.Seal(field, link);
    memset(got, 0, 16);
    check("  and gets a new one", rx.Open(got, field) && !memcmp(got, link, 16));

    // RFC 7748, section 6.1: the agreement is X25519 as everybody has it
    const uint8_t a[32] = { 0x77,0x07,0x6d,0x0a,0x73,0x18,0xa5,0x7d,0x3c,0x16,0xc1,0x72,0x51,0xb2,0x66,0x45,0xdf,0x4c,0x2f,0x87,0xeb,0xc0,0x99,0x2a,0xb1,0x77,0xfb,0xa5,0x1d,0xb9,0x2c,0x2a };
    const uint8_t a_pub[32] = { 0x85,0x20,0xf0,0x09,0x89,0x30,0xa7,0x54,0x74,0x8b,0x7d,0xdc,0xb4,0x3e,0xf7,0x5a,0x0d,0xbf,0x3a,0x0d,0x26,0x38,0x1a,0xf4,0xeb,0xa4,0xa9,0x8e,0xaa,0x9b,0x4e,0x6a };
    fresh.Start(a);
    check("the public half of RFC 7748's example", !memcmp(fresh.Public(), a_pub, 32));

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
