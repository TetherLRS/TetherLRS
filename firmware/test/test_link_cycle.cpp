//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the link's cycle: the sharing of the air (src/common/share.h), the ARQ (arq.h) and what is sent next
// (link_sender.h), as the main loops of both ends drive them, over a channel that loses frames both ways. Checks that
// the two frames of a cycle never overlap, that transparent data arrives whole and in order, how much gets through and
// how long it takes. Run with test/run_tests.sh.
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <deque>
#include <vector>
#include <initializer_list>
#define LINK_LANE_NUM 2
#include "../src/common/link_sender.h"
#include "../src/common/share.h"
#include "../src/common/bond.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-100s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static bool lost(int percent) { return rand() % 100 < percent; }

struct tByte { uint8_t v; int cycle; };

struct tAir // a frame on air
{
    bool empty;
    uint8_t len, seq, ack, queued, data_len;
    uint8_t data[FRAME_DATA_MAX];
};

struct tEnd
{
    tLinkSender out;
    tArqReceiver in;
    std::deque<tByte> queue; // its serial port
    uint8_t next = 0; // of the bytes it makes
    uint8_t want = 0; // of the bytes it gets
    long got = 0, wrong = 0;
    void Make(int n, int cycle) { while (n-- > 0) queue.push_back({ next++, cycle }); }
};

static tEnd* fetching;
static uint8_t fetch(uint8_t* const data, uint8_t len_max)
{
    uint8_t n = 0;
    while (n < len_max && !fetching->queue.empty()) { data[n++] = fetching->queue.front().v; fetching->queue.pop_front(); }
    return n;
}

struct tLink
{
    tEnd tx, rx;
    tShareTx share_tx;
    tShareRx share_rx;
    tShareConf conf;
    int cycle = 0;
    int overlaps = 0, blocked = 0, talked_over = 0;
    long air = 0;
    tAir up_last;
    bool rx_heard = false, tx_heard = false;

    void Init(tShareConf c)
    {
        conf = c;
        share_tx.Init(c); share_rx.Init(c);
        tx.out.Init(); rx.out.Init(); tx.in.Init(); rx.in.Init();
    }

    void Take(tEnd& e, const tAir& f)
    {
        if (f.empty || !e.in.Payload(f.seq)) return;
        for (int i = 0; i < f.data_len; i++) { if (f.data[i] != e.want) e.wrong++; e.want = f.data[i] + 1; e.got++; }
    }

    // a cycle: the ground's frame, the receiver's answer
    void Cycle(int loss_down, int loss_up)
    {
        cycle++;
        // ground
        fetching = &tx;
        tx.out.Load(false, share_tx.Limit() - conf.empty, fetch);
        tAir d = {};
        d.empty = !tx.out.Pending(0);
        d.ack = tx.in.seq;
        if (!d.empty) { d.seq = tx.out.arq[0].seq; d.data_len = tx.out.Len(0); memcpy(d.data, tx.out.Data(0), d.data_len); tx.out.Sent(0); }
        d.len = conf.empty + d.data_len;
        air += d.len;
        if (d.len > conf.half && !share_rx.GroundLong()) talked_over++; // the receiver would answer into it
        bool heard = !lost(loss_down);
        // receiver
        int t_answer; // in bytes of air time from the cycle's start
        if (heard) {
            share_rx.Heard(d.len);
            rx.out.Answer(0, rx.out.arq[0].Has(d.ack));
            Take(rx, d);
            t_answer = d.len;
        } else {
            share_rx.Missed();
            rx.out.NoAnswer(0);
            t_answer = (share_rx.GroundLong()) ? share_rx.Conf().cap : conf.half;
        }
        fetching = &rx;
        rx.out.Load(false, share_rx.Limit() - conf.empty, fetch);
        tAir u = {};
        u.ack = rx.in.seq;
        bool pending = rx.out.Pending(0);
        bool fits = pending && rx.out.Fits(0, share_rx.Room() - conf.empty);
        u.empty = !fits;
        int queued;
        if (fits) {
            u.seq = rx.out.arq[0].seq; u.data_len = rx.out.Len(0); memcpy(u.data, rx.out.Data(0), u.data_len);
            rx.out.Sent(0);
            queued = rx.queue.size();
        } else if (pending) {
            queued = rx.out.Len(0); blocked++;
        } else {
            queued = std::min<int>(rx.queue.size(), conf.half - conf.empty);
        }
        u.queued = std::min(31, (queued + FRAME_QUEUED_UNIT - 1) / FRAME_QUEUED_UNIT);
        share_rx.Told(u.queued * FRAME_QUEUED_UNIT);
        u.len = conf.empty + u.data_len;
        air += u.len;
        if (t_answer + u.len > conf.sum) overlaps++;
        if (!lost(loss_up)) {
            share_tx.Heard(u.empty && u.queued, u.queued * FRAME_QUEUED_UNIT, !u.empty);
            tx.out.Answer(0, tx.out.arq[0].Has(u.ack));
            Take(tx, u);
        } else {
            share_tx.Missed();
            tx.out.NoAnswer(0);
        }
    }
};

struct tCase { const char* name; tShareConf conf; int down, up; int min_down, min_up; }; // bytes a cycle, 0: none waiting

int main(void)
{
    char s[160];
    const tShareConf LORA = { 182, 91, 173, 9 }, MAX = { 182, 91, 173, 25 }, FLRC = { 220, 110, 127, 9 }, HALF = { 182, 91, 91, 9 };

    // how much gets through on a clean link, and with losses that nothing is lost, doubled or overlapping
    const tCase cases[] = {
        { "both ways full", LORA, 500, 500, 81, 81 },
        { "down only", LORA, 500, 0, 163, 0 },
        { "up only", LORA, 0, 500, 0, 163 },
        { "down full, a little up", LORA, 500, 20, 130, 19 },
        { "up full, a little down", LORA, 20, 500, 19, 130 },
        { "privacy max, up only", MAX, 0, 500, 0, 131 },
        { "FLRC, both ways full", FLRC, 500, 500, 100, 100 },
        { "FLRC, up only", FLRC, 0, 500, 0, 117 },
        { "half and half links, up only", HALF, 0, 500, 0, 81 },
    };
    for (const tCase& c : cases) for (int loss : { 0, 1, 10, 30, 60 }) {
        srand(7);
        tLink l;
        l.Init(c.conf);
        const int N = 20000;
        for (int i = 0; i < N; i++) {
            if (c.down) l.tx.Make((l.tx.queue.size() < 1000) ? c.down : 0, i);
            if (c.up) l.rx.Make((l.rx.queue.size() < 1000) ? c.up : 0, i);
            l.Cycle(loss, loss);
        }
        double down = (double)l.rx.got / N, up = (double)l.tx.got / N;
        bool ok = !l.overlaps && !l.talked_over && !l.rx.wrong && !l.tx.wrong;
        if (loss == 0) ok = ok && down >= std::min(c.min_down, c.down) - 0.5 && up >= std::min(c.min_up, c.up) - 0.5;
        // with losses: at least what half frames, sent again until they arrive and are acked, would bring
        double p = (1 - loss / 100.0) * (1 - loss / 100.0);
        double half = c.conf.half - c.conf.empty;
        if (loss && c.down) ok = ok && down >= 0.9 * std::min<double>(c.down, half * p);
        if (loss && c.up) ok = ok && up >= 0.9 * std::min<double>(c.up, half * p);
        snprintf(s, sizeof(s), "%s, %d %% lost: %.1f down, %.1f up bytes a cycle", c.name, loss, down, up);
        check(s, ok);
    }

    // a light load: how many cycles a byte waits, and the time in the air
    for (int loss : { 0, 10, 30 }) {
        srand(11);
        tLink l;
        l.Init(LORA);
        const int N = 20000;
        size_t q_max = 0;
        long backlog = 0;
        for (int i = 0; i < N; i++) {
            if (i % 5 == 0) { l.tx.Make(30, i); l.rx.Make(60, i); }
            l.Cycle(loss, loss);
            q_max = std::max(q_max, l.rx.queue.size());
            backlog += l.rx.queue.size();
        }
        snprintf(s, sizeof(s), "light load, %d %% lost: %.0f %% of the air used, %.1f bytes waiting on average", loss, 100.0 * l.air / N / 182, (double)backlog / N);
        check(s, !l.overlaps && !l.talked_over && !l.rx.wrong && !l.tx.wrong && l.tx.queue.size() < 200 && l.rx.queue.size() < 400);
    }

    // data that starts on one side while the other fills the air: it goes in the next cycles
    {
        srand(3);
        int worst = 0;
        for (int loss : { 0, 10 }) for (int rep = 0; rep < 200; rep++) {
            tLink l;
            l.Init(LORA);
            for (int i = 0; i < 40 + rep % 7; i++) { l.rx.Make((l.rx.queue.size() < 1000) ? 500 : 0, i); l.Cycle(loss, loss); }
            l.tx.Make(40, 0);
            int n = 0;
            while (l.rx.got < 40 && n < 100) { l.rx.Make((l.rx.queue.size() < 1000) ? 500 : 0, 0); l.Cycle(loss, loss); n++; }
            if (loss == 0) worst = std::max(worst, n); else if (n >= 60) worst = 100;
        }
        snprintf(s, sizeof(s), "down data beside a full uplink arrives within %d cycles, and with losses always", worst);
        check(s, worst <= 2);
    }

    // a small message of the receiver now and then, the ground's data fills the rest: it goes in the cycle it comes in. When
    // the receiver has had nothing for long, the ground has it all
    {
        srand(4);
        tLink l;
        l.Init(LORA);
        int late = 0, n = 0;
        auto cycle = [&] { l.tx.Make((l.tx.queue.size() < 1000) ? 500 : 0, 0); l.Cycle(0, 0); };
        for (int i = 0; i < 20; i++) cycle();
        for (int rep = 0; rep < 200; rep++) {
            for (int i = 0; i < 2 + rand() % 40; i++) cycle();
            int got = l.tx.got;
            l.rx.Make(30, 0);
            cycle();
            if (rep) { n++; if (l.tx.got < got + 30) late++; }
        }
        for (int i = 0; i < 2 * SHARE_SMALL_CYCLES; i++) cycle();
        int got = l.rx.got;
        for (int i = 0; i < 100; i++) cycle();
        snprintf(s, sizeof(s), "up data now and then beside a full downlink: %d of %d messages a cycle late, then %d bytes a cycle down", late, n, (int)(l.rx.got - got) / 100);
        check(s, !late && !l.overlaps && !l.talked_over && (l.rx.got - got) / 100 >= 163);
    }

    // one end stops hearing for a while: no overlap, and all of it arrives after
    {
        srand(5);
        bool ok = true;
        for (int rep = 0; rep < 300 && ok; rep++) {
            tLink l;
            l.Init(LORA);
            int from = 20 + rand() % 40, n = 1 + rand() % 12, way = rand() % 3;
            for (int i = 0; i < 200; i++) {
                if (i < 120) { l.tx.Make(rand() % 200, i); l.rx.Make(rand() % 200, i); }
                bool out = (i >= from && i < from + n);
                l.Cycle((out && way != 1) ? 100 : 0, (out && way != 0) ? 100 : 0);
            }
            for (int i = 0; i < 400; i++) l.Cycle(0, 0);
            ok = !l.overlaps && !l.talked_over && !l.rx.wrong && !l.tx.wrong && l.tx.queue.empty() && l.rx.queue.empty() && !l.tx.out.Pending(0) && !l.rx.out.Pending(0);
        }
        check("an end that hears nothing for up to 12 cycles: nothing lost, everything sent after", ok);
    }

    // a payload that is given up: the next one is not taken for arrived by the ack of an older one
    {
        srand(9);
        tArqSender a; tArqReceiver b;
        a.Init(); b.Init();
        a.SetTries(3);
        long sent = 0, false_acks = 0, arrived = 0;
        int in_flight = -1, last_in = -1;
        for (int i = 0; i < 200000; i++) {
            if (a.Free()) { a.Take(); in_flight = sent++; }
            a.Sent();
            if (!lost(40)) { if (b.Payload(a.seq)) arrived++; last_in = in_flight; }
            if (!lost(40)) { bool has = a.Has(b.seq); if (has && last_in != in_flight) false_acks++; a.Answer(has); } else a.NoAnswer();
        }
        snprintf(s, sizeof(s), "3 tries, 40 %% lost each way: %.1f %% arrive, %ld acks for a payload that did not", 100.0 * arrived / sent, false_acks);
        check(s, false_acks == 0 && arrived > 0.9 * sent);
    }

    // an end starts again and the other one does not notice: the next payload is a new one for it, whatever number comes
    {
        bool ok = true;
        for (int n = 0; n < 2 * (ARQ_SEQ_MASK + 1); n++) {
            tLinkSender out; out.Init();
            tArqReceiver in; in.Init();
            tEnd e; fetching = &e;
            for (int i = 0; i < n; i++) {
                e.Make(10, 0);
                out.Load(false, 82, fetch);
                in.Payload(out.arq[0].seq, true);
                out.Answer(0, out.arq[0].Has(in.seq));
                out.SkipIdle(in.seq);
                if (out.arq[0].seq != in.seq) ok = false; // nothing to skip as long as they agree
            }
            in.Init();
            out.Answer(0, out.arq[0].Has(in.seq));
            out.SkipIdle(in.seq);
            e.Make(10, 0);
            out.Load(false, 82, fetch);
            if (out.arq[0].Has(in.seq) || !in.Payload(out.arq[0].seq, true) || !out.arq[0].Has(in.seq)) ok = false;
        }
        check("the other end starts again unnoticed: the next payload counts for it, whatever its number", ok);
    }

    // nothing newer to send: a payload is not given up
    {
        tLinkSender out; out.Init(); out.SetTries(2);
        tEnd e; fetching = &e;
        e.Make(10, 0);
        out.Load(false, 82, fetch);
        bool ok = true;
        for (int i = 0; i < 20; i++) { out.Sent(0); out.NoAnswer(0); out.Load(false, 82, fetch); ok = ok && out.Pending(0) && out.arq[0].seq == 1; }
        e.Make(10, 0);
        out.Load(false, 82, fetch);
        check("a payload out of tries goes on until there is newer data", ok && out.arq[0].seq == 2);
    }

    // bonded radios: a link change is asked for again at once, also when only lane B's frame beside it was lost
    {
        tLinkSender out; out.Init(); out.SetTries(ARQ_TRIES_SHARED);
        tEnd e; fetching = &e;
        out.LoadCmd(true, 3);
        out.Sent(0); out.Sent(1);
        out.Answer(0, true); out.NoAnswer(1);
        check("a command does not wait for the empty payload beside the last one, data does", out.Free(true, true) && !out.Free(true));
        out.Answer(1, true);
        e.Make(100, 0);
        out.Load(true, 82, fetch);
        out.Sent(0); out.Sent(1);
        out.Answer(0, true); out.NoAnswer(1);
        check("  but it waits for lane B's data", out.Len(1) && !out.Free(true, true));
    }

    // one that does not arrive is cut, in order, and the next ones are short too until some arrive
    {
        tLinkSender out; out.Init(); out.SetTries(ARQ_TRIES_FOREVER); out.SetCut(true);
        tEnd e; fetching = &e;
        e.Make(200, 0);
        std::vector<uint8_t> all, in;
        for (auto& b : e.queue) all.push_back(b.v);
        std::vector<int> lens;
        out.Load(false, 82, fetch);
        for (int i = 0; i < 40 && out.Pending(0); i++) {
            out.Sent(0);
            bool has = (out.Len(0) <= 25 || i >= 20);
            if (has) { in.insert(in.end(), out.Data(0), out.Data(0) + out.Len(0)); lens.push_back(out.Len(0)); }
            out.Answer(0, has);
            out.Load(false, 82, fetch);
        }
        check("a payload of 82 that does not arrive: cut until it does", in == all && lens.size() > 4 && lens[0] == 24 && *std::max_element(lens.begin(), lens.end()) > 40);

        out.Init();
        e.Make(82, 0);
        out.Load(false, 82, fetch);
        for (int i = 0; i < 20; i++) { out.Sent(0); if (i % 5) out.NoAnswer(0); else out.Answer(0, false); }
        check("  never where several receivers wait for it", out.Len(0) == 82);
    }

    // bonded radios: two lanes that become one frame and lanes again, at random and with losses. The ground end says when: it
    // sends, or receives. The frames may be shorter after it
    for (int leads : { 1, 0 }) for (int shorter : { 0, 1 }) for (int lost_long : { 20, 90 }) { // of the frames with more than 40 bytes
        srand(13);
        static std::deque<uint8_t> in;
        struct R { static void emit(uint8_t* const d, uint8_t n, bool) { for (int i = 0; i < n; i++) in.push_back(d[i]); } };
        tLinkSender out; out.Init(); out.SetTries(ARQ_TRIES_FOREVER); out.SetCut(true);
        tArqReceiver rarq[2]; rarq[0].Init(); rarq[1].Init();
        tBondReorder order; order.Init(R::emit);
        tEnd e; fetching = &e;
        bool single = false, single_rx = false;
        long got = 0, wrong = 0, moved = 0, waited = 0;
        int well = 0;
        uint8_t want = 0;
        for (int i = 0; i < 60000; i++) {
            auto turn = [&](void) { // the sender goes along
                single = !single;
                if (single) out.ToSingle(); else out.ToLanes();
                if (out.Left()) moved++;
            };
            auto turn_rx = [&](void) {
                single_rx = !single_rx;
                if (single_rx) order.GiveUp(&rarq[1]); else rarq[1] = rarq[0];
            };
            // to one frame at any time, to the lanes after some good cycles in a row
            if (single == single_rx && ((single) ? well >= 8 : rand() % 30 == 0)) {
                well = 0;
                if (leads) turn(); else turn_rx();
            }
            well = (single && single_rx) ? well + 1 : 0;
            if (!leads) { // no frame of its own before it has heard the ground end, which tells what arrived so far
                if (lost(20)) { out.NoAnswer(0); out.NoAnswer(1); well = 0; continue; }
                if (single != single_rx) turn();
                if (single) out.Answer(1, out.arq[1].Has(rarq[1].seq));
                out.Answer(0, out.arq[0].Has(rarq[0].seq));
                if (!single) out.Answer(1, out.arq[1].Has(rarq[1].seq));
            }
            int room = (shorter && single) ? 41 : 82;
            out.SetRoom(room);
            if (e.queue.size() < 500) e.Make(rand() % 300, i);
            out.Load(!single, room, fetch);
            for (int l = 0; l < (single ? 1 : 2); l++) {
                bool pend = out.Pending(l);
                if (pend && !out.Fits(l, room)) { waited++; pend = false; } // for the next answer, and is cut
                if (pend) out.Sent(l);
                if (lost((pend && out.Len(l) > 40) ? lost_long : 20)) continue;
                if (single != single_rx) turn_rx();
                if (pend && rarq[l].Payload(out.arq[l].seq)) order.Accepted(l, out.arq[l].seq, out.Data(l), out.Len(l), false);
            }
            // an answer comes on each lane with that lane's ack, lane B's an old one until the lanes were heard again; as
            // one frame it has lane B's in the link header
            if (leads) {
                if (!lost(20)) out.Answer(0, out.arq[0].Has(rarq[0].seq)); else { out.NoAnswer(0); well = 0; }
                if (!lost(20) && single == single_rx) out.Answer(1, out.arq[1].Has(rarq[1].seq)); else out.NoAnswer(1);
            }
            while (!in.empty()) { if (in.front() != want) wrong++; want = in.front() + 1; in.pop_front(); got++; }
        }
        snprintf(s, sizeof(s), "lanes and one frame in turns, %s, 20 %% lost, %d of long ones%s: %ld bytes, %ld wrong, %ld moved to lane A, %ld waited",
                 (leads) ? "out" : "in", lost_long, (shorter) ? ", half the room" : "", got, wrong, moved, waited);
        check(s, wrong == 0 && got > 60000L * ((lost_long > 20) ? 7 : 40) && moved > 50);
    }

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
