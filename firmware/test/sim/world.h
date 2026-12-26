//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: the radios' power switches, the air between them, and what is on their serial ports
//*******************************************************
// Each radio is its own copy of the library made of node.cpp, so it has its own globals, and runs as a coroutine. The one
// furthest behind in time runs, until it is a little ahead of the next: what one hears is always decided already.
#ifndef WORLD_H
#define WORLD_H
#pragma once


#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>
#include <algorithm>
#include <deque>
#include <string>
#include <vector>
#include "sim.h"
#include "../telemetry.h"
#include "../../src/common/stream_round.h"


#define SIM_NODES       5 // a ground radio and four receivers
#define SIM_AHEAD_NS    50000
#define SIM_STACK       (512 * 1024)

#define NOISE_DBM       -102.5f // in the 812 kHz of LoRa at 2.4 GHz, with the receiver's own


static const int64_t MS = 1000000;

static const bool trace = getenv("SIM_TRACE"); // every frame, and what each radio listens for

static std::string lib_dir = ".";
static const char* board_tx = ""; // which build of the radios: with two SX1280, or "-lr" with two LR1121
static const char* board_rx = "";
static const char* board_of[8]; // one radio's own
static bool one_radio; // a scenario named with "@1": the same chips, but each board has only one
static int failures;



//-------------------------------------------------------
// Random numbers, the same in each run
//-------------------------------------------------------

static uint64_t rng = 1;

static uint32_t rnd(void) // xorshift
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return rng >> 16;
}

static double rnd1(void) { return rnd() / 4294967296.0; }


//-------------------------------------------------------
// World
//-------------------------------------------------------

struct tOutByte { int64_t t; uint32_t baud; uint8_t c; };

struct tNode
{
    tSimHost host; // the first: the callbacks get it
    bool on;
    bool is_tx;
    void* lib;
    const tSimNode* fn;
    ucontext_t ctx;
    std::vector<char> stack;
    int starts;
    int sent; // frames
    std::vector<tSimByte> in;
    int64_t in_free; // the line has room for the next byte
    std::vector<tOutByte> out;
};

struct tJammer
{
    int node; // whom it reaches, -1: all
    double mhz1, mhz2;
    float dbm; // as received
    int64_t period, on; // ns
};

struct tOther // a link of another make: it hops, and what it sends and what is sent here disturb each other
{
    int64_t period, airtime; // ns
    int hop; // frames on a channel
    int answer; // every so many frames one comes from its far end
    int channels; // of 1 MHz each, from
    double mhz;
    float needed; // dB over the noise
    float dbm;
    float path; // between its two ends
    float to[2][SIM_NODES]; // from its ground end and its far end to each radio here

    int64_t next;
    uint32_t n;
    int ch;
    int sent[2], lost[2]; // by the end that sent them; lost: to the radios here
};

struct tOtherFrame { int64_t t0, t1; double hz; int other, end; bool judged; };

struct tWorld
{
    int64_t now;
    int num;
    tNode node[SIM_NODES];
    ucontext_t ctx;
    std::deque<tSimFrame> air;
    int air_num;

    // the way between two radios
    float path_db[SIM_NODES][SIM_NODES];
    float antenna_db[SIM_NODES][SIM_RADIO_NUM]; // what a bad antenna loses
    float loss[SIM_NODES][SIM_NODES]; // frames lost for no reason, 0 .. 1
    std::vector<tJammer> jammer;
    std::vector<tOther> other;
    std::deque<tOtherFrame> other_air;

    int sent, heard, spoiled, collided;
    double sent_hz_min, sent_hz_max;
};

static tWorld W;


static float air_dbm(const tSimFrame* f, int node, int radio)
{
    float path_db = W.path_db[f->node][node] - ((f->hz < 1e9) ? 8.5f : 0); // the way is that of 2.4 GHz
    return f->dbm - path_db - W.antenna_db[f->node][f->radio] - W.antenna_db[node][radio];
}


static float snr_needed(const tSimFrame* f)
{
    switch (f->sf) {
    case SIM_FLRC: return -1.5f;
    case SIM_FLRC_1300: return 2.5f;
    case SIM_FSK_100: return 2;
    case SIM_FSK_250: return (f->hz > 1e9) ? 7 : 3;
    }
    return -2.5f * (f->sf - 4);
}


static float floor_dbm(double hz, uint16_t bw_khz) { return NOISE_DBM + 10 * log10(bw_khz / 812.0) - ((hz < 1e9) ? 4 : 0); }


static bool jams(const tJammer* j, int node, double hz, int64_t t0, int64_t t1)
{
    if ((j->node >= 0 && j->node != node) || hz < j->mhz1 * 1e6 || hz > j->mhz2 * 1e6) return false;
    return (t0 % j->period < j->on) || (t0 / j->period != t1 / j->period);
}


// what a radio takes less of a signal beside its channel: the SX1280's data sheet, blocking immunity
static float beside_db(double off_hz)
{
    static const float at[][2] = { { 0.8, 0 }, { 1, 41 }, { 2, 44 }, { 10, 62 }, { 20, 69 } };
    double off = fabs(off_hz) / 1e6;
    if (off <= at[0][0]) return 0;
    for (int i = 1; i < 5; i++) {
        if (off < at[i][0]) return at[i - 1][1] + (at[i][1] - at[i - 1][1]) * log(off / at[i - 1][0]) / log(at[i][0] / at[i - 1][0]);
    }
    return at[4][1];
}


// the frames of the other links until then
static void others_until(int64_t t)
{
    static uint64_t dice = rng ^ 88172645463325252ull; // of its own: a link here goes on as it did without them
    for (size_t i = 0; i < W.other.size(); i++) {
        tOther* o = &W.other[i];
        if (!o->next) o->next = W.now;
        for (; o->next <= t; o->next += o->period, o->n++) {
            if (!(o->n % o->hop)) { dice ^= dice << 13; dice ^= dice >> 7; dice ^= dice << 17; o->ch = (dice >> 16) % o->channels; }
            int end = (o->answer && !((o->n + 1) % o->answer));
            o->sent[end]++;
            W.other_air.push_back({ o->next, o->next + o->airtime, (o->mhz + o->ch) * 1e6, (int)i, end, false });
        }
    }
}


static void others_judge(void) // those that are over
{
    for (auto& f : W.other_air) {
        if (f.judged || f.t1 >= W.now) continue;
        f.judged = true;
        tOther* o = &W.other[f.other];
        double mw = pow(10, NOISE_DBM / 10);
        for (auto& a : W.air) {
            if (a.t1 > f.t0 && a.t0 < f.t1) mw += pow(10, (a.dbm - o->to[1 - f.end][a.node] - beside_db(a.hz - f.hz)) / 10);
        }
        if (o->dbm - o->path - 10 * log10(mw) < o->needed && o->dbm - o->path - NOISE_DBM >= o->needed) o->lost[f.end]++;
    }
    while (W.other_air.size() && W.other_air.front().judged && W.other_air.front().t1 < W.now - 1000 * MS) W.other_air.pop_front();
}


static float noise_dbm(int node, double hz, int64_t t0, int64_t t1, uint16_t bw_khz = 812)
{
    double mw = pow(10, floor_dbm(hz, bw_khz) / 10);
    others_until(t1);
    for (auto& f : W.other_air) {
        if (f.t1 > t0 && f.t0 < t1) mw += pow(10, (W.other[f.other].dbm - W.other[f.other].to[f.end][node] - beside_db(f.hz - hz)) / 10);
    }
    for (auto& j : W.jammer) if (jams(&j, node, hz, t0, t1)) mw += pow(10, j.dbm / 10);
    return 10 * log10(mw);
}


// a strong frame is heard on the channel beside it too, as the LR1121 does on the bench
static float air_dbm(const tSimFrame* f, int node, int radio, const tSimListen* l)
{
    return air_dbm(f, node, radio) - ((fabs(f->hz - l->hz) > 100e3) ? 70 : 0);
}


// the frame the radio is locked on: the first one it could catch, or one much stronger that began while it was still at the preamble
static const tSimFrame* air_locked(int node, int radio, int64_t now, const tSimListen* l, bool ended)
{
    const tSimFrame* first = nullptr;
    for (auto& f : W.air) {
        if ((ended) ? f.t1 != now : f.t1 <= now) continue;
        if (f.node == node || f.sf != l->sf || f.sync != l->sync || f.fixed_len != l->fixed_len || f.bw_khz != l->bw_khz || fabs(f.hz - l->hz) > 1.35e3 * f.bw_khz) continue;
        if (l->since > f.t0 + f.preamble / 2) continue;
        if (air_dbm(&f, node, radio, l) < floor_dbm(f.hz, f.bw_khz) + snr_needed(&f) - 4) continue;
        if (!first) { first = &f; continue; }
        const tSimFrame* a = (f.t0 < first->t0) ? &f : first;
        const tSimFrame* b = (a == first) ? &f : first;
        first = (b->t0 < a->t0 + a->preamble / 2 && air_dbm(b, node, radio, l) > air_dbm(a, node, radio, l) + 6) ? b : a;
    }
    return first;
}


//-- the callbacks

static void (*air_spy)(const tSimFrame* f); // sees every frame of the radios, and may send some of its own

static void w_yield(tSimHost* h) { swapcontext(&W.node[h->node].ctx, &W.ctx); }

static void air_changed(void) // the radios look again
{
    W.air_num++;
    for (int i = 0; i < W.num; i++) W.node[i].host.air_num = W.air_num;
}

static void w_air_send(tSimHost* h, const tSimFrame* f)
{
    W.sent++;
    W.node[f->node].sent++;
    if (f->hz < W.sent_hz_min) W.sent_hz_min = f->hz;
    if (f->hz > W.sent_hz_max) W.sent_hz_max = f->hz;
    if (trace) printf("%10.3f  %d.%d sends %3d bytes, %.1f MHz, SF%d, %.0f dBm, %.2f ms\n", f->t0 / 1e6, f->node, f->radio, f->len, f->hz / 1e6, f->sf, f->dbm, (f->t1 - f->t0) / 1e6);
    W.air.push_back(*f);
    while (W.air.front().t1 < W.now - 1000 * MS) W.air.pop_front();
    if (air_spy) air_spy(f);
    air_changed();
}

static void w_air_cut(tSimHost* h, int radio)
{
    for (auto& f : W.air) if (f.node == h->node && f.radio == radio && f.t1 > h->now && !f.cut) f.cut = h->now;
}

static int64_t air_end(const tSimFrame& f) { return (f.cut) ? f.cut : f.t1; }

static int64_t w_air_next(tSimHost* h, int radio, const tSimListen* l)
{
    if (trace && l->since > h->now) printf("%10.3f  %d.%d listens at %.1f MHz, SF%d, fixed %d\n", h->now / 1e6, h->node, radio, l->hz / 1e6, l->sf, l->fixed_len);
    const tSimFrame* f = air_locked(h->node, radio, h->now, l, false);
    return (f) ? f->t1 : INT64_MAX;
}

static bool w_air_heard(tSimHost* h, int radio, const tSimListen* l, int64_t end, tSimHeard* to)
{
    const tSimFrame* f = air_locked(h->node, radio, end, l, true);
    if (!f) return false;

    float dbm = air_dbm(f, h->node, radio, l);
    float noise = noise_dbm(h->node, f->hz, f->t0, f->t1, f->bw_khz);
    double margin = dbm - noise - snr_needed(f);
    bool bad = (rnd1() < 1 / (1 + exp(2.5 * margin))) || (rnd1() < W.loss[f->node][h->node]) || f->cut;

    for (auto& o : W.air) {
        if (&o == f || air_end(o) <= f->t0 || o.t0 >= f->t1) continue;
        bool own = (o.node == h->node && fabs(o.hz - f->hz) < 1e9); // its other radio sends right beside this one, in the same band
        if (own || (o.node != h->node && fabs(o.hz - f->hz) < 0.6e3 * f->bw_khz && air_dbm(&o, h->node, radio) > dbm - 6)) { W.collided++; bad = true; }
    }

    if (trace) printf("%10.3f  %d.%d heard %d: %s, %.0f dBm over %.0f\n", end / 1e6, h->node, radio, f->node, (bad) ? "spoiled" : "whole", dbm, noise);
    to->rssi = std::min(dbm, -5.0f);
    to->snr = std::min(dbm - noise, 12.0f);
    to->len = f->len;
    memcpy(to->data, f->data, f->len);
    if (!bad) { W.heard++; return true; }

    W.spoiled++;
    if (rnd() & 1) return false; // not even its header
    for (int i = 0; i < 3; i++) to->data[rnd() % f->len] ^= 1 + rnd() % 255;
    return true;
}

static float w_air_rssi(tSimHost* h, int radio, double hz)
{
    double mw = pow(10, noise_dbm(h->node, hz, h->now, h->now) / 10);
    for (auto& f : W.air) {
        if (f.node == h->node || f.t0 > h->now || air_end(f) < h->now || fabs(f.hz - hz) > 500e3) continue;
        mw += pow(10, air_dbm(&f, h->node, radio) / 10);
    }
    return 10 * log10(mw);
}

static uint32_t w_random(tSimHost*) { return rnd(); }

static bool w_uart_in(tSimHost* h, uint32_t i, tSimByte* b)
{
    auto& in = W.node[h->node].in;
    if (i >= in.size()) return false;
    *b = in[i];
    return true;
}

static void w_uart_out(tSimHost* h, uint8_t c, int64_t t, uint32_t baud) { W.node[h->node].out.push_back({ t, baud, c }); }

static void w_fail(tSimHost* h, const char* what)
{
    printf("  FAILED: radio %d at %.3f s: %s\n", h->node, h->now / 1e9, what);
    if (++failures > 20) { fflush(stdout); _exit(1); }
}


//-------------------------------------------------------
// Power switches
//-------------------------------------------------------

static void node_main(int n)
{
    tNode* node = &W.node[n];
    node->fn->start(&node->host);
    for (;;) node->fn->loop();
}


static void node_unload(int n)
{
    dlclose(W.node[n].lib);
    W.node[n].on = false;
}


static std::string board(int n)
{
    std::string b = (board_of[n]) ? board_of[n] : (W.node[n].is_tx) ? board_tx : board_rx;
    return (!one_radio) ? b : (b.compare(0, 3, "-lr")) ? "-1" : "-lr1";
}


static void node_load(int n, int reset_reason)
{
    tNode* node = &W.node[n];
    // a library is loaded once by its name, so each start has a copy
    static int copies;
    char from[300], to[300], cmd[700];
    snprintf(from, sizeof(from), "%s/%s%s.so", lib_dir.c_str(), (node->is_tx) ? "tx" : "rx", board(n).c_str());
    snprintf(to, sizeof(to), "%s/run-%d-%d.so", lib_dir.c_str(), getpid(), copies++);
    snprintf(cmd, sizeof(cmd), "cp %s %s", from, to);
    if (system(cmd)) { printf("no %s\n", from); exit(1); }
    node->lib = dlopen(to, RTLD_NOW | RTLD_LOCAL);
    unlink(to);
    if (!node->lib) { printf("%s\n", dlerror()); exit(1); }
    node->fn = ((tSimNodeEntry)dlsym(node->lib, "sim_node"))();

    tSimHost* h = &node->host;
    h->now = h->boot = std::max(W.now, h->now);
    h->reset_reason = reset_reason;
    h->restart = false;
    h->air_num = W.air_num;

    // the boot loader: a new firmware gets one start, unless it says it is good
    enum { NEW, PENDING, VALID, INVALID, ABORTED };
    if (h->slot_state[h->slot_boot] == PENDING) {
        h->slot_state[h->slot_boot] = ABORTED;
        h->slot_boot = 1 - h->slot_boot;
    }
    if (h->slot_state[h->slot_boot] == NEW) h->slot_state[h->slot_boot] = PENDING;
    h->slot_running = h->slot_boot;

    node->stack.resize(SIM_STACK);
    getcontext(&node->ctx);
    node->ctx.uc_stack.ss_sp = node->stack.data();
    node->ctx.uc_stack.ss_size = SIM_STACK;
    node->ctx.uc_link = nullptr;
    makecontext(&node->ctx, (void (*)(void))node_main, 1, n);
    node->on = true;
    node->starts++;
}


static void power_on(int n)
{
    if (W.node[n].on) return;
    W.node[n].host.rtc_valid = false;
    node_load(n, 1); // ESP_RST_POWERON
}


static void power_off(int n) { if (W.node[n].on) node_unload(n); }


static void world_init(int receivers, uint64_t seed)
{
    if (getenv("SIM_SEED")) seed += 1000 * atoi(getenv("SIM_SEED")); // the same in another run of luck
    rng = seed * 0x9E3779B97F4A7C15ULL + 1;
    for (int i = 0; i < 10; i++) rnd();
    W.num = 1 + receivers;
    for (int n = 0; n < W.num; n++) {
        tNode* node = &W.node[n];
        power_off(n); // of the world before
        node->is_tx = (n == 0);
        tSimHost* h = &node->host;
        h->node = n;
        h->drift = (rnd1() - 0.5) * 40e-6; // 20 ppm either way
        for (int i = 0; i < 6; i++) h->mac[i] = rnd();
        h->nvs_update = 0;
        for (int i = 0; i < 2; i++) {
            if (!h->slot[i]) h->slot[i] = (uint8_t*)malloc(SIM_SLOT_SIZE);
            memset(h->slot[i], 0xFF, SIM_SLOT_SIZE);
            memset(h->slot[i] + SIM_ID_AT, i, 32);
            h->slot_state[i] = 2; // valid
        }
        h->slot_boot = 0;
        memset(h->spare, 0xA5, SIM_SPARE_SIZE); // left by another firmware
        h->spare_erased = 0;
        h->yield = w_yield; h->air_send = w_air_send; h->air_cut = w_air_cut; h->air_next = w_air_next; h->air_heard = w_air_heard;
        h->air_rssi = w_air_rssi; h->random = w_random; h->uart_in = w_uart_in; h->uart_out = w_uart_out; h->fail = w_fail;
        for (int m = 0; m < SIM_NODES; m++) W.path_db[n][m] = W.path_db[m][n] = 70;
    }
}


//-------------------------------------------------------
// Serial data
//-------------------------------------------------------
// A byte's upper bits say whose it is, the lower ones follow from its number: what is lost, doubled or out of order shows

static uint8_t data_byte(uint8_t tag, uint32_t n) { uint32_t x = n * 2654435761u; x = (x ^ (x >> 15)) * 0x85EBCA6Bu; return (tag << 6) | (x >> 26); }


struct tFeed // a device that sends
{
    int node;
    uint8_t tag;
    uint32_t baud;
    uint32_t bytes_per_s; // 0: off
    uint32_t burst; // bytes at once
    int64_t next;
    std::vector<int64_t> sent; // when each byte was
    std::vector<uint8_t> own; // what it sends, over and over; else what data_byte() makes

    uint8_t Byte(uint32_t n) const { return (own.empty()) ? data_byte(tag, n) : own[n % own.size()]; }

    void Until(int64_t t)
    {
        if (!bytes_per_s) return;
        if (next < W.now) next = W.now;
        for (; next < t; next += 1000000000LL * burst / bytes_per_s) {
            tNode* node_ = &W.node[node];
            int64_t at = std::max(next, node_->in_free);
            for (uint32_t i = 0; i < burst; i++) {
                node_->in.push_back({ at, baud, Byte(sent.size()) });
                sent.push_back(at);
                at += 10000000000LL / baud;
            }
            node_->in_free = at;
        }
    }

    void LastWhole(void) // the end, but for the rest of the message it is at, MAVLink 2 or MSP v2
    {
        size_t end = 0;
        while (end < sent.size()) {
            const uint8_t* m = &own[end % own.size()];
            end += (m[0] == '$') ? 9 + m[6] + 256 * m[7] : 12 + m[1];
        }
        bytes_per_s = burst = end - sent.size();
        Until(next + 1);
        bytes_per_s = 0;
    }
};

static std::vector<tFeed*> feeds;


struct tTake // the device at the other end; counts from its making on
{
    int node;
    tFeed* from;
    size_t pos; // in the node's output
    uint32_t first; // of the feed's bytes
    uint32_t got = 0, lost = 0, spoiled = 0; // spoiled: not in the feed, or too late
    int64_t late_sum = 0, late_max = 0;
    std::string gaps; // where
    int gap_num = 0;

    tTake(int _node, tFeed* _from) : node(_node), from(_from), pos(W.node[_node].out.size()), first(_from->sent.size()) {}

    void Do(void)
    {
        std::vector<tOutByte> in;
        for (auto& out = W.node[node].out; pos < out.size(); pos++) if (!from->own.empty() || out[pos].c >> 6 == from->tag) in.push_back(out[pos]);

        std::vector<int64_t> lates;
        uint32_t n = first + got + lost;
        size_t whole = 0; // bytes since the last gap
        for (size_t i = 0; i < in.size(); i++) {
            if (n >= from->sent.size() || in[i].c != Byte(n)) { // eight that follow each other tell where it goes on
                uint32_t skip = 1;
                for (; n + skip < from->sent.size(); skip++) {
                    size_t k = 0;
                    while (k < 8 && i + k < in.size() && n + skip + k < from->sent.size() && in[i + k].c == Byte(n + skip + k)) k++;
                    if (k == 8 || (k && i + k == in.size())) break;
                }
                if (n + skip >= from->sent.size()) { spoiled++; continue; }
                char s[40];
                snprintf(s, sizeof(s), " %u at %.0f ms", skip, in[i].t / 1e6);
                gaps += s;
                gap_num++;
                lost += skip;
                n += skip;
                // one after the gap can have looked like the next one before it
                for (size_t k = 1; k <= whole && in[i - k].c == Byte(n - k); k++) lates[lates.size() - k] = in[i - k].t - from->sent[n - k];
                whole = 0;
            }
            lates.push_back(in[i].t - from->sent[n++]);
            whole++;
            got++;
        }
        for (auto late : lates) { late_sum += late; late_max = std::max(late_max, late); }
    }

    uint8_t Byte(uint32_t n) { return from->Byte(n); }

    // all of it, in order; false for any difference
    bool Whole(const char* what)
    {
        Do();
        uint32_t sent = from->sent.size() - first;
        bool ok = (got == sent && !lost && !spoiled);
        printf("  %-4s %s: %u of %u bytes, %.0f ms late, %.0f at most\n", (ok) ? "ok" : "BAD", what, got, sent,
               (got) ? late_sum / 1e6 / got : 0, late_max / 1e6);
        if (lost || spoiled) printf("       lost:%s; %u spoiled\n", gaps.c_str(), spoiled);
        if (!ok) failures++;
        return ok;
    }
};


// whether b is a, a message of MAVLink 2, as Rx Mav Round may leave it
static bool rounded_from(const tBytes& a, const tBytes& b)
{
    if (a.size() != b.size() || a[0] != 0xFD || a[2]) return false;
    size_t len = a[1];
    for (auto& msg : stream_round_msgs) {
        if (msg.id != (a[7] | a[8] << 8) || a[9]) continue;
        uint16_t crc = 0xFFFF;
        for (size_t i = 1; i < 10 + len; i++) crc = crc16(crc, b[i]);
        crc = crc16(crc, msg.extra);
        if (b[10 + len] != (crc & 0xFF) || b[11 + len] != crc >> 8 || memcmp(&a[0], &b[0], 10)) return false;
        for (size_t at = 0; at < len; at += 4) {
            size_t n = std::min(len - at, (size_t)4);
            if (!memcmp(&a[10 + at], &b[10 + at], n)) continue;
            float x = 0, y = 0; // MAVLink 2 leaves out the zeros at the end
            memcpy(&x, &a[10 + at], n);
            memcpy(&y, &b[10 + at], n);
            if (at / 4 > 63 || !(msg.words >> (at / 4) & 1) || !(fabsf(x - y) <= fabsf(x) * 0.000125f)) return false;
        }
        return true;
    }
    return false;
}


struct tTakeMessages // the same, for the modes that carry messages. What the radios themselves add does not count
{
    int node;
    tFeed* from;
    size_t pos, first;
    uint32_t sent = 0, got = 0, rounded = 0, bytes = 0;

    tTakeMessages(int _node, tFeed* _from) : node(_node), from(_from), pos(W.node[_node].out.size()), first(_from->sent.size()) {}

    void Do(void)
    {
        std::vector<uint8_t> in, out;
        for (size_t n = first; n < from->sent.size(); n++) in.push_back(from->Byte(n));
        for (; pos < W.node[node].out.size(); pos++) out.push_back(W.node[node].out[pos].c);
        auto a = messages(in), b = messages(out);
        sent = a.size();
        size_t n = 0;
        for (auto& m : b) {
            size_t k = n;
            while (k < a.size() && a[k] != m && !rounded_from(a[k], m)) k++;
            if (k == a.size()) continue;
            if (a[k] != m) rounded++;
            n = k + 1;
            got++;
            bytes += m.size();
        }
    }

    // so many of 100 at least, whole and in order
    bool Most(const char* what, int percent)
    {
        Do();
        bool ok = (sent && got * 100 >= sent * percent);
        printf("  %-4s %s: %u of %u messages, %u bytes, %u rounded\n", (ok) ? "ok" : "BAD", what, got, sent, bytes, rounded);
        if (!ok) failures++;
        return ok;
    }
};


//-------------------------------------------------------
// Time
//-------------------------------------------------------

static void run_until(int64_t t)
{
    for (;;) {
        int first = -1;
        int64_t next = t;
        for (int n = 0; n < W.num; n++) {
            if (!W.node[n].on) continue;
            int64_t now = W.node[n].host.now;
            if (first < 0 || now < W.node[first].host.now) {
                if (first >= 0) next = std::min(next, W.node[first].host.now);
                first = n;
            } else {
                next = std::min(next, now);
            }
        }
        if (first < 0 || W.node[first].host.now >= t) break;
        tNode* node = &W.node[first];
        W.now = node->host.now;
        node->host.limit = std::min(next + SIM_AHEAD_NS, t);
        swapcontext(&W.ctx, &node->ctx);
        if (node->host.restart) {
            node->fn->rtc_save();
            node->host.rtc_valid = true;
            node_unload(first);
            node_load(first, 3); // ESP_RST_SW
        }
    }
    W.now = t;
}


// SIM_WATCH="96.7 100": what each radio does between these seconds
static void watch(void)
{
    static double from = 0, to = 0;
    static const char* env = getenv("SIM_WATCH");
    if (!env || (!to && sscanf(env, "%lf %lf", &from, &to) != 2) || W.now < from * 1e9 || W.now > to * 1e9) return;
    printf("%.2f:", W.now / 1e9);
    for (int n = 0; n < W.num; n++) {
        tNode* node = &W.node[n];
        if (!node->on || node->host.now - node->host.boot < 1500 * MS) { printf(" | %d %s", n, (node->on) ? "starts" : "off"); continue; }
        auto is = [&](const char* what, int i = 0) { return node->fn->get(what, i); };
        printf(" | %d%s mode %d state %d%s", n, (is("bind")) ? " BIND" : "", is("mode"), is("state"), (is("connected")) ? " LINK" : "");
        if (!n) for (int s = 1; s < W.num - 1; s++) printf("+%d", is("state", s));
        printf(" lq %d %d rssi %d %d kHz sent %d out %d", is("lq"), is("lq_serial"), is("rssi"), is("next_khz"), node->sent, (int)node->out.size());
    }
    printf("\n");
}


static void run_ms(int64_t ms)
{
    int64_t end = W.now + ms * MS;
    while (W.now < end) {
        int64_t t = std::min(end, W.now + 20 * MS);
        for (auto f : feeds) f->Until(t);
        run_until(t);
        watch();
        others_until(W.now);
        others_judge();
    }
}


static int get(int n, const char* what, int i = 0) { return W.node[n].fn->get(what, i); }


// runs until it is so, at most that long; how long it took in ms, or -1
template <class F> static int run_until_true(int ms, F is)
{
    int64_t start = W.now;
    while (!is()) {
        if (W.now - start >= ms * MS) return -1;
        run_ms(10);
    }
    return (W.now - start) / MS;
}


#endif // WORLD_H
