//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of how much the autopilot is told to send (src/rx/flow_control.h): an ArduPilot and a PX4 which heed txbuf
// as their code does, and a link which takes so many bytes a frame.
// Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "../src/rx/flow_control.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

enum { DATA_LEN = 60, FRAME_MS = 20, SECONDS = 120 };

struct tAutopilot
{
    bool px4;
    double bytes_s = 500; // of its telemetry
    bool params = true;

    void Told(uint8_t txbuf)
    {
        params = (txbuf >= 50);
        if (px4) {
            if (txbuf < 25) bytes_s *= 0.8; else if (txbuf < 35) bytes_s *= 0.975; else if (txbuf > 50) bytes_s *= 1.025;
        } else { // it changes the time between its messages
            double ms = 40000 / bytes_s;
            if (txbuf < 20) ms += 24; else if (txbuf < 50) ms += 8; else if (txbuf > 95) ms -= 4; else if (txbuf > 90) ms -= 2;
            bytes_s = 40000 / ((ms < 5) ? 5 : ms);
        }
    }
};

struct tResult { int use_percent; uint32_t waited_most; uint32_t params_left; int told; };

static tResult fly(bool px4, uint16_t fresh_1000, uint32_t params) // the parameters are asked for after 40 s
{
    tAutopilot ap = { px4 };
    tRxFlowControl flow;
    flow.Init(0);
    tResult r = {};
    double due = 0;
    uint32_t waiting = 0, sent = 0;
    for (uint32_t ms = 1; ms <= SECONDS * 1000; ms++) {
        due += ap.bytes_s / 1000;
        if (due >= 40) { due -= 40; waiting += 40; }
        if (ms > 40000 && params && ap.params && !(ms % 5)) { waiting += 37; params = (params > 37) ? params - 37 : 0; }
        if (!(ms % FRAME_MS) && (ms / FRAME_MS * 377) % 1000 < fresh_1000) {
            uint32_t len = (waiting < DATA_LEN) ? waiting : DATA_LEN;
            waiting -= len;
            flow.Sent(len);
            if (ms > SECONDS * 500) sent += len;
        }
        uint8_t txbuf;
        if (flow.Do(ms, (px4) ? &flow_px4 : &flow_ardupilot, waiting, DATA_LEN, FRAME_MS, fresh_1000, &txbuf)) { ap.Told(txbuf); r.told++; }
        if (waiting > r.waited_most) r.waited_most = waiting;
    }
    r.use_percent = 100.0 * sent * 1000 / fresh_1000 / (SECONDS / 2 * DATA_LEN * 1000 / FRAME_MS);
    r.params_left = params;
    return r;
}

int main(void)
{
    char s[160];
    for (bool px4 : { false, true }) for (uint16_t fresh : { 1000, 700 }) {
        tResult r = fly(px4, fresh, 0);
        snprintf(s, sizeof(s), "%s, %u %% of the frames arrive: the link is used to %d %%, %u bytes wait at most", (px4) ? "PX4" : "ArduPilot", fresh / 10, r.use_percent, (unsigned)r.waited_most);
        check(s, r.use_percent >= 70 && r.use_percent <= 90 && r.waited_most < 700);
        r = fly(px4, fresh, 40000);
        snprintf(s, sizeof(s), "  with 40000 bytes of parameters: %u left, %u bytes wait at most", (unsigned)r.params_left, (unsigned)r.waited_most);
        check(s, r.params_left == 0 && r.waited_most < 2048);
    }

    tRxFlowControl flow;
    flow.Init(0);
    uint8_t txbuf = 0;
    int told = 0;
    for (uint32_t ms = 1; ms <= 10000; ms++) if (flow.Idle(ms, &txbuf)) told++;
    check("without a link once a second, and to change nothing", told == 10 && txbuf == 50);

    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
