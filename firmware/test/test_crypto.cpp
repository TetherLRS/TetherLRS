//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of tCrypto (src/common/crypto.cpp): a key per direction, a key per receiver slot, the cycle's number as the
// nonce, the keys' exchange with the receiver's random, what a recording of the air is worth, the link key without an
// air bind. Run with test/run_tests.sh.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "crypto.h"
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

// an end with the memory for what is made ahead, as a board with two radios has it
struct tEnd : tCrypto
{
    tAhead store[4];
    tEnd(void) { Store(store, 2, 2); }
};

static char phrase[7] = "tlrs.0";
static uint8_t bind_key[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
static uint8_t no_key[32] = {};
static uint8_t link_key[32] = {9,8,7,6,5,4,3,2,1,0,9,8,7,6,5,4,3,2,1,0,9,8,7,6,5,4,3,2,1,0,9,8};

static const uint64_t STARTUP_RANDOM = 0x0102030405060708ULL;
static uint32_t noise[4] = { 1, 2, 3, 4 };
static uint32_t cycle = 0xFFFFFFF0u; // of the link: it wraps early in the test

enum { SIGNED = 1, LIGHT, STRONG, MAX };
static const char* level_name[] = { "off", "signed", "light", "strong", "max" };

// a frame as frames.h has it: 5 bytes status the MAC covers, the MAC, the data
#define HEADER_LEN 5
#define FRAME_HELLO 39
struct tAir { uint8_t buf[HEADER_LEN + CRYPTO_MAC_MAX_LEN + 164]; uint8_t len; uint32_t cycle; bool ok; };

static tAir sealed_in(uint32_t c, tCrypto& from, const char* text, uint8_t lane = 0)
{
    tAir f;
    memset(f.buf, 0x5A, sizeof(f.buf));
    f.len = strlen(text);
    f.cycle = c;
    memcpy(f.buf + HEADER_LEN + from.MacLen(), text, f.len);
    f.ok = from.Seal(c, lane, f.buf, HEADER_LEN, f.len);
    return f;
}

static tAir sealed(tCrypto& from, const char* text, uint8_t lane = 0) { return sealed_in(++cycle, from, text, lane); }

static bool opens(tCrypto& to, uint8_t slot, tAir f, const char* text, uint8_t lane = 0)
{
    if (!to.Open(f.cycle, slot, lane, f.buf, HEADER_LEN, f.len)) return false;
    return f.len == strlen(text) && memcmp(f.buf + HEADER_LEN + to.MacLen(), text, f.len) == 0;
}

// a STARTUP as frames.h has it: the status, the link header with the slot, the data and its MAC
struct tStartup { uint8_t header[HEADER_LEN + 1]; uint8_t buf[CRYPTO_STARTUP_LEN]; uint8_t mac[CRYPTO_PLAIN_MAC_LEN]; };

static tStartup startup(tCrypto& tx, uint8_t slot, uint64_t hello)
{
    tStartup s;
    memset(s.header, 0x5A, sizeof(s.header));
    s.header[HEADER_LEN] = slot;
    tx.SealStartup(s.buf, slot, hello, ++cycle, STARTUP_RANDOM);
    tx.PlainMac(s.mac, cycle, s.header, sizeof(s.header), s.buf, sizeof(s.buf));
    return s;
}

static uint32_t told; // the cycle the last STARTUP told
static uint8_t take(tCrypto& rx, tStartup s, uint8_t slot) // slot: the receiver's own
{
    uint32_t c = rx.StartupCycle(s.buf);
    if (!rx.PlainOk(s.mac, c, s.header, sizeof(s.header), s.buf, sizeof(s.buf))) return CRYPTO_STARTUP_REFUSED;
    uint8_t res = rx.OpenStartup(s.buf, s.header[HEADER_LEN] == slot);
    if (res != CRYPTO_STARTUP_REFUSED) told = c;
    return res;
}


// what someone who recorded the air can do with it
static void recordings(uint8_t level)
{
    tEnd tx, rx;
    tx.Init(tCrypto::TX, phrase, bind_key, no_key, level);
    rx.Init(tCrypto::RX, phrase, bind_key, no_key, level);
    tx.SetTransmitKey(0xAAAA000011112222ULL);
    tx.SetReceiveKey(0, 0xBBBB000011112222ULL);

    tStartup early = startup(tx, 0, 0); // before the Tx knows the receiver's random
    check("a STARTUP that does not name the receiver's random only makes it ask", take(rx, early, 0) == CRYPTO_STARTUP_ASK && !rx.SessionKeys());
    check("  and tells the cycle", told == cycle);
    uint64_t hello1 = rx.Hello(noise);
    check("  with a random of its own, the same until it is used", hello1 && hello1 == rx.Hello(noise));
    tStartup first = startup(tx, 0, hello1);
    check("  and the STARTUP that names it is taken", take(rx, first, 0) == CRYPTO_STARTUP_NEW_KEYS && rx.SessionKeys());

    tAir down = sealed(tx, "recorded down");
    check("a frame is taken", opens(rx, 0, down, "recorded down"));
    check("  and the recording of it is not", !opens(rx, 0, down, "recorded down"));
    tAir as_new = down;
    as_new.cycle = ++cycle;
    check("  nor when it says that it is of a later cycle", !opens(rx, 0, as_new, "recorded down"));
    tAir late = sealed(tx, "held back"), later = sealed(tx, "came before it");
    check("  nor one held back until the next has come", opens(rx, 0, later, "came before it") && !opens(rx, 0, late, "held back"));
    tAir up = sealed(rx, "the same text");

    // the receiver restarts, linked again under a new key; then the first STARTUP comes again from a recording
    rx.Init(tCrypto::RX, phrase, bind_key, no_key, level);
    noise[0]++; // time has passed
    uint64_t hello2 = rx.Hello(noise);
    check("after a restart the receiver has another random", hello2 && hello2 != hello1);
    check("  and the recorded STARTUP is worth nothing", take(rx, first, 0) == CRYPTO_STARTUP_ASK && !rx.SessionKeys());
    tx.SetReceiveKey(0, 0xCCCC000011112222ULL);
    check("  the Tx's new one is taken", take(rx, startup(tx, 0, rx.Hello(noise)), 0) == CRYPTO_STARTUP_NEW_KEYS);
    check("  after it the frames recorded under the group's key are still refused", !opens(rx, 0, down, "recorded down"));
    up.cycle = ++cycle;
    tAir up2 = sealed_in(cycle, rx, "the same text");
    check("  and its own frames do not repeat a key stream", memcmp(up.buf + HEADER_LEN, up2.buf + HEADER_LEN, up.len + rx.MacLen()) != 0);
    check("the recorded STARTUP does not bring back the old key of a running link", take(rx, first, 0) == CRYPTO_STARTUP_ASK);
    check("  which goes on", opens(tx, 0, sealed(rx, "still here"), "still here") && opens(rx, 0, sealed(tx, "me too"), "me too"));

    // one way: the Tx cannot hear the random, its sessions are counted
    tEnd rx1;
    rx1.Init(tCrypto::RX, phrase, bind_key, no_key, level);
    rx1.one_way_count = 6;
    tStartup seven = startup(tx, 0, tx.OneWayHello(7));
    down = sealed(tx, "of the 7th");
    check("one way: a STARTUP of a newer session is taken without the random", take(rx1, seven, 0) == CRYPTO_STARTUP_NEW_KEYS && rx1.one_way_count == 7);
    check("  its frames are read", opens(rx1, 0, down, "of the 7th"));
    check("  and there is no key to answer with", !rx1.SessionKeys() && !sealed(rx1, "up").ok);
    check("  the next STARTUP changes nothing", take(rx1, startup(tx, 0, tx.OneWayHello(7)), 0) == CRYPTO_STARTUP_SAME);
    check("  a recorded one is refused", take(rx1, seven, 0) == CRYPTO_STARTUP_REFUSED);
    tx.SetTransmitKey(0x7777000011112222ULL);
    check("  another Tx with the same number too", take(rx1, startup(tx, 0, tx.OneWayHello(7)), 0) == CRYPTO_STARTUP_REFUSED);
    check("  a newer session is taken at once", take(rx1, startup(tx, 0, tx.OneWayHello(8)), 0) == CRYPTO_STARTUP_NEW_KEYS && rx1.one_way_count == 8);
    rx1.Restart();
    check("  the receiver starts again: not an older one", take(rx1, seven, 0) == CRYPTO_STARTUP_REFUSED);
    check("  for another receiver it says where the Tx is, and is not counted", take(rx1, startup(tx, 0, tx.OneWayHello(9)), 1) == CRYPTO_STARTUP_ASK && rx1.one_way_count == 8);
    check("  its own session again", take(rx1, startup(tx, 0, tx.OneWayHello(8)), 0) == CRYPTO_STARTUP_NEW_KEYS);
    check("  the Tx hears again: the receiver asks for a key to answer with", take(rx1, startup(tx, 0, 0), 0) == CRYPTO_STARTUP_ASK);
    check("    and gets it", take(rx1, startup(tx, 0, rx1.Hello(noise)), 0) == CRYPTO_STARTUP_NEW_KEYS && rx1.SessionKeys());
}


// the key stream made ahead, in part or whole, gives the frames that are made without it
static void ahead(uint8_t level, bool one_radio) // which has the memory for one lane
{
    tEnd tx, rx, plain_tx;
    if (one_radio) { tx.Store(tx.store, 1, 2); rx.Store(rx.store, 1, 1); }
    for (tCrypto* t : { &tx, &plain_tx }) {
        t->Init(tCrypto::TX, phrase, bind_key, no_key, level);
        t->SetTransmitKey(0xAAAA000011112222ULL);
        t->SetReceiveKey(0, 0xBBBB000011112222ULL);
    }
    rx.Init(tCrypto::RX, phrase, bind_key, no_key, level);
    take(rx, startup(tx, 0, rx.Hello(noise)), 0);

    char text[162];
    for (uint8_t i = 0; i < 161; i++) text[i] = 'a' + i % 26;
    bool same = true, read = true;
    for (uint8_t lane = 0; lane < 2; lane++) {
        for (uint8_t len : { 0, 1, 32, 33, 96, 97, 161 }) {
            text[len] = '\0';
            for (int calls = 0; calls < 20; calls++) {
                bool lanes = lane || (calls & 1);
                for (int i = 0; i < calls; i++) { tx.Ahead(cycle + 1, cycle + 2, lanes, 1, 161); rx.Ahead(cycle + 1, cycle + 2, lanes, 1, 161); }
                tAir down = sealed(tx, text, lane);
                tAir without = sealed_in(cycle, plain_tx, text, lane);
                if (memcmp(down.buf, without.buf, HEADER_LEN + tx.MacLen() + len)) same = false;
                if (!opens(rx, 0, down, text, lane) || !opens(tx, 0, sealed_in(cycle, rx, text, lane), text, lane)) read = false;
            }
            text[len] = 'a' + len % 26;
        }
    }
    check("a key stream made ahead gives the same frames", same);
    check("  which the other end reads", read);

    opens(rx, 0, sealed(tx, "both"), "both");
    opens(tx, 0, sealed_in(cycle, rx, "ways"), "ways");
    int n = 0;
    while (tx.Ahead(cycle, cycle + 1, false, 1, 161)) n++; // both of this cycle are through: it is the next one's
    check("there is an end to it", n == ((level == SIGNED) ? 2 : 6) && !tx.Ahead(cycle, cycle + 1, false, 1, 161));
    tx.SetTransmitKey(0xDDDD000011112222ULL);
    plain_tx.SetTransmitKey(0xDDDD000011112222ULL);
    tAir down = sealed(tx, "new key"), without = sealed_in(cycle, plain_tx, "new key");
    check("  and a new key leaves nothing of it", !memcmp(down.buf, without.buf, HEADER_LEN + tx.MacLen() + down.len));
}


static bool is(const uint8_t* const bytes, uint8_t len, const char* const hex)
{
    char s[2 * 64 + 1];
    for (uint8_t i = 0; i < len; i++) snprintf(s + 2 * i, 3, "%02x", bytes[i]);
    return !strcmp(s, hex);
}


// the library's functions that are shorter here than it has them, against others' of the same
static void library(void)
{
    uint8_t in[200], out[64], secret[32], theirs[32];
    crypto_blake2b(out, 64, (const uint8_t*)"abc", 3); // RFC 7693
    check("BLAKE2b", is(out, 64, "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d17d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923"));
    for (uint8_t i = 0; i < 200; i++) in[i] = i;
    crypto_blake2b(out, 32, in, 200);
    check("  of more than a block", is(out, 32, "63c3d97a9f8894d5e043a707b0fee7f7ec4c049a23bbf1079df20b4165f9e22d"));
    crypto_x25519_public_key(theirs, in + 33);
    crypto_x25519(secret, in + 1, theirs);
    check("X25519", is(secret, 32, "a84dc7c3c8f058b1b2dc4cd1e9b5dc0a7987f88b6a9564cde3391fc421159e77"));
    bool wiped = true;
    for (uint8_t from = 0; from < 8; from++) {
        for (uint8_t len = 0; len < 24; len++) {
            uint32_t words[10];
            uint8_t* const b = (uint8_t*)words;
            memset(b, 0xA5, sizeof(words));
            crypto_wipe(b + from, len);
            for (uint8_t i = 0; i < sizeof(words); i++) if (b[i] != ((i >= from && i < from + len) ? 0 : 0xA5)) wiped = false;
        }
    }
    check("what is wiped, and nothing beside it", wiped);
}


int main(void)
{
    library();
    tEnd tx, rx, rx2;

    for (uint8_t level = SIGNED; level <= MAX; level++) {
        printf("privacy %s\n", level_name[level]);
        recordings(level);
        ahead(level, false);
        ahead(level, true);

        tx.Init(tCrypto::TX, phrase, bind_key, no_key, level);
        rx.Init(tCrypto::RX, phrase, bind_key, no_key, level);
        rx2.Init(tCrypto::RX, phrase, bind_key, no_key, level);
        check("the bytes in a frame", tx.MacLen() == ((level == LIGHT) ? 4 : (level == MAX) ? 16 : 8));
        check("both ends have the same key for the hops", tx.HopKey() && !memcmp(tx.HopKey(), rx.HopKey(), 32));

        check("the Tx cannot connect before it holds the slot's key", !tx.ValidKeys(0));
        tx.SetTransmitKey(0xAAAA000011112222ULL);
        tx.SetReceiveKey(0, 0xBBBB000011112222ULL);
        check("  and can once it does", tx.ValidKeys(0) && !tx.ValidKeys(1));
        check("before the STARTUP the receiver cannot read the Tx", !opens(rx, 0, sealed(tx, "early"), "early"));
        check("  nor send anything", !sealed(rx, "early").ok);

        tStartup s = startup(tx, 0, rx.Hello(noise));
        for (uint8_t i = 0; i < sizeof(tStartup); i++) { // every part of it
            tStartup bad = s;
            ((uint8_t*)&bad)[i] ^= 0x01;
            if (take(rx, bad, 0) != CRYPTO_STARTUP_REFUSED) check("a tampered STARTUP is refused", false);
        }
        check("a tampered STARTUP is refused", rx.SessionRandom() == 0 && !rx.SessionKeys());
        check("the STARTUP gives the receiver both keys", take(rx, s, 0) == CRYPTO_STARTUP_NEW_KEYS && rx.SessionRandom() == 0xAAAA000011112222ULL && rx.SessionKeys());
        check("  a recording of it is refused", take(rx, s, 0) == CRYPTO_STARTUP_REFUSED);
        s = startup(tx, 0, 0);
        check("  another with the same keys changes nothing", take(rx, s, 0) == CRYPTO_STARTUP_SAME && told == cycle);
        check("    and its recording is refused too", take(rx, s, 0) == CRYPTO_STARTUP_REFUSED);

        check("the receiver reads the Tx with the group key", opens(rx, 0, sealed(tx, "down"), "down"));
        tAir f = sealed(rx, "up from slot 0");
        check("the Tx does not read slot 0 as another slot", !opens(tx, 1, f, "up from slot 0"));
        check("  and reads it with its key", opens(tx, 0, f, "up from slot 0"));

        // one frame a lane and cycle: the nonce never comes twice
        f = sealed(tx, "once");
        check("a second frame in the same cycle is not sealed", f.ok && !sealed_in(f.cycle, tx, "twice").ok);
        check("  nor one in a cycle before it", !sealed_in(f.cycle - 1, tx, "before").ok);
        check("  the other lane has its own", sealed_in(f.cycle, tx, "lane B", 1).ok);
        check("  and the receiver answers in the same cycle", opens(rx, 0, f, "once") && opens(tx, 0, sealed_in(f.cycle, rx, "answer"), "answer"));

        // the MAC of the HELLO, as of the STARTUP
        uint8_t mac[8], head[6] = { 1, 2, 3, 4, 5, 1 }, hello[9] = { FRAME_HELLO, 2, 3, 4, 5, 6, 7, 8, 9 };
        rx.PlainMac(mac, 77, head, 6, hello, 9);
        bool good = tx.PlainOk(mac, 77, head, 6, hello, 9), cy = tx.PlainOk(mac, 78, head, 6, hello, 9);
        head[5] = 0; bool sl = tx.PlainOk(mac, 77, head, 6, hello, 9);
        head[5] = 1; hello[8]++; bool h = tx.PlainOk(mac, 77, head, 6, hello, 9);
        check("a HELLO is good for its cycle, slot and random alone", good && !cy && !sl && !h);

        // a second receiver on slot 1
        tx.SetReceiveKey(1, 0xCCCC000011112222ULL);
        uint32_t other[4] = { 5, 6, 7, 8 };
        s = startup(tx, 1, rx2.Hello(other));
        told = 0;
        check("a STARTUP for slot 1 proves the Tx and tells the cycle at slot 2, without keys", take(rx2, s, 2) == CRYPTO_STARTUP_ASK && told == cycle && !rx2.SessionKeys());
        check("  and taken there", take(rx2, s, 1) == CRYPTO_STARTUP_NEW_KEYS);
        s = startup(tx, 1, 0);
        check("  another's from the Tx a receiver has the keys of", take(rx, s, 0) == CRYPTO_STARTUP_OTHERS);
        told = 0;
        check("  once, not again from a recording, which tells nothing", take(rx, s, 0) == CRYPTO_STARTUP_REFUSED && !told);
        f = sealed(rx2, "up from slot 1");
        check("slot 1 has its own key", !opens(tx, 0, f, "up from slot 1") && opens(tx, 1, f, "up from slot 1"));
        f = sealed(tx, "down to all");
        check("both receivers read the same Tx frame", opens(rx, 0, f, "down to all") && opens(rx2, 0, f, "down to all"));

        // the header is plain text but nobody can change it, the data nobody can read
        f = sealed(tx, "header");
        bool refused = true;
        for (uint8_t i = 0; i < HEADER_LEN + tx.MacLen() + f.len; i++) {
            tAir changed = f;
            changed.buf[i] ^= 0x01;
            if (opens(rx, 0, changed, "header")) refused = false;
        }
        check("a change anywhere in the frame is refused", refused);
        check((level == SIGNED) ? "  the data is in plain text, as the ham bands want it" : "  and the data is not in plain text",
              (memcmp(f.buf + HEADER_LEN + tx.MacLen(), "header", 6) == 0) == (level == SIGNED));
        check("  after all of these the frame itself is taken", opens(rx, 0, f, "header"));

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
        tx.Init(tCrypto::TX, phrase, bind_key, no_key, level);
        tx.SetTransmitKey(0xEEEE000011112222ULL);
        tx.SetReceiveKey(0, 0xFFF0000011112222ULL);
        cycle -= 100000; // its cycles start anywhere
        check("a restarted Tx is asked for the random", take(rx, startup(tx, 0, 0), 0) == CRYPTO_STARTUP_ASK);
        check("  and then re-keys the receiver", take(rx, startup(tx, 0, rx.Hello(noise)), 0) == CRYPTO_STARTUP_NEW_KEYS && opens(rx, 0, sealed(tx, "again"), "again"));
    }

    // the link key: no air bind needed, what they have of one can differ
    tx.Init(tCrypto::TX, phrase, bind_key, link_key, STRONG);
    rx.Init(tCrypto::RX, phrase, no_key, link_key, STRONG);
    check("with a link key the Rx is valid without an air bind", rx.ValidKeys());
    check("  and hops as the Tx does", !memcmp(tx.HopKey(), rx.HopKey(), 32));
    tx.SetTransmitKey(0x1111000011112222ULL);
    tx.SetReceiveKey(0, 0x2222000011112222ULL);
    take(rx, startup(tx, 0, rx.Hello(noise)), 0);
    check("  and reads the Tx it never bound with", opens(rx, 0, sealed(tx, "fleet"), "fleet"));
    rx.Init(tCrypto::RX, phrase, no_key, no_key, STRONG);
    check("without a link key the air bind's is needed", !rx.ValidKeys());

    // what the ends tell each other of the key
    uint8_t other[32] = { 1 };
    check("the key's tag: none without a key", !crypto_key_tag(no_key, no_key) && crypto_key_tag(other, no_key) && crypto_key_tag(no_key, link_key));
    check("  the same for the same, and the link key counts first", crypto_key_tag(other, link_key) == crypto_key_tag(no_key, link_key) && crypto_key_tag(other, no_key) != crypto_key_tag(no_key, link_key));

    // privacy off
    tx.Init(tCrypto::TX, phrase, no_key, no_key, 0);
    rx.Init(tCrypto::RX, phrase, no_key, no_key, 0);
    check("privacy off: valid, no bytes, no key for the hops", tx.ValidKeys() && rx.SessionKeys() && tx.MacLen() == 0 && !tx.HopKey());
    tAir f = sealed(tx, "plain");
    check("  and the frame goes as it is", memcmp(f.buf + HEADER_LEN, "plain", 5) == 0 && opens(rx, 0, f, "plain"));

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
