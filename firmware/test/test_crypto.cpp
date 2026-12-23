//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of tCrypto (src/common/crypto.cpp): a key per direction, a key per receiver slot, the keys' exchange with
// the receiver's random, what a recording of the air is worth, the link key without an air bind. Run with
// test/run_tests.sh.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#define private public // the nonce counter, set close to its end
#include "crypto.h"
#undef private
#include "crypto.cpp"
extern "C" {
#include "thirdparty/monocypher/src/monocypher.c"
}

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-96s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static char phrase[7] = "tlrs.0";
static uint8_t tx_uid[12] = {1,2,3,4,5,6,7,8,9,10,11,12};
static uint8_t no_key[32] = {};
static uint8_t key[32] = {9,8,7,6,5,4,3,2,1,0,9,8,7,6,5,4,3,2,1,0,9,8,7,6,5,4,3,2,1,0,9,8};

static const uint64_t BIND_RANDOM = 0x1122334455667788ULL;
static const uint64_t STARTUP_RANDOM = 0x0102030405060708ULL;
static uint32_t noise[4] = { 1, 2, 3, 4 };

// a frame as frames.h has it: 5 bytes status the MAC covers, MAC and nonce, the data
#define HEADER_LEN 5
struct tAir { uint8_t buf[HEADER_LEN + CRYPTO_NONCE_MAX_LEN + 164]; uint8_t len; };

static tAir sealed(tCrypto& from, const char* text, uint8_t lane = 0)
{
    tAir f;
    memset(f.buf, 0x5A, sizeof(f.buf));
    f.len = strlen(text);
    memcpy(f.buf + HEADER_LEN + from.NonceLen(), text, f.len);
    from.Seal(lane, f.buf, HEADER_LEN, f.len);
    return f;
}

static bool opens(tCrypto& to, uint8_t slot, tAir f, const char* text, uint8_t lane = 0)
{
    if (!to.Open(slot, lane, f.buf, HEADER_LEN, f.len)) return false;
    return f.len == strlen(text) && memcmp(f.buf + HEADER_LEN + to.NonceLen(), text, f.len) == 0;
}

struct tStartup { uint8_t buf[CRYPTO_STARTUP_LEN]; };

static tStartup startup(tCrypto& tx, uint8_t slot, uint64_t hello)
{
    tStartup s;
    tx.SealStartup(s.buf, slot, hello, STARTUP_RANDOM, BIND_RANDOM);
    return s;
}

static uint8_t take(tCrypto& rx, tStartup s, uint8_t slot, bool linked = false) { return rx.OpenStartup(s.buf, slot, linked); }


// the 3 byte nonce of levels 1 and 2 wraps after 2^24 frames: the Tx restarts with a new key 2^20 frames before
static void nonce_runs_out(void)
{
    for (uint8_t level = 1; level <= 3; level++) {
        tCrypto c;
        c.Init(tCrypto::TX, phrase, tx_uid, 1, level, no_key);
        c.SetTransmitKey(0x0123456789ABCDEFULL);
        c._nonce_u32 = (1UL << 24) - (1UL << 20) - 1; // the frames sent so far under this key
        bool before = c.NonceRunsOut();
        sealed(c, "one more");
        char name[96];
        snprintf(name, sizeof(name), "level %u: the nonce runs out %s", level, (level < 3) ? "2^20 frames before its wrap" : "never, it has 4 bytes");
        check(name, !before && c.NonceRunsOut() == (level < 3));
        c.SetTransmitKey(0x1111222233334444ULL);
        check("  a new key starts the count over", !c.NonceRunsOut());
    }
}


// what someone who recorded the air can do with it
static void recordings(uint8_t level)
{
    tCrypto tx, rx;
    tx.Init(tCrypto::TX, phrase, tx_uid, BIND_RANDOM, level, no_key);
    rx.Init(tCrypto::RX, phrase, tx_uid, BIND_RANDOM, level, no_key);
    tx.SetTransmitKey(0xAAAA000011112222ULL);
    tx.SetReceiveKey(0, 0xBBBB000011112222ULL);

    tStartup early = startup(tx, 0, 0); // before the Tx knows the receiver's random
    check("a STARTUP that does not name the receiver's random only makes it ask", take(rx, early, 0) == CRYPTO_STARTUP_ASK && !rx.SessionKeys());
    uint64_t hello1 = rx.Hello(noise);
    check("  with a random of its own, the same until it is used", hello1 && hello1 == rx.Hello(noise));
    tStartup first = startup(tx, 0, hello1);
    check("  and the STARTUP that names it is taken", take(rx, first, 0) == CRYPTO_STARTUP_NEW_KEYS && rx.SessionKeys());

    tAir down = sealed(tx, "recorded down");
    check("a frame is taken", opens(rx, 0, down, "recorded down"));
    check("  and the recording of it is not", !opens(rx, 0, down, "recorded down") || level == 1);
    tAir up = sealed(rx, "the same text");

    // the receiver restarts, linked again under a new key; then the first STARTUP comes again from a recording
    rx.Init(tCrypto::RX, phrase, tx_uid, BIND_RANDOM, level, no_key);
    noise[0]++; // time has passed
    uint64_t hello2 = rx.Hello(noise);
    check("after a restart the receiver has another random", hello2 && hello2 != hello1);
    check("  and the recorded STARTUP is worth nothing", take(rx, first, 0) == CRYPTO_STARTUP_ASK && !rx.SessionKeys());
    tx.SetReceiveKey(0, 0xCCCC000011112222ULL);
    check("  the Tx's new one is taken", take(rx, startup(tx, 0, rx.Hello(noise)), 0) == CRYPTO_STARTUP_NEW_KEYS);
    check("  after it the frames recorded under the group's key are still refused", !opens(rx, 0, down, "recorded down") || level == 1);
    tAir up2 = sealed(rx, "the same text");
    check("  and its own frames do not repeat a key stream", memcmp(up.buf + HEADER_LEN, up2.buf + HEADER_LEN, up.len + rx.NonceLen()) != 0);
    check("the recorded STARTUP does not bring back the old key of a running link", take(rx, first, 0, true) == CRYPTO_STARTUP_ASK);
    check("  which goes on", opens(tx, 0, sealed(rx, "still here"), "still here") && opens(rx, 0, sealed(tx, "me too"), "me too"));

    // one way: the Tx cannot hear the random
    tStartup one_way = startup(tx, 0, CRYPTO_HELLO_ONE_WAY);
    tCrypto rx1;
    rx1.Init(tCrypto::RX, phrase, tx_uid, BIND_RANDOM, level, no_key);
    check("one way: a STARTUP without the random is taken without a link", take(rx1, one_way, 0, false) == CRYPTO_STARTUP_NEW_KEYS);
    tx.SetTransmitKey(0x7777000011112222ULL);
    check("  and with one it is not", take(rx1, startup(tx, 0, CRYPTO_HELLO_ONE_WAY), 0, true) == CRYPTO_STARTUP_ASK);
}


int main(void)
{
    nonce_runs_out();
    tCrypto tx, rx, rx2;

    for (uint8_t level = 1; level <= 3; level++) {
        printf("privacy level %u\n", level);
        recordings(level);

        tx.Init(tCrypto::TX, phrase, tx_uid, BIND_RANDOM, level, no_key);
        rx.Init(tCrypto::RX, phrase, tx_uid, BIND_RANDOM, level, no_key);
        rx2.Init(tCrypto::RX, phrase, tx_uid, BIND_RANDOM, level, no_key);

        check("the Tx cannot connect before it holds the slot's key", !tx.ValidKeys(0));
        tx.SetTransmitKey(0xAAAA000011112222ULL);
        tx.SetReceiveKey(0, 0xBBBB000011112222ULL);
        check("  and can once it does", tx.ValidKeys(0) && !tx.ValidKeys(1));
        check("before the STARTUP the receiver cannot read the Tx", !opens(rx, 0, sealed(tx, "early"), "early"));

        tStartup s = startup(tx, 0, rx.Hello(noise));
        for (uint8_t i : { 3, 12, 20, 25, 30, 38, 44 }) { // every part of it
            tStartup bad = s;
            bad.buf[i] ^= 0x01;
            if (take(rx, bad, 0) != CRYPTO_STARTUP_REFUSED) check("a tampered STARTUP is refused", false);
        }
        check("a tampered STARTUP is refused", rx.SessionRandom() == 0 && !rx.SessionKeys());
        check("the STARTUP gives the receiver both keys", take(rx, s, 0) == CRYPTO_STARTUP_NEW_KEYS && rx.SessionRandom() == 0xAAAA000011112222ULL && rx.SessionKeys());
        check("  repeated it changes nothing", take(rx, s, 0) == CRYPTO_STARTUP_SAME);

        check("the receiver reads the Tx with the group key", opens(rx, 0, sealed(tx, "down"), "down"));
        tAir f = sealed(rx, "up from slot 0");
        check("the Tx does not read slot 0 as another slot", !opens(tx, 1, f, "up from slot 0"));
        check("  and reads it with its key", opens(tx, 0, f, "up from slot 0"));

        // a second receiver on slot 1
        tx.SetReceiveKey(1, 0xCCCC000011112222ULL);
        uint32_t other[4] = { 5, 6, 7, 8 };
        s = startup(tx, 1, rx2.Hello(other));
        check("a STARTUP for slot 1 is refused at slot 2 and slot 0", take(rx2, s, 2) == CRYPTO_STARTUP_REFUSED && take(rx2, s, 0) == CRYPTO_STARTUP_REFUSED && !rx2.SessionKeys());
        check("  and taken there", take(rx2, s, 1) == CRYPTO_STARTUP_NEW_KEYS);
        f = sealed(rx2, "up from slot 1");
        check("slot 1 has its own key", !opens(tx, 0, f, "up from slot 1") && opens(tx, 1, f, "up from slot 1"));
        f = sealed(tx, "down to all");
        check("both receivers read the same Tx frame", opens(rx, 0, f, "down to all") && opens(rx2, 0, f, "down to all"));

        // the header is plain text but nobody can change it, the data nobody can read
        f = sealed(tx, "header");
        tAir changed = f;
        changed.buf[0] ^= 0x01;
        check("a changed header is refused", !opens(rx, 0, changed, "header") || level == 1);
        check("  and the data is not in plain text", memcmp(f.buf + HEADER_LEN + tx.NonceLen(), "header", 6) != 0);

        // bonded radios: a frame of one lane does not pass on the other
        f = sealed(tx, "lane B", 1);
        check("a frame of lane B is refused on lane A", !opens(rx, 0, f, "lane B", 0));
        check("  and taken on its own", opens(rx, 0, sealed(tx, "lane B", 1), "lane B", 1));

        // the longest frame, past the first 32 bytes of the key stream
        char text[162];
        for (uint8_t i = 0; i < 161; i++) text[i] = 'a' + i % 26;
        text[161] = '\0';
        for (uint8_t len : { 0, 1, 31, 32, 33, 96, 97, 161 }) {
            char part[162];
            memcpy(part, text, len); part[len] = '\0';
            if (!opens(rx, 0, sealed(tx, part), part)) check("frames of any length", false);
        }
        check("frames of any length arrive as they were", opens(rx, 0, sealed(tx, text), text));

        // the Tx restarts: a new group random, the receiver takes it once the Tx has heard its random
        tx.Init(tCrypto::TX, phrase, tx_uid, BIND_RANDOM, level, no_key);
        tx.SetTransmitKey(0xEEEE000011112222ULL);
        tx.SetReceiveKey(0, 0xFFF0000011112222ULL);
        check("a restarted Tx is asked for the random", take(rx, startup(tx, 0, 0), 0, true) == CRYPTO_STARTUP_ASK);
        check("  and then re-keys the receiver", take(rx, startup(tx, 0, rx.Hello(noise)), 0, true) == CRYPTO_STARTUP_NEW_KEYS && opens(rx, 0, sealed(tx, "again"), "again"));
    }

    // the link key: no air bind needed, uid and bind random differ between the two
    uint8_t other_uid[12];
    memset(other_uid, 0xFF, 12);
    tx.Init(tCrypto::TX, phrase, tx_uid, BIND_RANDOM, 2, key);
    rx.Init(tCrypto::RX, phrase, other_uid, UINT64_MAX, 2, key);
    check("with a link key the Rx is valid without an air bind", rx.ValidKeys());
    tx.SetTransmitKey(0x1111000011112222ULL);
    tx.SetReceiveKey(0, 0x2222000011112222ULL);
    take(rx, startup(tx, 0, rx.Hello(noise)), 0);
    check("  and reads the Tx it never bound with", opens(rx, 0, sealed(tx, "fleet"), "fleet"));
    rx.Init(tCrypto::RX, phrase, other_uid, UINT64_MAX, 2, no_key);
    check("without a link key the air bind's random is needed", !rx.ValidKeys());

    // privacy off
    tx.Init(tCrypto::TX, phrase, tx_uid, UINT64_MAX, 0, no_key);
    rx.Init(tCrypto::RX, phrase, tx_uid, UINT64_MAX, 0, no_key);
    check("privacy off: valid, no nonce, plain text", tx.ValidKeys() && rx.SessionKeys() && tx.NonceLen() == 0);
    tAir f = sealed(tx, "plain");
    check("  and the frame goes as it is", memcmp(f.buf + HEADER_LEN, "plain", 5) == 0 && opens(rx, 0, f, "plain"));

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
