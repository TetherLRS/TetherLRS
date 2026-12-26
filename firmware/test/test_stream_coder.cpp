//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test for common/stream_model.h and common/stream_coder.h: what goes in comes out, whatever it is and however it is
// cut into payloads, and a stream that broke is whole again after a start
//   see run_tests.sh
//*******************************************************

#include <cstdio>
#include <cstdlib>
#include <string>
#include "stream_coder.h"
#include "telemetry.h"


static int failures = 0;

static void check(bool ok, const char* what)
{
    printf("  %s %s\n", (ok) ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static uint32_t rnd(uint32_t n) { return telemetry_rnd(n); }


//-------------------------------------------------------
// Data
//-------------------------------------------------------

static tBytes noise(size_t size) { tBytes s; while (s.size() < size) s.push_back(rnd(256)); return s; }

static tBytes text(size_t size)
{
    const char* words[] = { "roll ", "pitch ", "yaw ", "alt=", "12.5 ", "11.9 ", "ok\r\n", "arm ", "gps:3D ", "sats 14 ", "$", "\xFD", "\xFE" };
    std::string t;
    while (t.size() < size) t += words[rnd(13)];
    return tBytes(t.begin(), t.end());
}

// starts of messages that are none, cut ones, and ones of any length
static tBytes broken(size_t size)
{
    tBytes s;
    while (s.size() < size) {
        tBytes m = telemetry(rnd(5), 1);
        size_t n = (rnd(3)) ? rnd(m.size()) : m.size();
        s.insert(s.end(), m.begin(), m.begin() + n);
        if (!rnd(4)) { s.push_back("\xFD\xFE$"[rnd(3)]); s.push_back(rnd(256)); }
        if (!rnd(50)) { tBytes big = noise(rnd(2000)); msp_frame(s, true, rnd(65536), big); }
        if (!rnd(9)) mavlink_frame(s, rnd(2), rnd(256), rnd(256), rnd(256), noise(rnd(256)), rnd(256));
    }
    return s;
}


//-------------------------------------------------------
// A link
//-------------------------------------------------------

template <uint16_t PLACES, uint8_t KINDS> struct tCoder
{

static inline tStreamEncoder<PLACES, KINDS, 512> enc;
static inline tStreamDecoder<PLACES, KINDS, 1024> dec;

// payloads of any size, a reader that takes its time. What was written has to be out once all payloads are there
static bool there_and_back(const tBytes& in, int len_max, bool slow, size_t* air)
{
    enc.Start(true);
    dec.Init();
    tBytes out;
    size_t at = 0;
    *air = 0;
    uint8_t c;
    while (out.size() < in.size()) {
        size_t n = (slow) ? rnd(2 * len_max) : 100000;
        for (; n && at < in.size() && enc.HasRoom(); n--) enc.Put(in[at++]);

        uint8_t buf[256];
        int most = (len_max > 8 && slow) ? 8 + rnd(len_max - 7) : len_max;
        bool all = false;
        if (dec.HasSpace(most)) {
            uint8_t len = enc.GetBuf(buf, most);
            all = !enc.Available();
            *air += len;
            if (len) dec.Put(buf, len);
        }
        for (n = (slow && rnd(4)) ? rnd(300) : 100000; n && dec.Get(&c); n--) out.push_back(c);
        if (dec.Lost() && *air) { printf("       lost after %d\n", (int)out.size()); return false; }
        if (all && n && out.size() != at) { printf("       %d in, %d out, and nothing left\n", (int)at, (int)out.size()); return false; }
        if (out.size() && memcmp(out.data(), in.data(), out.size())) { printf("       wrong bytes before %d\n", (int)out.size()); return false; }
    }
    return true;
}


// frames that get lost, come twice or are spoiled, until one time. The ends ask for a start as the link does. Behind the
// last trouble every byte is right again
static bool with_trouble(int seed)
{
    telemetry_rnd_state = seed;
    tBytes data = telemetry(seed % 5, 60000);
    tBytes in, out;
    enc.Start(true);
    dec.Init();
    int ask = 0;
    for (int f = 0; f < 700; f++) {
        if (f == 600) { in.clear(); out.clear(); }
        for (int n = rnd(150); n && enc.HasRoom(); n--) { in.push_back(data[in.size() % data.size()]); enc.Put(in.back()); }
        uint8_t buf[256], c;
        uint8_t len = enc.GetBuf(buf, 120);
        if (f < 400 && len && !rnd(40)) {
            switch (rnd(3)) {
            case 0: buf[rnd(len)] ^= 1 << rnd(8); break; // spoiled
            case 1: dec.Put(buf, len); break; // twice
            case 2: len = 0; break; // gone
            }
        }
        if (len) dec.Put(buf, len);
        while (dec.Get(&c)) out.push_back(c);
        if (dec.Lost() && ++ask >= 10) { enc.Restart(); ask = 0; }
        if (f == 599 && enc.Available()) f--; // all that is on its way
    }
    while (true) {
        uint8_t buf[256], c;
        uint8_t len = enc.GetBuf(buf, 120);
        if (!len) break;
        dec.Put(buf, len);
        while (dec.Get(&c)) out.push_back(c);
    }
    return !dec.Lost() && out == in;
}


// the other end's stream broke, and it asks for a start: from there on byte for byte what is written
static bool starts_again(int seed)
{
    telemetry_rnd_state = seed;
    tBytes in = telemetry(seed % 5, 8000);
    enc.Start(true);
    dec.Init();
    tBytes out, want;
    uint8_t buf[256];
    uint8_t c;
    size_t at = 0;
    enc.GetBuf(buf, 60);
    for (int f = 5 + rnd(20); f; f--) { // these are lost, but for the last ones that make no sense any more
        for (int n = rnd(200); n && enc.HasRoom(); n--) enc.Put(in[at++]);
        if (rnd(2)) enc.GetBuf(buf, 60);
    }
    enc.Restart();
    enc.Restart(); // asked again before it is on its way
    size_t from = at;
    for (int f = 0; f < 200; f++) {
        for (int n = rnd(100); n && enc.HasRoom() && at < in.size(); n--) enc.Put(in[at++]);
        uint8_t len = enc.GetBuf(buf, 60);
        if (len) dec.Put(buf, len);
        while (dec.Get(&c)) out.push_back(c);
    }
    want.assign(in.begin() + from, in.begin() + at);
    return at == in.size() && out == want;
}


// a start behind bytes that still make sense: none of either is lost
static bool start_in_between(int seed)
{
    telemetry_rnd_state = seed;
    tBytes in = telemetry(seed % 5, 9000);
    enc.Start(true);
    dec.Init();
    tBytes out;
    uint8_t buf[256];
    uint8_t c;
    size_t at = 0, start = 0;
    for (int f = 0; f < 3000 && out.size() < in.size(); f++) {
        for (int n = rnd(100); n && enc.HasRoom() && at < in.size(); n--) enc.Put(in[at++]);
        if (!rnd(12) && out.size() >= start) { // one at a time, as the stream asks for the other one's
            if (rnd(2)) enc.AskStart(); else enc.Restart(); // asked for by an end that can read it by now
            start = at + 1;
        }
        if (dec.HasSpace(60)) {
            uint8_t len = enc.GetBuf(buf, 60);
            if (len) dec.Put(buf, len);
        }
        for (int n = rnd(120); n && dec.Get(&c); n--) out.push_back(c);
    }
    return out == in;
}


static void All(void)
{
    char s[160];
    size_t air;
    printf("%d places, %d kinds\n", PLACES, KINDS);

    const char* names[] = { "MAVLink 2", "MAVLink 1", "MSP v1", "MSP v2", "all of them", "noise", "text", "broken messages",
                            "a ground station, MAVLink", "a ground station, MSP" };
    for (int kind = 0; kind < 10; kind++) {
        tBytes in = (kind < 5) ? telemetry(kind, 60000) : (kind == 5) ? noise(60000) : (kind == 6) ? text(60000) : (kind == 7) ? broken(60000) : from_ground(kind == 9, 60000);
        bool ok = true;
        for (int len_max : { 8, 9, 20, 60, 120, 240 }) ok = ok && there_and_back(in, len_max, true, &air);
        ok = ok && there_and_back(in, 120, false, &air);
        int percent = 100 * air / in.size();
        snprintf(s, sizeof(s), "%s: comes out as it went in, %d %% of its size", names[kind], percent);
        check(ok && percent <= ((kind < 5 && KINDS >= 32) ? 60 : (kind < 5 && KINDS >= 20) ? 85 : (kind == 6) ? 90 : (kind < 8) ? 105 : 40), s);
    }

    bool ok = true;
    for (int seed = 1; seed <= 200; seed++) ok = ok && starts_again(seed);
    check(ok, "a start asked for: all that is written after it is right");

    ok = true;
    for (int seed = 1; seed <= 200; seed++) ok = ok && start_in_between(seed);
    check(ok, "starts in the middle of the data lose nothing");

    enc.Start(true);
    dec.Init();
    enc.AskStart();
    uint8_t buf[64], c;
    uint8_t len = enc.GetBuf(buf, 60);
    dec.Put(buf, len);
    check(!dec.Get(&c) && !dec.Lost() && dec.Asked() && !dec.Asked(), "a question for a start gets there, once, with no data");
    check(enc.GetBuf(buf, 60) == 0, "nothing to send makes no payload");

    ok = true;
    for (int seed = 1; seed <= 200; seed++) ok = ok && with_trouble(seed);
    check(ok, "spoiled, lost and doubled frames: the stream is whole again once they end");
}

};


int main()
{
    // the two of stream_link.h, and one so small that places are taken over all the time
    tCoder<1536,32>::All();
    tCoder<512,20>::All();
    tCoder<256,4>::All();

    printf("%s\n", (failures) ? "FAILED" : "passed");
    return (failures) ? 1 : 0;
}
