//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the resending in transparent mode (src/common/arq.h): two ends exchange numbered payloads over a channel
// that loses frames both ways, as the main loops drive them. Until the link drops nothing is lost, doubled or out of
// order; shared by several receivers or lanes a payload is given up after its tries, so a dead one stops nobody.
// Run with test/run_tests.sh.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <initializer_list>
#include "setup_types.h"
#include "arq.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-88s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

struct tEnd
{
    tTransmitArq tarq;
    tReceiveArq rarq;
    int payload = -1;    // in flight
    int next = 0;        // the next of its data
    int expect = 0;      // of the other's data
    int missing = 0, doubled = 0, got = 0;

    void Init(void) { tarq.Init(); rarq.Init(); }

    void Prepare(void) { if (tarq.GetFreshPayload()) payload = next++; }

    void Heard(tEnd& other)
    {
        tarq.AckReceived(other.rarq.AckSeqNo() & 0x01);
        rarq.Received(other.tarq.SeqNo() & 0x07);
        if (!rarq.AcceptPayload()) return;
        got++;
        if (other.payload < expect) doubled++;
        if (other.payload > expect) missing += other.payload - expect;
        expect = other.payload + 1;
    }

    void Missed(void) { tarq.FrameMissed(); rarq.FrameMissed(); }
};

static bool lost(int percent) { return rand() % 100 < percent; }

int main(void)
{
    char s[120];

    for (int up : { 0, 10, 50, 80 }) for (int down : { 0, 30, 80 }) {
        srand(1);
        tEnd tx, rx;
        tx.Init(); rx.Init();
        for (int i = 0; i < 20000; i++) {
            tx.tarq.SetRetryCntTransparent(false);
            rx.tarq.SetRetryCntTransparent(false);
            tx.Prepare();
            if (lost(up) && i) rx.Missed(); else rx.Heard(tx); // the first frame connects them
            rx.Prepare();
            if (lost(down) && i) tx.Missed(); else tx.Heard(rx);
        }
        snprintf(s, sizeof(s), "%2d %% lost up, %2d %% down: %5d and %5d payloads, each once and in order", up, down, rx.got, tx.got);
        check(s, rx.got > 100 && tx.got > 100 && !(rx.missing | rx.doubled | tx.missing | tx.doubled));
    }

    // the retries of the other modes over the same channel do lose payloads: what the transparent mode is for
    {
        srand(1);
        tEnd tx, rx;
        tx.Init(); rx.Init();
        for (int i = 0; i < 20000; i++) {
            tx.tarq.SetRetryCntAuto(1000, MODE_50HZ);
            rx.tarq.SetRetryCntAuto(1000, MODE_50HZ);
            tx.Prepare();
            if (lost(50) && i) rx.Missed(); else rx.Heard(tx);
            rx.Prepare();
            if (lost(50) && i) tx.Missed(); else tx.Heard(rx);
        }
        check("the same with the two retries of MAVLink: payloads are lost", rx.missing > 0 && tx.missing > 0);
    }

    // shared, the other end is gone but the link is still up through another
    {
        tTransmitArq tarq;
        tarq.Init();
        tarq.SetRetryCntTransparent(true);
        tarq.GetFreshPayload();
        tarq.AckReceived(tarq.SeqNo() & 0x01);
        tarq.GetFreshPayload();
        int tries = 1;
        for (tarq.FrameMissed(); !tarq.GetFreshPayload() && tries < 100; tarq.FrameMissed()) tries++;
        check("shared: given up after its tries, the others go on", tries == 1 + ARQ_RETRY_CNT_SHARED);
    }

    // the link drops with a payload in flight: the next connect starts with new data
    {
        tTransmitArq tarq;
        tarq.Init();
        tarq.SetRetryCntTransparent(false);
        tarq.GetFreshPayload();
        for (int i = 0; i < 100; i++) { tarq.FrameMissed(); tarq.GetFreshPayload(); }
        tarq.FrameMissed();
        bool held = !tarq.WouldAdvance();
        tarq.Disconnected();
        check("held for as long as the link is up, let go when it drops", held && tarq.GetFreshPayload());
    }

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
