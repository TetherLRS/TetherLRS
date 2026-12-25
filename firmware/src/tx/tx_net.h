//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Relay, the Tx's end: who has each turn of a cycle, see common/net.h
//*******************************************************
// Whom this end hears itself, and is heard by, is counted for each receiver. One with whom less than half of that goes well
// is hidden: it gets a cycle with help in every round, and the others one without. The one in between is the one whose
// weaker side is the strongest: how this end hears it, and how it and the hidden one hear each other, which the receivers
// tell in their frames. When it brings nothing the next best one has a try at once.
// A receiver that is lost goes along with the answers of the others, and is called through each of them in turn: one repeats
// the Tx's frame and the lost one has the next turn.
#ifndef TX_NET_H
#define TX_NET_H
#pragma once


#define NET_HIDDEN        115 // of 255 that went well: hidden below,
#define NET_DIRECT        180 // and above again without help
#define NET_DEAF          32 // nothing worth a turn without help
#define NET_HERE_CYCLES   24 // so long after its last frame a receiver is lost
#define NET_CALL_CYCLES   4 // one of them is for a lost one,
#define NET_CALL_RARELY   16 // after a while one of these,
#define NET_CALL_LONG     1000 // so many cycles
#define NET_BETTER        6 // dB, for another one in between


class tTxNet
{
  public:
    void Init(void)
    {
        memset(rx, 0, sizeof(rx));
        plan.Plain();
        todo = 0;
        call = 0;
        lost = 0;
        call_cycles = 0;
    }

    // before the cycle's frame. forced: it is only for that receiver, a STARTUP
    void Plan(bool forced, uint8_t slot)
    {
        plan.Plain();
        num = Config.RxCount;
        uint8_t hidden = 0, gone = 0;
        bool answers_wait = false; // from the last cycle with help
        for (uint8_t s = 0; s < num; s++) {
            if (!here(s)) gone |= 1 << s; else if (rx[s].help) hidden |= 1 << s;
            if (rx[s].waits && !rx[s].tried) answers_wait = true;
        }
        if (gone & ~lost) call_cycles = 0; // one more
        lost = gone;
        if (call_cycles < NET_CALL_LONG) call_cycles++;

        uint8_t want = (forced) ? hidden & (1 << slot) : 0; // whom the cycle is to help
        if (!want && !answers_wait) {
            todo &= hidden;
            want = todo;
            if (!todo) todo = hidden; // this one is for the others, then again
        }
        for (uint8_t s = 0; s < num && want; s++) {
            if (!(want & (1 << s))) continue;
            uint8_t via = choose(s, rx[s].fails & 1);
            if (via >= num) { todo &= ~(1 << s); want &= ~(1 << s); continue; }
            help(s, via, want | hidden);
            return;
        }

        if (call < 255) call++;
        forced = forced && (lost & (1 << slot));
        // with more than one lost there is a turn to spare
        uint8_t rest = (lost & (lost - 1)) ? NET_CALL_CYCLES / 2 : NET_CALL_CYCLES;
        if (lost && (forced || (!answers_wait && call >= ((call_cycles < NET_CALL_LONG) ? rest : NET_CALL_RARELY)))) {
            uint8_t s = slot;
            if (!forced) for (uint8_t n = 1; n <= num; n++) { s = (called + n) % num; if (lost & (1 << s)) break; }
            rx[s].calls++;
            uint8_t via = choose(s, false);
            called = s;
            if (via < num) {
                call = 0;
                help(s, via, 1 << s);
                return;
            }
        }
        plain(hidden);
    }

    void Put(tFrame* const frame) const { plan.Pack(frame_net(frame) + 1); }

    // the receiver whose frame a turn is for
    uint8_t Whose(uint8_t turn) const { return plan.whose[turn]; }

    // a turn of its own in this cycle, which should bring its frame without help
    bool Expects(uint8_t s) const { return plan.Own(s, Config.RxCount) < Config.RxCount && !rx[s].help; }

    // whether this cycle's frame can get to all of these receivers, a bit each: a hidden one needs it repeated
    bool Reaches(uint8_t slots) const
    {
        for (uint8_t s = 0; s < Config.RxCount; s++) {
            if (!(slots & (1 << s)) || !rx[s].help || (plan.repeat && plan.Own(s, Config.RxCount) < Config.RxCount)) continue;
            for (uint8_t r = 0; r < Config.RxCount; r++) if (way(s, r)) return false;
        }
        return true;
    }

    // whether it is newer than the last one of that receiver: two may have repeated it
    bool New(uint8_t s, uint32_t cycle) const { return !rx[s].any || (int32_t)(cycle - rx[s].last) > 0; }

    // the strength of whoever sent a frame
    void Signal(uint8_t s, int8_t rssi)
    {
        uint8_t now = net_level(rssi);
        rx[s].level = (rx[s].level) ? (3 * rx[s].level + now + 2) / 4 : now;
    }

    // a receiver's frame, which came from it or by another one
    void Heard(uint8_t s, tFrame* const frame, uint32_t cycle)
    {
        if (!here(s)) { rx[s].direct = 0; rx[s].help = true; rx[s].fails = 0; }
        rx[s].any = true;
        rx[s].last = cycle;
        if (!frame_by(frame)) rx[s].both = (frame_link_header(frame) & LINK_HDR_RX_DIRECT) != 0;
        uint8_t told = frame_net(frame)[1];
        rx[s].hears[told >> NET_LEVEL_SHIFT] = told & NET_LEVEL_MASK;
    }

    // the cycle is over; a bit for each receiver that was heard. Returns those of which no frame was due
    uint8_t Over(uint8_t heard)
    {
        uint8_t none_due = 0;
        for (uint8_t s = 0; s < Config.RxCount; s++) {
            tRx* r = &rx[s];
            bool own = plan.Own(s, Config.RxCount) < Config.RxCount;
            if (own) r->direct += (((r->both) ? 255 : 0) - r->direct) / 8;
            r->both = false;
            if (r->direct < NET_HIDDEN) r->help = true;
            if (r->direct > NET_DIRECT) r->help = false;

            bool repeated = false;
            for (uint8_t i = 0; i < Config.RxCount; i++) if (plan.Repeats(i) && !(plan.repeat && !i) && plan.whose[i] == s) repeated = true;
            if (heard & (1 << s)) {
                r->fails = 0;
                r->waits = false;
            } else
            if (repeated && !own) { // that was its last chance
                r->waits = false;
                if (r->fails < 250) r->fails++;
            } else
            if (own) { // with a repeated frame of the Tx one of the others may have heard its answer
                r->waits = plan.repeat;
                r->tried = repeated;
                if (r->waits) none_due |= 1 << s; // it comes in the next one
            } else {
                none_due |= 1 << s;
            }
        }
        return none_due;
    }

    bool Hidden(uint8_t s) const { return rx[s].help; }
    uint8_t Via(uint8_t s) const { return rx[s].via; }
    uint8_t Direct(uint8_t s) const { return rx[s].direct; }

    tNetPlan plan;

  private:
    struct tRx
    {
        uint32_t last; // cycle of its last frame
        bool any;
        int16_t direct; // how much goes well without help, of 255
        bool both; // this cycle did
        bool help; // too little does
        uint8_t level; // how well this end hears it
        uint8_t hears[4]; // and it the others
        uint8_t via; // the one in between
        uint8_t fails; // helps in a row that brought nothing
        uint8_t calls; // while it was lost
        bool waits; // it had a turn, and somebody may have heard it
        bool tried; // the one in between repeated that already
    };

    bool here(uint8_t s) const { return rx[s].any && (uint32_t)(fhss.Cycle() - rx[s].last) < NET_HERE_CYCLES; }

    // how good the way over r is, 0: it is none
    uint8_t way(uint8_t s, uint8_t r) const
    {
        if (r == s || !slot_connected(r) || rx[r].help) return 0;
        uint8_t a = rx[r].hears[s];
        uint8_t b = (here(s)) ? rx[s].hears[r] : 0;
        uint8_t w = (a && b) ? ((a < b) ? a : b) : a | b;
        return (w < rx[r].level) ? w : rx[r].level;
    }

    // who is in between, or with spare the next best; Config.RxCount: nobody
    uint8_t choose(uint8_t s, bool spare)
    {
        uint8_t best = num, second = num;
        for (uint8_t r = 0; r < num; r++) {
            uint8_t w = way(s, r);
            if (!w) continue;
            if (best >= num || w > way(s, best)) { second = best; best = r; }
            else if (second >= num || w > way(s, second)) second = r;
        }
        if (best >= num || (!here(s) && rx[s].fails >= 2)) { // nobody hears it: one after the other
            uint8_t could[4], n = 0;
            for (uint8_t r = 0; r < num; r++) if (r != s && slot_connected(r) && !rx[r].help) could[n++] = r;
            if (!n) return num;
            return rx[s].via = could[rx[s].calls % n];
        }
        uint8_t via = rx[s].via;
        if (via != best && way(s, via) && way(s, via) + NET_BETTER > way(s, best)) { // no change for so little
            second = best;
            best = via;
        }
        if (spare && second < num) best = second;
        rx[s].via = best;
        return best;
    }

    void help(uint8_t s, uint8_t via, uint8_t others)
    {
        uint8_t group = 1 << s; // whoever hears the same one
        for (uint8_t o = 0; o < num; o++) if ((others & (1 << o)) && o != s && o != via && rx[o].via == via && here(o)) group |= 1 << o;
        todo &= ~group;

        uint8_t turn = 0;
        plan.repeat = true;
        plan.who[turn] = plan.whose[turn] = via;
        turn++;
        for (uint8_t o = 0; o < num; o++) if ((group & (1 << o)) && turn < num) { plan.who[turn] = plan.whose[turn] = o; turn++; }
        for (uint8_t o = 0; o < num; o++) {
            if (!(group & (1 << o)) || turn >= num || rx[o].direct > 2 * NET_DEAF) continue; // else it may come without
            plan.who[turn] = via;
            plan.whose[turn] = o;
            turn++;
        }
        for (uint8_t n = 0; n < num && turn < num; n++) {
            uint8_t o = (next + n) % num;
            if ((group | lost) & (1 << o)) continue;
            plan.who[turn] = plan.whose[turn] = o;
            turn++;
            next = (o + 1) % num;
        }
        for (uint8_t o = 0; o < num && turn < num; o++) { // the other lost ones may hear this too
            if (!(lost & ~group & (1 << o))) continue;
            plan.who[turn] = plan.whose[turn] = o;
            turn++;
        }
        for (; turn < num; turn++) plan.who[turn] = plan.whose[turn] = via;
    }

    void plain(uint8_t hidden)
    {
        for (uint8_t s = 0; s < num; s++) {
            if (rx[s].waits) {
                uint8_t via = choose(s, rx[s].tried);
                if (via < num) { plan.who[s] = via; continue; }
            }
            if ((hidden & (1 << s)) && rx[s].direct < NET_DEAF && choose(s, false) < num) { // it has its turns with help
                for (uint8_t o = 0; o < num; o++) if (!((hidden | lost) & (1 << o))) plan.who[s] = plan.whose[s] = o;
            }
        }
    }

    tRx rx[4];
    uint8_t num;
    uint8_t todo; // the hidden ones that had no help in this round yet
    uint8_t next; // of the others, in a cycle with help
    uint8_t lost;
    uint16_t call_cycles; // that they are called
    uint8_t call, called; // cycles since one had a turn, and who
};

tTxNet net;


#endif // TX_NET_H
