//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the link's statistics (src/common/link_stats.h): an LQ never passes 100, whatever counts more than once a
// cycle, and never says 0 with a link; the share of fresh frames, which decides how often old data is sent again.
// Run with test/run_tests.sh.
#include <cstdio>
#include <cstdint>
#define DEVICE_IS_TRANSMITTER
#include "link_stats.h"

static bool is_connected = true;
bool connected(void) { return is_connected; }

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-76s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

int main(void)
{
    tStatsLQ lq;
    lq.Init(50);

    for (int i = 0; i < 45; i++) lq.Inc();
    lq.Update1Hz();
    check("45 frames of 50: 90", lq.GetLQ() == 90);

    for (int i = 0; i < 100; i++) lq.Inc(); // two lanes counted each
    lq.Update1Hz();
    check("100 counts in a second of 50 frames: 100, not 200 (72 in 7 bits)", lq.GetLQ() == 100);

    for (int i = 0; i < 200; i++) lq.Inc(); // four receivers
    lq.Update1Hz();
    check("200 counts: 100, not 400 (144 in a byte)", lq.GetLQ() == 100);

    lq.Update1Hz();
    check("nothing: 0", lq.GetLQ() == 0);

    static tStats stats;
    stats.Init(50, 20);
    stats.Update1Hz();
    check("connected, nothing heard in the last second: 1, a 0 says no link", stats.GetLQ_serial() == 1);
    is_connected = false;
    check("not connected: 0", stats.GetLQ_serial() == 0);
    is_connected = true;
    stats.JustConnected();
    check("just connected: 100, the second is not a whole one", stats.GetLQ_serial() == 100 && stats.GetReceivedLQ_link() == 100);
    stats.Update1Hz(); stats.Update1Hz();
    check("two seconds later what was counted", stats.GetLQ_serial() == 1);

    check("the fresh frames start at half", stats.FreshFrames() == 500);
    for (int i = 0; i < 1000; i++) stats.FrameSent(true);
    check("every frame new: near 1000 of 1000", stats.FreshFrames() >= 990 && stats.FreshFrames() <= 1000);
    for (int i = 0; i < 1000; i++) stats.FrameSent(i % 4 != 0);
    check("one of four sent again: about 750", stats.FreshFrames() > 735 && stats.FreshFrames() < 765);
    for (int i = 0; i < 1000; i++) stats.FrameSent(false);
    check("none new: near 0", stats.FreshFrames() >= 0 && stats.FreshFrames() <= 10);

    stats.bytes_received.Add(300); stats.Update1Hz();
    stats.bytes_received.Add(200); stats.Update1Hz();
    check("bytes: the last second's, and all of them", stats.bytes_received.GetBytesPerSec() == 200 && stats.bytes_received.GetTotal() == 500);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
