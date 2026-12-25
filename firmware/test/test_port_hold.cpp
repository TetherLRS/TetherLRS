//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test for common/port_hold.h: a port slower than the link, and one nobody reads
//   see run_tests.sh
//*******************************************************

#include <cstdio>
#include "port_hold.h"


static int failures = 0;

static void check(bool ok, const char* what)
{
    printf("  %s %s\n", (ok) ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}


// a queue of 511 bytes that the port empties at so many bytes a second, and frames that fill it whenever they may
static void run(int frame_ms, int data_max, int port_bytes_s, bool reads, int seconds, int* lost, int* out)
{
    tPortHold hold;
    hold.Init();
    int queue = 0;
    *lost = *out = 0;
    bool held = false;
    for (int t = 0; t < seconds * 1000; t += frame_ms) {
        int gone = (reads) ? port_bytes_s * frame_ms / 1000 : 0;
        if (gone > queue) gone = queue;
        queue -= gone;
        *out += gone;
        if (!held) {
            if (queue + data_max <= 511) queue += data_max; else *lost += data_max;
        }
        held = hold.Update(511 - queue, data_max, frame_ms);
    }
}


int main()
{
    int lost, out;
    const struct { int frame_ms, data_max, port; } c[] = {
        { 6, 240, 5760 }, { 6, 240, 11520 }, { 20, 246, 960 }, { 53, 246, 960 }, { 560, 246, 960 }, { 9, 120, 1920 } };
    for (auto& k : c) {
        run(k.frame_ms, k.data_max, k.port, true, 60, &lost, &out);
        int most = 1000 * k.data_max / k.frame_ms;
        if (most > k.port) most = k.port;
        char s[120];
        snprintf(s, sizeof(s), "%d ms, %d bytes, a port of %d bytes/s: %d lost, %d bytes/s out", k.frame_ms, k.data_max, k.port, lost, out / 60);
        check(!lost && out / 60 > most * 9 / 10, s);
    }

    // nobody reads: the data does not wait for ever
    run(6, 240, 11520, false, 10, &lost, &out);
    check(lost > 9 * 1000 / 6 * 240, "a port that takes nothing: what comes is lost, nothing waits");

    // and when somebody does again
    tPortHold hold;
    hold.Init();
    for (int i = 0; i < 200; i++) hold.Update(100, 240, 6);
    check(!hold.Update(100, 240, 6), "dead");
    check(hold.Update(130, 240, 6), "it moves: the data waits again");
    check(!hold.Update(300, 240, 6), "room: go on");

    printf((failures) ? "%d FAILED\n" : "ok\n", failures);
    return (failures) ? 1 : 0;
}
