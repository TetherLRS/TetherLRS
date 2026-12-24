//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of Tx Ser Baudrate = auto (src/common/serial_auto.h) on a serial line made bit by bit: what the port reads
// from devices at each speed, how soon it has theirs, and that it stays there. Run with test/run_tests.sh.
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <vector>
#include "serial_auto.h"

static int fails = 0;
static void check(bool ok, const char* name)
{
    printf("%-100s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static double uniform(double a, double b) { return a + (b - a) * rand() / RAND_MAX; }

struct tByte { double t; uint8_t c; }; // s, the start bit


// a line with a device on it, and the port, whose clocks are off by up to 1.5 %
struct tLine
{
    std::vector<tByte> bytes;
    double bit; // s, the device's
    double sample = 0.55, clock = 1.0; // where in a bit the port looks, and its crystal
    size_t i = 0;
    double from = 0;

    bool level(size_t k, double t)
    {
        while (k + 1 < bytes.size() && bytes[k + 1].t <= t) k++;
        if (k >= bytes.size() || t < bytes[k].t) return true;
        int b = (t - bytes[k].t) / bit;
        return (b == 0) ? false : (b > 8) ? true : (bytes[k].c >> (b - 1)) & 1;
    }

    // what the port at this speed read up to t
    void read(double t, uint32_t baud, int* num, bool* bad)
    {
        double rx_bit = clock / baud;
        while (i < bytes.size()) {
            double start = -1;
            for (int k = 0; k <= 8 && start < 0; k++) {
                bool before = (k == 0) ? true : (k == 1) ? false : (bytes[i].c >> (k - 2)) & 1;
                bool after = (k == 0) ? false : (bytes[i].c >> (k - 1)) & 1;
                double edge = bytes[i].t + k * bit;
                if (before && !after && edge >= from) start = edge;
            }
            if (start < 0) { i++; continue; }
            double stop = start + (9 + sample) * rx_bit;
            if (stop > t) return;
            if (level(i, start + sample * rx_bit)) { from = start + sample * rx_bit; continue; } // a spike, no start bit
            from = stop;
            (*num)++;
            if (!level(i, stop)) *bad = true;
        }
    }

    void send(double t, const std::vector<uint8_t>& data)
    {
        if (bytes.size()) t = std::max(t, bytes.back().t + 10 * bit);
        for (uint8_t c : data) { bytes.push_back({ t, c }); t += 10 * bit; }
    }
};


static uint16_t crc(const std::vector<uint8_t>& b, uint8_t extra)
{
    uint16_t c = 0xFFFF;
    for (size_t i = 1; i <= b.size(); i++) {
        uint8_t t = ((i < b.size()) ? b[i] : extra) ^ (c & 0xFF);
        t ^= t << 4;
        c = (c >> 8) ^ (t << 8) ^ (t << 3) ^ (t >> 4);
    }
    return c;
}

static std::vector<uint8_t> heartbeat(uint8_t seq, bool v2) // as QGroundControl sends it
{
    std::vector<uint8_t> f = (v2) ? std::vector<uint8_t>{ 0xFD, 9, 0, 0, seq, 255, 190, 0, 0, 0 } : std::vector<uint8_t>{ 0xFE, 9, seq, 255, 190, 0 };
    f.insert(f.end(), { 0, 0, 0, 0, 6, 8, 0, 4, 3 });
    uint16_t c = crc(f, 50);
    f.push_back(c); f.push_back(c >> 8);
    return f;
}

static std::vector<uint8_t> speed_call(void) // SPEED_CALL in tool/src/lib/device/tx.ts
{
    const char* hex = "596db04537a874d3d4c7f038e73b683d9bf1573a2626855fdcebdf0bbc12f94bd8301e797e4bf23bda6f67a68b84b256bddcdda5795815da084ce5a10bb3bb4c";
    std::vector<uint8_t> f;
    for (unsigned int c; sscanf(hex, "%2x", &c) == 1; hex += 2) f.push_back(c);
    return f;
}

static std::vector<uint8_t> random_bytes(int num)
{
    std::vector<uint8_t> f;
    while (num--) f.push_back((rand() % 3) ? rand() : 0);
    return f;
}


// ms until the port had the device's speed for good, -1: not within the time
static int run(tSerialAuto* port, tLine* line, uint32_t baud, int ms_num, int* changes)
{
    int right = -1;
    *changes = 0;
    line->sample = uniform(0.5, 0.62);
    line->clock = uniform(0.985, 1.015);
    for (int ms = 1; ms <= ms_num; ms++) {
        int num = 0;
        bool bad = false;
        line->read(ms / 1000.0, port->Baud(), &num, &bad);
        if (port->Tick_ms(num, bad)) { (*changes)++; line->from = ms / 1000.0; right = -1; }
        if (port->Baud() == baud && right < 0) right = ms;
    }
    return right;
}


static const uint32_t bauds[] = { 57600, 115200, 230400 };

// devices of each speed after one another, each: how long it took
static void after_each_other(const char* what, int kind, int ms_max)
{
    // MAVLink 1's shorter heartbeats at 230400, with nothing else, can look whole at 115200 with some clocks
    int num = (kind == 3) ? 2 : 3;
    for (int from = 0; from < num; from++) {
        for (int to = 0; to < num; to++) {
            int most = 0, sum = 0, never = 0, moved = 0;
            const int NUM = (kind == 1) ? 40 : (kind == 4) ? 400 : 100;
            for (int k = 0; k < NUM; k++) {
                tSerialAuto port;
                int right = 0, changes = 0;
                for (int d = 0; d < 2; d++) {
                    uint32_t baud = bauds[(d) ? to : from];
                    tLine line;
                    line.bit = 1.0 / baud;
                    if (kind == 0 || kind == 3) for (int i = 0; i < 30; i++) line.send(1.0 * i + uniform(0.5, 0.52), heartbeat(rand(), kind == 0));
                    if (kind == 1) line.send(uniform(0, 0.01), random_bytes(baud / 10 / 2)); // no gap for 0.5 s
                    if (kind == 2) for (int i = 0; i < 60; i++) line.send(0.03 * i + uniform(0, 0.02), random_bytes(1 + rand() % 60));
                    if (kind == 4 && d) for (int i = 0; i < 4; i++) line.send(0.05 * i + uniform(0.001, 0.02), speed_call());
                    if (kind == 4 && !d) line.send(0.001, random_bytes(baud / 10 / 5)); // whoever was there before
                    right = run(&port, &line, baud, (kind == 0 || kind == 3) ? 30000 : (kind == 1) ? 500 : (kind == 4) ? 250 : 2000, &changes);
                    if (right < 0) never++;
                }
                if (from == to) moved += changes;
                most = std::max(most, right); sum += right;
            }
            char s[160];
            snprintf(s, sizeof(s), "%s, %6u after %6u: %5d ms on average, %5d at most, %d never", what, bauds[to], bauds[from], sum / NUM, most, never);
            check(!never && most <= ((from == to) ? 1 : ms_max) && !moved, s);
        }
    }
}


int main(void)
{
    after_each_other("a MAVLink 2 heartbeat a second", 0, 8000);
    after_each_other("a MAVLink 1 heartbeat a second", 3, 20000);
    after_each_other("data without a gap", 1, 200);
    after_each_other("messages", 2, 1000);
    after_each_other("the app's call before its +++", 4, 220);

    tSerialAuto port;
    check(port.Baud() == 115200, "115200 from the start");
    for (int i = 0; i < 100000; i++) port.Tick_ms(0, false);
    check(port.Baud() == 115200, "and as long as nothing comes");
    port.Tick_ms(1, true);
    for (int i = 0; i < 4000; i++) port.Tick_ms(0, false);
    port.Tick_ms(1, true);
    check(port.Baud() == 115200, "two spikes far apart change nothing");
    port.Tick_ms(1, true);
    check(port.Baud() == 57600, "two next to each other do");
    for (int i = 0; i < 2900; i++) port.Tick_ms(0, false);
    check(port.Baud() == 57600, "the next speed is kept for the next heartbeat");
    for (int i = 0; i < 200; i++) port.Tick_ms(0, false);
    check(port.Baud() == 115200, "but not if nothing comes at all");
    for (int i = 0; i < 10; i++) { port.Tick_ms(11, false); port.Tick_ms(1, (i % 4) == 0); port.Tick_ms(11, false); port.Tick_ms(11, false); }
    check(port.Baud() == 115200, "a bad byte now and then among good ones changes nothing");

    printf("%s\n", (fails) ? "FAILED" : "all passed");
    return (fails) ? 1 : 0;
}
