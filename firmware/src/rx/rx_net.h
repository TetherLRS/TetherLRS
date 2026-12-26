//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Relay, the receiver's end: the turns of a cycle, see common/net.h
//*******************************************************
// The cycle's own part is as without the network: the Tx's frame, link_cycle(), the answer at the time cycle_time() has it,
// which here is this receiver's turn in the plan. Around it, until the last turn is over, net_do()
//   listens to the others: how well it hears them, and their last frames, which it may have to repeat
//   repeats what the plan says
// A receiver that heard nothing of the Tx's hears it from the one that has the first turn: it listens to that first.
#ifndef RX_NET_H
#define RX_NET_H
#pragma once


extern uint8_t link_state;
extern bool answer_ready;
extern bool answer_loaded;
extern void answer_load(void);
extern bool connected(void);


#define NET_LOAD_US      1000 // before a turn: the radio stops listening and gets its frame
#define NET_BEGIN_US     200 // from a turn's time until its frame begins, about: an SX1280 100 to 200 us, an LR1121 300
#define NET_LATE_US      1000 // so much later than it should a turn's frame may end: with NET_LOAD_US the guard between turns
#define NET_CCA_US       (REGULATORY_CCA_TIME_US + 100) // sooner where the channel is listened to first, and the frame loaded after it
#define NET_BLIND_MAX    2 // cycles without the Tx in a row in which this end still answers, as nobody else has its turn
STATIC_ASSERT(NET_LATE_US + NET_LOAD_US <= RX_SLOT_GUARD_US, "a turn is over before the next one's frame is loaded")


typedef enum {
    NET_IDLE = 0,
    NET_LISTENING,
    NET_SENDING,
} NET_STATE_ENUM;


class tRxNet
{
  public:
    void Init(void)
    {
        memset(level, 0, sizeof(level));
        for (uint8_t s = 0; s < 4; s++) frame[s].len = 0;
        told = 0;
        blind = NET_BLIND_MAX;
        plan.Plain();
        if (net_on()) Cycle();
    }

    // the next cycle: this end listens for the Tx's frame
    void Cycle(void)
    {
        known = false;
        direct = false;
        turn = Config.RxCount;
        state = NET_IDLE;
        done = ready = false;
        heard = 0;
        frame[Config.RxSlot].len = 0;
        rxclock.Turn(ShiftUs());
    }

    // no frame of the Tx came
    void Missed(void) { if (blind < NET_BLIND_MAX) blind++; }

    // when this end's cycle ends without one: at its own turn, or after all of them when it may only be told
    uint32_t ShiftUs(void) const
    {
        uint8_t at = (known) ? own : (may_answer()) ? Config.RxSlot : Config.RxCount;
        return (at < Config.RxCount) ? begin_us(at, tdiversity.Antenna()) : over_us(Config.RxCount - 1);
    }

    // whether this end has a turn
    bool Answers(void) const { return (known) ? own < Config.RxCount : may_answer(); }

    // a frame of the Tx came, still sealed: it may be this end's to repeat
    void Keep(tFrame* const f)
    {
        if (!f->tx.from_rx && !frame_by(f) && (frame_link_header(f) & LINK_HDR_TX_REPEAT) && (frame_net(f)[1] & 0x03) == Config.RxSlot) {
            memcpy(&frame[Config.RxSlot], f, 2 + f->len);
        }
    }

    // and it was the Tx's, of this cycle
    void Take(tFrame* const f)
    {
        plan.Unpack(frame_net(f) + 1, frame_link_header(f) & LINK_HDR_TX_REPEAT);
        known = true;
        direct = !frame_by(f);
        own = plan.Own(Config.RxSlot, Config.RxCount);
        turn = (direct) ? 0 : 1;
        blind = (plan.IsPlain()) ? 0 : NET_BLIND_MAX;
        rxclock.Turn(ShiftUs());
    }

    // how much later the Tx's own would have ended than a frame of one of the turns
    static int32_t LateUs(tFrame* const f, uint8_t antenna)
    {
        return -(int32_t)(net_turn_us((frame_net(f)[0] >> NET_BY_TURN_SHIFT) & NET_BY_TURN_MASK) + NET_BEGIN_US + radio_toa_us(antenna, f->len));
    }

    // the cycle in which it came
    static uint32_t CycleOf(tFrame* const f)
    {
        uint32_t cycle = fhss.Near(frame_net(f)[2]);
        if (frame_layout.has_cycle) {
            const uint8_t* up = f->body + frame_layout.cycle_at;
            cycle = frame_net(f)[2] | ((uint32_t)up[0] << 8) | ((uint32_t)up[1] << 16) | ((uint32_t)up[2] << 24);
        }
        return cycle + ((frame_by(f) >> NET_BY_AGE_SHIFT) & NET_BY_AGE_MASK);
    }

    // a frame of another receiver, or one that was repeated
    void Heard(tFrame* const f, uint8_t antenna)
    {
        uint8_t by = frame_by(f);
        uint8_t slot = (by) ? by & NET_BY_WHO_MASK : frame_link_header(f) & LINK_HDR_RX_SLOT_MASK;
        if (slot == Config.RxSlot) return;
        uint8_t now = net_level(radio_rssi(antenna));
        level[slot] = (level[slot]) ? (3 * level[slot] + now + 2) / 4 : now;
        heard |= 1 << slot;
        if (by || !f->rx.from_rx) return;
        memcpy(&frame[slot], f, 2 + f->len);
        frame_cycle[slot] = fhss.Cycle();
    }

    // this end's frames tell of one of the others
    void Tell(tFrame* const f)
    {
        told = (told + 1) % Config.RxCount;
        if (told == Config.RxSlot) told = (told + 1) % Config.RxCount;
        frame_net(f)[1] = (told << NET_LEVEL_SHIFT) | level[told];
        frame_net(f)[2] = fhss.Told();
    }

    // and in which turn they go out
    void Mark(tFrame* const f)
    {
        frame_net(f)[0] = ((known) ? own : Config.RxSlot) << NET_BY_TURN_SHIFT;
        frame_set_crc(f);
    }

    // the turns of this cycle are not over: no hop yet
    bool Busy(void) const { return known && turn < Config.RxCount; }

    bool Listening(void) const { return state == NET_LISTENING; }
    bool Sending(void) const { return state == NET_SENDING; }
    void Sent(uint8_t _antenna)
    {
        sent |= 1 << _antenna;
        if (!Config.TransmitBoth || sent == 0x03) state = NET_IDLE;
    }

    void Do(void)
    {
        if (!Busy()) return;
        int32_t t_us = rxclock.Since();
        while (turn < Config.RxCount && t_us >= (int32_t)over_us(turn)) next_turn();
        if (turn >= Config.RxCount) {
            if (state == NET_LISTENING) radios_idle();
            state = NET_IDLE;
            return;
        }
        if (state == NET_SENDING || link_state == LINK_STATE_TRANSMIT_WAIT || link_state == LINK_STATE_TRANSMIT) return;

        if (turn == own) {
            if (answer_ready && !answer_loaded && t_us >= (int32_t)(net_turn_us(turn) - NET_LOAD_US)) {
                radios_idle();
                state = NET_IDLE;
                if (!transmit_listens_first(tdiversity.Antenna())) answer_load(); else return;
            }
            if (answer_loaded) return;
        } else
        if (plan.who[turn] == Config.RxSlot && plan.Repeats(turn) && !done && Setup.Rx.Downlink != RX_DOWNLINK_OFF) {
            repeat(t_us);
            return;
        }
        if (state == NET_IDLE) { // the others, until something is to go out
            radios_forget_events();
            radios_listen();
            state = NET_LISTENING;
        }
    }

    bool known; // the Tx's frame came, with the
    tNetPlan plan;
    uint8_t own; // turn
    bool direct; // from the Tx itself

  private:
    bool may_answer(void) const { return connected() && blind < NET_BLIND_MAX; }

    // when this end begins with a turn's frame, and when it waits no longer for another's
    uint32_t begin_us(uint8_t _turn, uint8_t _antenna) const { return net_turn_us(_turn) - ((transmit_listens_first(_antenna)) ? NET_CCA_US : 0); }
    uint32_t over_us(uint8_t _turn) const { return net_turn_us(_turn) + link_toa_us(Config.FrameLenHalf) + NET_LATE_US; }

    void next_turn(void)
    {
        // who had a turn and was not heard: by and by it counts less
        uint8_t who = plan.who[turn];
        if (who != Config.RxSlot && turn == plan.Own(who, Config.RxCount) && !(heard & (1 << who)) && state == NET_LISTENING) {
            level[who] = (level[who] > 6) ? level[who] - 6 : 0;
        }
        heard = 0;
        done = ready = false;
        turn++;
    }

    void repeat(int32_t t_us)
    {
        uint8_t whose = (turn || !plan.repeat) ? plan.whose[turn] : Config.RxSlot;
        tFrame* f = &frame[whose];
        uint8_t by = NET_BY | (turn << NET_BY_TURN_SHIFT) | Config.RxSlot;
        if (whose != Config.RxSlot) {
            uint32_t age = fhss.Cycle() - frame_cycle[whose];
            if (age > NET_AGE_MAX) f->len = 0;
            by |= age << NET_BY_AGE_SHIFT;
        }
        if (!f->len) { done = true; return; } // it did not hear it either
        if (t_us < (int32_t)net_turn_us(turn) - NET_LOAD_US) return;
        if (!ready) {
            radios_idle();
            state = NET_IDLE;
            frame_net(f)[0] = by;
            frame_set_crc(f);
            antenna = tdiversity.Antenna();
            if (!transmit_listens_first(antenna)) { radio_load_frame(antenna, FRAME_AIR(f), f->len); loaded = true; } else loaded = false;
            ready = true;
        }
        if (t_us < (int32_t)net_turn_us(turn) - ((loaded) ? 0 : NET_CCA_US)) return;
        ready = false;
        done = true;
        if (transmit_go(antenna, f->len, f->len)) {
            if (!loaded) radio_load_frame(antenna, FRAME_AIR(f), f->len);
            radios_forget_events();
            radio_send_loaded(antenna);
            state = NET_SENDING;
            sent = radios_stuck(); // nobody waits for that one's
            repeated++;
        }
        f->len = 0; // once
    }

  public:
    uint32_t repeated; // frames, for the tests
    uint8_t level[4]; // how well this end hears each of the others, net_level(), 0: not at all

  private:
    uint8_t state; // NET_STATE_ENUM
    uint8_t turn; // the one that is on, Config.RxCount: none any more
    uint8_t heard; // in it, a bit each
    bool done; // what this end had to repeat in it
    bool ready, loaded; // the frame to repeat
    uint8_t antenna;
    uint8_t sent; // a bit per radio
    uint8_t blind; // cycles without a frame of the Tx, since a plain plan
    uint8_t told; // of whom the last frame told
    tFrame frame[4]; // the last one heard of each of the others, and in this end's own place the Tx's of this cycle
    uint32_t frame_cycle[4];
};

tRxNet net;


#endif // RX_NET_H
