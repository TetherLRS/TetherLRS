//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: the scenarios. See README.md
//*******************************************************

#include <execinfo.h>
#include <signal.h>
#include "world.h"
#include "../../src/common/thirdparty/font6x8.h"


//-------------------------------------------------------
// Helpers
//-------------------------------------------------------

typedef std::vector<std::pair<const char*, const char*>> tSettings;


static void check(bool ok, const char* what)
{
    printf("  %-4s %s\n", (ok) ? "ok" : "BAD", what);
    if (!ok) failures++;
}


static void check_ms(int ms, int ms_max, const char* what)
{
    if (ms < 0 || ms > ms_max) { printf("  BAD  %s: not in %d ms\n", what, ms_max); failures++; return; }
    printf("  ok   %s: after %d ms\n", what, ms);
}


static void set(int n, const tSettings& settings)
{
    for (auto& s : settings) {
        if (!W.node[n].fn->set(s.first, s.second)) { printf("  no setting %s = %s\n", s.first, s.second); failures++; }
    }
    W.node[n].fn->store();
    run_ms(1500);
}


static bool all_up(void)
{
    for (int n = 1; n < W.num; n++) if (!get(0, "slot", n - 1) || !get(n, "connected")) return false;
    return get(0, "setup");
}


// the radios with these settings, bound to each other as a user does it, and connected
static void bind_all(const tSettings& tx_settings, const tSettings& rx_settings = {})
{
    power_on(0);
    run_ms(1500); // a radio needs about a second to start
    set(0, tx_settings);

    for (int n = 1; n < W.num; n++) {
        power_on(n);
        run_ms(1500);
        if (rx_settings.size()) set(n, rx_settings);
        get(0, "start_bind", n - 1);
        get(n, "start_bind");
        run_ms(200);
        int ms = run_until_true(20000, [&] { return !get(0, "bind") && !get(n, "bind") && get(0, "slot", n - 1) && get(n, "connected"); });
        if (ms < 0) { printf("  BAD  receiver %d did not bind\n", n); failures++; }
        if (n + 1 < W.num) power_off(n); // one at a time
    }
    for (int n = 1; n < W.num; n++) power_on(n);
    check_ms(run_until_true(20000, all_up), 20000, "bound and connected");
}


// the phrase, the number of receivers and each one's slot come with the firmware, nobody binds: the rest is set over the link
static void flash_all(const char* count, const tSettings& tx_settings, const tSettings& rx_settings)
{
    static const char* const slots[] = { "0", "1", "2", "3" };
    for (int n = 0; n < W.num; n++) power_on(n);
    run_ms(1500);
    for (int n = 1; n < W.num; n++) { set(n, { { "Rx Slot", slots[n - 1] } }); set(n, rx_settings); }
    for (int n = 0; n < W.num; n++) set(n, { { "Bind Phrase", "simula" }, { "RF Band", "2.4" }, { "Rx Count", count } });
    check_ms(run_until_true(20000, all_up), 20000, "connected without a bind");
    for (auto& s : tx_settings) if (!W.node[0].fn->set(s.first, s.second)) { printf("  no setting %s = %s\n", s.first, s.second); failures++; }
    get(0, "pstore");
    run_ms(3000);
    check_ms(run_until_true(20000, all_up), 20000, "and with what was set");
}


// for a while a device at each end sends, then all of it must be there; bytes a second
static void data_both_ways(int up, int down, int seconds, const char* what, int receivers = 0, uint32_t baud = 115200)
{
    if (!receivers) receivers = W.num - 1;
    tFeed gcs = { 0, 0, baud, (uint32_t)up, 40 };
    std::vector<tFeed> fc;
    for (int n = 1; n <= receivers; n++) fc.push_back({ n, (uint8_t)(n % 4), baud, (uint32_t)down, 60 });
    feeds.push_back(&gcs);
    for (auto& f : fc) feeds.push_back(&f);

    std::vector<tTake> takes;
    for (int n = 1; n <= receivers; n++) { takes.push_back(tTake(n, &gcs)); takes.push_back(tTake(0, &fc[n - 1])); }
    run_ms(seconds * 1000);
    for (auto f : feeds) f->bytes_per_s = 0;
    run_ms(3000);
    feeds.clear();
    for (size_t i = 0; i < takes.size(); i++) {
        char s[100];
        snprintf(s, sizeof(s), "%s, receiver %d %s", what, (int)i / 2 + 1, (i & 1) ? "to ground" : "from ground");
        takes[i].Whole(s);
    }
}


// more data than the link takes: how much of it arrives, in bytes a second
static void data_most(int seconds, int* up, int* down, uint32_t baud = 115200)
{
    tFeed gcs = { 0, 0, baud, baud / 11, 64 };
    tFeed fc = { 1, 1, baud, baud / 11, 64 };
    feeds = { &gcs, &fc };
    run_ms(2000);
    size_t up_from = W.node[1].out.size(), down_from = W.node[0].out.size();
    run_ms(seconds * 1000);
    *up = (W.node[1].out.size() - up_from) / seconds;
    *down = (W.node[0].out.size() - down_from) / seconds;
    feeds.clear();
    size_t left;
    do { // what waited in the radios can take a while
        left = W.node[1].out.size() + W.node[0].out.size();
        run_ms(2000);
    } while (W.node[1].out.size() + W.node[0].out.size() != left);
}


static void set_path(float db) { for (int n = 1; n < W.num; n++) W.path_db[0][n] = W.path_db[n][0] = db; }

static void path(int a, int b, float db) { W.path_db[a][b] = W.path_db[b][a] = db; }
static void set_loss(float loss) { for (int n = 1; n < W.num; n++) W.loss[0][n] = W.loss[n][0] = loss; }

// so much of each radio, where a board has two: one that has only one loses as many frames as both of them
static void set_loss_of_two(float loss)
{
    auto of = [&](int n) { std::string b = board(n); return (b == "-1" || b == "-lr1") ? loss * loss : loss; };
    for (int n = 1; n < W.num; n++) { W.loss[0][n] = of(n); W.loss[n][0] = of(0); }
}


// what a device on the ground radio's serial port types and reads; +++ first, then the commands
static void put(int n, const std::string& data, uint32_t baud = 115200)
{
    tNode* node = &W.node[n];
    int64_t t = std::max(W.now, node->in_free);
    for (char c : data) { node->in.push_back({ t, baud, (uint8_t)c }); t += 10000000000LL / baud; }
    node->in_free = t;
}


static std::string type(int n, const char* text, int ms, uint32_t baud = 115200)
{
    tNode* node = &W.node[n];
    size_t from = node->out.size();
    put(n, text, baud);
    run_ms(ms);
    std::string s;
    for (size_t i = from; i < node->out.size(); i++) if (node->out[i].baud == baud) s += node->out[i].c;
    return s;
}


static bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }

static std::string board_name(void) { return (one_radio) ? "C3 2400 PA V1" : "GENERIC 2400 TD PA"; } // unless a scenario chose another


//-------------------------------------------------------
// Scenarios
//-------------------------------------------------------

static void s_defaults(void)
{
    world_init(1, 1);
    power_on(0);
    power_on(1);
    check_ms(run_until_true(20000, all_up), 20000, "connected out of the box");
    check(get(0, "scheme") == 1, "not bound: one radio at a time"); // the peer's radios come with the bind
    data_both_ways(400, 800, 10, "data");
}


template <int BOARD> static void s_power(void) // each board sends with the power that is set: their tables come from different places
{
    static const char* const boards[] = { "", "-1r", "-1", "-lr", "-lr1" };
    board_tx = board_rx = boards[BOARD];
    for (const char* level : { "0", "1", "3" }) { // 3: the most it has
        world_init(1, 3);
        tSettings power = { { "power level", level } };
        tSettings settings = { { "Bind Phrase", "simula" }, { "Dyn Power", "off" } };
        settings.push_back(power[0]);
        bind_all(settings, power);
        run_ms(1000);
        for (int n = 0; n < 2; n++) {
            float dbm = -100;
            for (auto& f : W.air) if (f.node == n) dbm = f.dbm;
            char s[100];
            snprintf(s, sizeof(s), "level %s, %s: %d dBm set, %.0f sent", level, (n) ? "receiver" : "ground radio", get(n, "power"), dbm);
            check(fabs(dbm - get(n, "power")) <= 3, s);
        }
    }
}


static void s_bind(void)
{
    world_init(1, 2);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Auto" } });
    check(get(0, "scheme") == 3 && get(1, "scheme") == 3, "both have two radios: dual bonded by itself");
    check_ms(run_until_true(6000, [] { return get(0, "lanes") == 2; }), 6000, "two lanes");
    data_both_ways(1000, 2000, 10, "data");
}


static void s_bind_bad(void) // binds where many frames get lost, or an end goes away in the middle
{
    static const char* const levels[] = { "off", "strong" };
    int longest = 0;
    for (int i = 0; i < 24; i++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 900 + i);
        power_on(0);
        run_ms(1500);
        set(0, { { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", levels[i & 1] } });
        power_on(1);
        run_ms(1500);
        W.loss[0][1] = W.loss[1][0] = (i < 16) ? 0.4 : 0;
        int64_t t0 = W.now;
        get(0, "start_bind", 0);
        get(1, "start_bind");
        run_ms(200);
        if (i >= 16) { // the receiver loses its power before it is done, or just after; it is told to bind again
            run_ms(200 * (i - 16));
            power_off(1);
            run_ms(3000);
            power_on(1);
            run_ms(1500);
            if (!get(0, "bind")) continue; // it was done
            t0 = W.now;
            get(1, "start_bind");
            run_ms(200);
        }
        int ms = run_until_true(30000, [] { return !get(0, "bind") && !get(1, "bind"); });
        W.loss[0][1] = W.loss[1][0] = 0;
        if (ms < 0) { check(false, "both ends come out of the bind"); continue; }
        ms = (W.now - t0) / 1000000;
        if (ms > longest) longest = ms;
        if (run_until_true(8000, all_up) < 0) { printf("  run %d: ", i); check(false, "bound, and connected after it"); }
    }
    check_ms(longest, 9000, "24 binds, 40 % of the frames lost or a receiver that goes away: the longest");
}


// in the EU below 1 GHz each end sends only every 0.85 s in a bind: some frames that get lost are not its end
template <int SEED> static void s_bind_eu(void)
{
    world_init(1, 32 * SEED);
    board_tx = board_rx = "-lr";
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868" }, { "Region", "EU" }, { "Mode", "Medium" }, { "Privacy", "strong" } });
    int64_t sum = 0;
    int most = 0, half = 0;
    for (int i = 0; i < 24; i++) {
        run_ms(1500 + 90 * i);
        double t0 = W.now / 1e9;
        get(0, "start_bind", 0);
        get(1, "start_bind");
        run_ms(200);
        set_loss_of_two(0.45); // a fifth of the frames
        int ms = run_until_true(90000, [] { return !get(0, "bind") && !get(1, "bind"); });
        set_loss(0);
        if (ms < 0 || run_until_true(20000, all_up) < 0) {
            half++;
            printf("       from %.1f s on: %s\n", t0, (get(0, "bind")) ? "the ground radio binds for ever" : (get(1, "bind")) ? "the receiver binds for ever" : "no link after it");
            for (int n = 0; n < 2; n++) { power_off(n); run_ms(20); power_on(n); }
            run_ms(2000);
            continue;
        }
        sum += ms;
        most = std::max(most, ms);
    }
    printf("       24 binds: %.1f s on average, %.1f at most, %d which one end took for done\n", sum / 1e3 / (24 - half), most / 1e3, half);
    check(!half, "both ends are through with each of them");
}


static void s_bind_given_up(void) // no new receiver comes, and the settings are stored meanwhile: the old one stays bound
{
    world_init(1, 19);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", "strong" } });
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++");
    type(0, "bind;", 3000);
    check(get(0, "bind"), "it is in bind");
    type(0, "pstore;", 3000);
    check(!get(0, "bind"), "stored: out of it");
    check_ms(run_until_true(15000, all_up), 15000, "the receiver it had is back");
    data_both_ways(300, 400, 3, "data");
}


template <int MODE> static void s_mode(void) // each mode, one radio at a time
{
    static const char* const names[] = { "Turbo+", "Turbo", nullptr, "Fast", nullptr, "Medium", "Long", "Long 7x" }; // as MODE_ENUM has them: those of an SX1280, and one that only the others have
    world_init(1, 10 + MODE);
    if (MODE == 7) board_tx = board_rx = "-lr";
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", (MODE == 7) ? "868" : "2.4" }, { "Mode", names[MODE] }, { "Radio Scheme", "single" }, { "Tx Ser Baudrate", "230400" } }, { { "Rx Ser Baudrate", "230400" } });
    check(get(0, "mode") == MODE && get(1, "mode") == MODE, names[MODE]);
    int up, down;
    data_most(10, &up, &down, 230400);
    printf("       at most %d bytes/s to the receiver and %d from it at once\n", up, down);
    check(all_up(), "too much data does not take the link down");
    data_both_ways(up / 3, down / 3, 10, "a third of it", 1, 230400);
    char s[80];
    snprintf(s, sizeof(s), "the answer comes %d to %d us after the frame", get(0, "turn_min"), get(0, "turn_max"));
    check(get(0, "turn_min") > 450 && get(0, "turn_max") < ((MODE == 7) ? 845 : 720), s); // an LR1121 begins later
}


// each mode of two LR1121, with one of them and with both
template <int BONDED> static void s_lr1121(void)
{
    static const struct { const char* band; std::vector<const char*> modes; } what[] = {
        { "915 US", { "Fast+", "Fast", "Medium", "Long", "Long+", "XLong" } }, { "2.4", { "Fast+", "Fast", "Medium", "Long" } } };
    board_tx = board_rx = "-lr";
    int seed = 200;
    for (auto& w : what) for (auto mode : w.modes) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, seed++);
        printf("       %s, %s\n", w.band, mode);
        bind_all({ { "Bind Phrase", "simula" }, { "RF Band", w.band }, { "Mode", mode }, { "Radio Scheme", (BONDED) ? "dual bonded" : "single" } });
        int up, down;
        data_most(8, &up, &down);
        printf("       at most %d bytes/s to the receiver and %d from it at once\n", up, down);
        set_loss(0.1);
        data_both_ways(up / 5, down / 5, 8, "one of 10 frames lost");
        set_loss(0);
        for (int n = 1; n >= 0; n--) {
            power_off(n);
            run_ms(300);
            power_on(n);
            check_ms(run_until_true(20000, all_up), 20000, (n) ? "the receiver restarted, connected" : "the ground radio restarted, connected");
        }
    }
}


// 915 MHz and 2.4 GHz at once, each of two LR1121 on one: whatever happens to one of the bands costs nothing
static void s_dual_band(void)
{
    enum { DUAL_BAND = 4, BAND_DUAL = 6 };
    board_tx = board_rx = "-lr";
    int seed = 240;
    for (auto mode : { "Fast+", "Fast", "Medium", "Long" }) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, seed++);
        printf("       %s\n", mode);
        bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "915+2.4" }, { "Mode", mode } });
        check(get(0, "scheme") == DUAL_BAND && get(1, "scheme") == DUAL_BAND && get(1, "band") == BAND_DUAL, "both ends on both bands");
        int up, down;
        W.sent_hz_min = 1e12;
        W.sent_hz_max = 0;
        data_most(8, &up, &down);
        printf("       at most %d bytes/s to the receiver and %d from it at once\n", up, down);
        check(W.sent_hz_min > 902e6 && W.sent_hz_min < 928e6 && W.sent_hz_max > 2400e6, "both bands are in use");
        set_loss(0.1);
        data_both_ways(up / 3, down / 3, 8, "one of 10 frames lost on each");
        set_loss(0);
        for (int band = 0; band < 2; band++) {
            const char* name = (band) ? "2.4 GHz" : "915 MHz";
            char what[100];
            W.jammer = { { -1, (band) ? 2400.0 : 900.0, (band) ? 2484.0 : 930.0, -30, 1000 * MS, 1000 * MS } };
            snprintf(what, sizeof(what), "all of %s jammed", name);
            data_both_ways(up / 3, down / 3, 8, what);
            power_off(1);
            run_ms(300);
            power_on(1);
            snprintf(what, sizeof(what), "the receiver restarted with %s jammed, connected", name);
            check_ms(run_until_true(20000, all_up), 20000, what);
            run_ms(200); // the ground radio has to hear of it
            W.jammer.clear();
            W.antenna_db[1][band] = 200;
            snprintf(what, sizeof(what), "the receiver without its %s antenna", name);
            data_both_ways(up / 3, down / 3, 8, what);
            W.antenna_db[1][band] = 0;
        }
    }
}


// a ground radio on both bands and a receiver which has only 2.4 GHz: the bind takes both ends there
static void s_dual_band_single(void)
{
    world_init(1, 250);
    board_tx = "-lr";
    for (auto mode : { "Fast+", "Fast", "Auto" }) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 250);
        bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868+2.4" }, { "Mode", mode } });
        check(get(0, "band") == 0 && get(1, "band") == 0 && get(0, "scheme") == 3, "both on 2.4 GHz, bonded");
        printf("       set to %s: mode %d and %d\n", mode, get(0, "mode"), get(1, "mode"));
        data_both_ways(1000, 1000, 8, mode);
    }
    // and one which was on both bands goes with a radio on one
    board_rx = "-lr";
    for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
    world_init(1, 251);
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868+2.4" } });
    for (auto band : { "868", "2.4", "915+2.4" }) {
        set(0, { { "Bind Phrase", "andere" }, { "RF Band", band } });
        get(0, "start_bind", 0);
        get(1, "start_bind");
        run_ms(200);
        int ms = run_until_true(40000, [] { return !get(0, "bind") && !get(1, "bind"); });
        check_ms((ms < 0) ? ms : run_until_true(20000, all_up), 20000, band);
        printf("       the bind took %d ms, bands %d and %d\n", ms, get(0, "band"), get(1, "band"));
        check(get(0, "band") == get(1, "band"), "the same band at both ends");
    }
    // without a bind, from the app
    static const struct { const char* cmd; int band; } to[] = { { "p rf_band = 2.4;", 0 }, { "p rf_band = 868+2.4;", 7 } };
    for (auto& t : to) {
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), t.cmd);
        type(0, t.cmd, 500);
        type(0, "pstore;", 1000);
        check_ms(run_until_true(20000, [&] { return all_up() && get(0, "band") == t.band && get(1, "band") == t.band; }), 20000, "both there");
    }
    data_both_ways(1000, 1000, 5, "data");
}


// an end that starts again before the other one misses it: whatever number the next payload has, it is a new one
template <int BONDED> static void s_back_soon(void)
{
    world_init(1, 260);
    board_tx = board_rx = "-lr";
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "2.4" }, { "Mode", "Medium" }, { "Radio Scheme", (BONDED) ? "dual bonded" : "single" } });
    int bad = 0, unnoticed = 0;
    for (int k = 0; k < 32; k++) {
        int n = (k % 4 == 3) ? 0 : 1;
        tFeed gcs = { 0, 0, 115200, 1, 40 }, fc = { 1, 1, 115200, 1, 60 }; // a payload each, some more of them every time
        feeds = { &gcs, &fc };
        for (int i = 0; i < 1 + k % 9; i++) { gcs.next = fc.next = 0; run_ms(100); }
        feeds.clear();
        run_ms(300);
        power_off(n);
        run_ms(20);
        power_on(n);
        bool missed = false;
        if (run_until_true(20000, [&] { missed = missed || !get(1 - n, "connected"); return all_up(); }) < 0) { check(false, "connected"); return; }
        if (!missed) unnoticed++;
        run_ms(200);
        tFeed gcs2 = { 0, 0, 115200, 400, 40 }, fc2 = { 1, 1, 115200, 600, 60 };
        tTake at_fc(1, &gcs2), at_gcs(0, &fc2);
        feeds = { &gcs2, &fc2 };
        run_ms(600);
        gcs2.bytes_per_s = fc2.bytes_per_s = 0;
        run_ms(500);
        feeds.clear();
        at_fc.Do();
        at_gcs.Do();
        if (at_fc.got != gcs2.sent.size() || at_gcs.got != fc2.sent.size() || at_fc.lost || at_gcs.lost) {
            printf("       %d, %s: %d of %d, %d of %d, noticed %d\n", k, (n) ? "the receiver" : "the ground radio", (int)at_fc.got, (int)gcs2.sent.size(), (int)at_gcs.got, (int)fc2.sent.size(), missed);
            bad++;
        }
    }
    printf("       32 restarts, %d which the other end did not notice\n", unnoticed);
    check(!bad, "after each of them all the data arrives");
}


static void s_loss(void) // frames that do not arrive cost time, never data
{
    world_init(1, 20);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Medium" }, { "Radio Scheme", "single" } });
    set_loss(0.1);
    data_both_ways(300, 600, 20, "one of 10 frames lost");
    set_loss(0.3);
    data_both_ways(200, 300, 20, "three of 10 frames lost");
    set_loss(0.5);
    run_ms(20000);
    set_loss(0);
    check_ms(run_until_true(5000, all_up), 5000, "half of them lost for a while, then connected");
    data_both_ways(400, 800, 5, "data");
}


static void s_range(void) // out of range and back
{
    world_init(1, 21);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    for (int i = 0; i < 3; i++) {
        set_path(200);
        check_ms(run_until_true(5000, [] { return !get(0, "connected") && !get(1, "connected"); }), 5000, "out of range, both say so");
        run_ms(1000 + 7000 * i);
        set_path(90);
        check_ms(run_until_true(5000, all_up), 5000, "back");
        data_both_ways(400, 800, 3, "data");
    }
}


static void s_old_data(void) // what was sent while there was no link is too old to be sent on once it is back
{
    static const char* const levels[] = { "off", "strong" };
    for (int privacy = 0; privacy < 2; privacy++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 23 + privacy);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", levels[privacy] } });
        tFeed gcs = { 0, 0, 115200, 100, 20 }, fc = { 1, 1, 115200, 100, 20 };
        feeds = { &gcs, &fc };
        for (int i = 0; i < 4; i++) {
            tTake at_fc(1, &gcs), at_gcs(0, &fc);
            set_path(200);
            run_ms(3000 + 4000 * i);
            set_path(80);
            run_ms(3000);
            at_fc.Do(); at_gcs.Do();
            char s[100];
            snprintf(s, sizeof(s), "privacy %s, %d s without a link: at most %.0f ms old from ground, %.0f to it", levels[privacy], 3 + 4 * i, at_fc.late_max / 1e6, at_gcs.late_max / 1e6);
            check(std::max(at_fc.late_max, at_gcs.late_max) < 2000 * MS && at_fc.got > 200 && at_gcs.got > 200, s);
        }
        set_path(200);
        gcs.bytes_per_s = 1000; // more than the queues hold
        run_ms(5000);
        feeds.clear();
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), "without a link, after much data: +++ opens the command line");
    }
}


// how long a receiver takes to be back after 3 s out of range: 12 times, each at another point of the hops
static void back_times(const char* what, int ms_max)
{
    int sum = 0, most = 0, num = 0;
    for (int i = 0; i < 12; i++) {
        W.path_db[0][1] = W.path_db[1][0] = 200;
        run_ms(3000 + 137 * i);
        W.path_db[0][1] = W.path_db[1][0] = 80;
        int ms = run_until_true(30000, all_up);
        if (ms < 0) ms = 30000;
        sum += ms; num++;
        most = std::max(most, ms);
    }
    char s[100];
    snprintf(s, sizeof(s), "%s: back after %d ms on average, %d at most", what, sum / num, most);
    check(most <= ms_max, s);
}


template <int NUM> static void s_back(void)
{
    static const char* const names[] = { "", "1", "2" };
    static const char* const schemes[] = { "single", "dual redund", "dual bonded" };
    static const char* const levels[] = { "off", "light" };
    for (int privacy = 0; privacy < 2; privacy++) {
        for (int i = 0; i < 4 - NUM; i++) {
            for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
            world_init(NUM, 80 + i);
            bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", names[NUM] }, { "Radio Scheme", schemes[i] }, { "Privacy", levels[privacy] } });
            char s[80];
            snprintf(s, sizeof(s), "%d receivers, %s, privacy %s", NUM, schemes[i], levels[privacy]);
            back_times(s, 1500);
        }
    }
}


static void s_restart(void) // the power of either end goes and comes back
{
    world_init(1, 22);
    bind_all({ { "Bind Phrase", "simula" }, { "Privacy", "max" } });
    for (int i = 0; i < 6; i++) {
        int n = i & 1;
        power_off(n);
        run_ms((i < 4) ? 300 : 5000);
        power_on(n);
        check_ms(run_until_true(15000, all_up), 15000, (n) ? "the receiver restarted, connected" : "the ground radio restarted, connected");
        data_both_ways(400, 800, 3, "data");
    }
}


static void s_stands_still(void) // an end's processor has something else to do for a while, as a flash that is erased
{
    world_init(1, 24);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    static const int still_ms[] = { 25, 60, 110, 230, 400, 700, 1000 };
    for (int far = 0; far < 2; far++) {
        set_path((far) ? 112 : 40); // near, a frame is heard on the channels beside its own too
        for (int n = 0; n < 2; n++) {
            int worst = 100, down = 0;
            for (int ms : still_ms) {
                run_ms(1500);
                get(n, "stands_still", ms);
                run_ms(ms + 100);
                for (int k = 0; k < 20; k++) { run_ms(100); if (!all_up()) down += 100; }
                int lq = std::min(get(0, "lq"), get(1, "lq"));
                worst = std::min(worst, lq);
                if (lq < 90) printf("       %d ms: LQ %d\n", ms, lq);
            }
            char s[120];
            snprintf(s, sizeof(s), "%s stands still, %s: LQ %d at least a second later, %d ms without the link", (n) ? "the receiver" : "the ground radio", (far) ? "far" : "near", worst, down);
            check(worst >= 90 && !down, s);
        }
        for (int n = 0; n < 2; n++) { // so long that the other end gives the link up
            for (int ms : { 1300, 1700, 2600 }) {
                {
                    tFeed gcs = { 0, 0, 115200, 1500, 100 }, fc = { 1, 1, 115200, 1500, 100 };
                    feeds = { &gcs, &fc };
                    run_ms(500);
                    get(n, "stands_still", ms);
                    run_ms(ms + 1500);
                    gcs.bytes_per_s = fc.bytes_per_s = 0;
                    run_ms(1000);
                    feeds.clear();
                }
                check(all_up(), "for longer: the link is back");
                data_both_ways(300, 300, 2, "data");
            }
        }
    }
}


// the same with keys, whose frames tell their time: an end whose clock is wrong takes the other one's frames for old ones.
// The receivers are away until their next channel comes again: they hear a frame before they made up for the time
template <int NUM, int RELAY> static void s_stands_still_keyed(void)
{
    static const char* const count[] = { "", "1", "2", "3" };
    static const char* const modes[] = { "Fast", "Medium" };
    for (int m = 0; m < 2; m++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(NUM, 26 + m);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", modes[m] }, { "Privacy", "strong" }, { "Rx Count", count[NUM] }, { "Relay", (RELAY) ? "auto" : "off" } });
        int longest[2] = {};
        for (int i = 0; i < 60; i++) {
            int n = (i % 5) ? 1 + i % NUM : 0;
            int cycle_ms = get(n, "cycle_ms"), ms = 100 + 41 * (i % 30);
            run_ms(1000 + 7 * i);
            for (int k = 0; n && k < 4000; k++) {
                ms = get(n, "comes_again") * cycle_ms;
                if (ms > 400 && ms < 1300 && get(n, "taken")) break;
                run_ms(2);
            }
            get(n, "stands_still", ms);
            run_ms(ms);
            int down = 0;
            for (int k = 0; k < 20; k++) { run_ms(100); if (!all_up()) down += 100; }
            int back = run_until_true(30000, all_up);
            if (back < 0) { check(false, "the link is back"); return; }
            longest[n > 0] = std::max(longest[n > 0], down + back);
            if (i % 10 == 9) data_both_ways(100, 100, 3, "data");
        }
        char s[120];
        snprintf(s, sizeof(s), "%s, the ground radio away for up to 1.3 s: the longest without the link", modes[m]);
        check_ms(longest[0], 2500, s);
        snprintf(s, sizeof(s), "%s, a receiver away for up to 1.3 s: the longest without the link", modes[m]);
        check_ms(longest[1], 1000, s);

        int most = 0;
        for (int i = 0; i < 12; i++) { // whatever took the clock ahead: it cannot tell an old frame from a new one any more
            run_ms(2000 + 37 * i);
            get(1 + i % NUM, "clock_ahead", 30 + 7 * i);
            run_ms(2500);
            most = std::max(most, run_until_true(60000, all_up));
        }
        snprintf(s, sizeof(s), "%s, a receiver whose clock is ahead: the longest without the link", modes[m]);
        check_ms(most, 4000, s);
    }
}


static struct { int64_t last, period; int late; } on_time; // the ground radio's frames

static void on_time_spy(const tSimFrame* f)
{
    if (f->node || f->radio) return;
    int64_t off = (f->t0 - on_time.last) % on_time.period;
    if (on_time.last && std::min(off, on_time.period - off) > 2 * MS) on_time.late++; else on_time.last = f->t0; // the clocks drift
}


template <int LR1121> static void s_sends_late(void) // the ground radio stands still when its frame is made and not out yet
{
    if (LR1121) board_tx = board_rx = "-lr";
    world_init(1, 25);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    int down_ms = 0, cycle_ms = get(0, "cycle_ms");
    on_time = { 0, cycle_ms * MS, 0 };
    air_spy = on_time_spy;
    for (int still_ms = 1; still_ms < 3 * cycle_ms; still_ms++) {
        run_ms(1000);
        for (int k = 0; k < 40000 && !get(0, "sends_next"); k++) run_until(W.now + MS / 20);
        if (!get(0, "sends_next")) return check(false, "a frame is about to go");
        get(0, "stands_still", still_ms);
        for (int k = 0; k < 150; k++) { run_ms(10); if (!all_up()) down_ms += 10; }
    }
    check(!down_ms, "never without the link");
    char s[60];
    snprintf(s, sizeof(s), "%d frames went late", on_time.late);
    check(!on_time.late, s);
    air_spy = nullptr;
    data_both_ways(400, 800, 5, "data");
}


template <int NUM> static void s_one_direction(void) // only one end hears the other for a while: that one keeps the link, the other gives it up
{
    static const char* const names[] = { "", "1", "2" };
    static const char* const levels[] = { "off", "signed", "light", "max" };
    static const char* const schemes[] = { "single", "dual bonded" };
    for (int i = 0; i < 4 * (3 - NUM); i++) {
        const char* level = levels[i % 4];
        const char* scheme = schemes[i / 4];
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(NUM, 26 + i);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", names[NUM] }, { "Radio Scheme", scheme }, { "Privacy", level } });
        for (int deaf = 0; deaf < 2; deaf++) {
            int most = 0;
            int whole = 0;
            for (int k = 0; k < 5; k++) {
                tFeed gcs = { 0, 0, 115200, 600, 50 }, fc = { 1, 1, 115200, 600, 50 };
                tTake at_gcs(0, &fc);
                feeds = { &gcs, &fc };
                run_ms(500);
                W.path_db[1 - deaf][deaf] = 200;
                run_ms(1200 + 97 * k);
                W.path_db[1 - deaf][deaf] = 70;
                int ms = run_until_true(5000, all_up);
                most = std::max(most, (ms < 0) ? 5000 : ms);
                gcs.bytes_per_s = fc.bytes_per_s = 0;
                run_ms(1500);
                feeds.clear();
                at_gcs.Do();
                if (!at_gcs.spoiled && !at_gcs.gap_num && at_gcs.got == fc.sent.size()) whole++;
            }
            char s[120];
            if (NUM == 1 && !deaf && i < 4) { // with two lanes nobody knows what of lane B's is there
                snprintf(s, sizeof(s), "%s, privacy %s, what the receiver sent meanwhile is all there, %d times of 5", scheme, level, whole);
                check(whole == 5, s);
            }
            snprintf(s, sizeof(s), "%s, privacy %s, %s hears nothing: back after %d ms at most", scheme, level, (deaf) ? "the receiver" : "the ground radio", most);
            check(most <= 1500, s);
            data_both_ways(300, 300, 2, "data");
        }
    }
}


// a radio chip that stays busy for ever, or one that starts over by itself and is set to nothing: it is set up again, and
// the link goes on
template <int RESTARTS, int BOARD> static void s_radio_hangs(void)
{
    const char* const fault = (RESTARTS) ? "radio_restarts" : "radio_hangs";
    world_init(1, 23);
    if (BOARD) board_tx = board_rx = (BOARD == 1) ? "-1r" : "-lr"; // -1r: a reset for one is one for both
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    int starts[2] = { get(0, "starts"), get(1, "starts") };
    int down_ms = 0;
    for (int i = 0; i < 12; i++) { // one radio, then both, at any time of the cycle
        int n = i & 1;
        get(n, fault, (i >> 1) & 1);
        if (i >= 8) get(n, fault, 1 - ((i >> 1) & 1));
        for (int k = 0; k < 307; k++) { run_ms(10); if (!all_up()) down_ms += 10; }
        check(all_up(), (n) ? "the receiver's chip" : "the ground radio's chip");
    }
    char s[80];
    snprintf(s, sizeof(s), "without the link for %d ms, 12 times", down_ms);
    check(!down_ms, s);
    data_both_ways(400, 800, 5, "data");
    check(has(type(0, "+++", 1500), "OK") && has(type(0, "log;", 500), "hung or restarted"), "the log tells of it");
    type(0, "exit;", 300);
    if (RESTARTS) return;

    for (int i = 0; i < 4; i++) { // the other end hears it on the one channel that is left
        int n = i & 1;
        get(n, "radio_dead", i >> 1);
        run_ms(5000);
        check(all_up(), (n) ? "a radio of the receiver is dead: connected" : "a radio of the ground radio is dead: connected");
        data_both_ways(300, 300, 3, "data");
        get(n, "radio_well", i >> 1);
        run_ms(61000);
        check(all_up(), "it works again: connected");
    }
    check(get(0, "starts") == starts[0] && get(1, "starts") == starts[1], "nothing started over");
}


template <int LEVEL> static void s_privacy(void)
{
    static const char* const names[] = { "off", "signed", "light", "strong", "max" };
    world_init(1, 30 + LEVEL);
    bind_all({ { "Bind Phrase", "simula" }, { "Privacy", names[LEVEL] } });
    set_loss(0.1);
    data_both_ways(500, 1000, 10, names[LEVEL]);
}


// Mode = Auto goes down the ladder as the signal fades, and up again; two LR1121: on 915 MHz or 2.4 GHz, on both at once
enum { AUTO_2P4 = 0, AUTO_BAND_2, AUTO_DUAL_BAND };
template <int BANDS> static void s_auto(void)
{
    world_init(1, 40 + 10 * BANDS);
    if (BANDS != AUTO_2P4) board_tx = board_rx = "-lr";
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", (BANDS == AUTO_2P4) ? "2.4" : (BANDS == AUTO_BAND_2) ? "915 US" : "915+2.4" }, { "Mode", "Auto" } });
    if (BANDS == AUTO_BAND_2) {
        for (int n = 0; n < 2; n++) set(n, { { "RF Band 2", "2.4" } });
        check_ms(run_until_true(20000, all_up), 20000, "with RF Band 2, connected");
        check(get(0, "band2") == 0 && get(1, "band2") == 0, "both know it");
    }
    const int farthest = (BANDS == AUTO_2P4) ? 128 : (BANDS == AUTO_BAND_2) ? 146 : 140;
    tFeed gcs = { 0, 0, 115200, 200, 40 }, fc = { 1, 1, 115200, 300, 60 };
    feeds = { &gcs, &fc };
    tTake at_fc(1, &gcs), at_gcs(0, &fc);

    int64_t down_ms = 0;
    int lowest = -1, modes = 0, last = -1;
    for (int db = 90; db <= farthest; db++) {
        set_path(db);
        for (int i = 0; i < 20; i++) {
            run_ms(100);
            if (!get(0, "connected")) down_ms += 100;
            int mode = get(0, "mode") + 100 * get(0, "band");
            if (mode != last) { printf("       %3d dB: mode %d, band %d\n", db, mode % 100, mode / 100); last = mode; modes++; }
        }
        if (get(0, "connected")) lowest = db;
    }
    printf("       the link held to %d dB, %d ms without it on the way\n", lowest, (int)down_ms);
    check(modes >= 2, "it changed the mode");
    check(lowest >= ((BANDS == AUTO_2P4) ? 119 : (BANDS == AUTO_BAND_2) ? 134 : 130), (BANDS == AUTO_BAND_2) ? "it got about as far as XLong does" : "it got about as far as Long does");
    for (int db = farthest; db >= 80; db--) {
        set_path(db);
        for (int i = 0; i < 20; i++) {
            run_ms(100);
            int mode = get(0, "mode") + 100 * get(0, "band");
            if (mode != last) { printf("       %3d dB: mode %d, band %d\n", db, mode % 100, mode / 100); last = mode; }
        }
    }
    check_ms(run_until_true(60000, all_up), 60000, "back in range");
    run_ms(10000);
    for (auto f : feeds) f->bytes_per_s = 0;
    run_ms(3000);
    feeds.clear();
    at_fc.Do(); at_gcs.Do();
    printf("       lost from ground:%s; to it:%s\n", at_fc.gaps.c_str(), at_gcs.gaps.c_str());
    check(!at_fc.spoiled && !at_gcs.spoiled && at_fc.gap_num == 1 && at_gcs.gap_num == 1, "once, out of range: the changes of the mode lost nothing");
    data_both_ways(500, 1000, 5, "data");
    if (BANDS != AUTO_BAND_2) return;
    W.jammer = { { -1, 900, 930, -40, 97 * MS, 65 * MS } };
    check_ms(run_until_true(20000, [] { return get(0, "band") == 0 && get(1, "band") == 0; }), 3000, "915 MHz disturbed: the link is on 2.4 GHz");
    data_both_ways(500, 1000, 20, "data there");
    check(get(0, "band") == 0, "it stays");
    W.jammer = { { -1, 2400, 2484, -40, 1000 * MS, 1000 * MS } };
    check_ms(run_until_true(30000, [] { return all_up() && get(0, "band") == 1; }), 30000, "all of 2.4 GHz jammed: they meet on 915 MHz");
    data_both_ways(500, 1000, 5, "data there");
}


// near and far in turn, with frames lost: every change of the mode is agreed on, and no data is lost with it
template <int LOSS> static void s_auto_steps(void)
{
    world_init(1, 41 + LOSS);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Auto" } });
    tFeed gcs = { 0, 0, 115200, 200, 40 }, fc = { 1, 1, 115200, 300, 60 };
    feeds = { &gcs, &fc };
    tTake at_fc(1, &gcs), at_gcs(0, &fc);
    int last = get(0, "mode"), modes = 0, away_ms = 0, away_most = 0, away = 0;
    for (int k = 0; k < 36000; k++) {
        int s = (k / 100) % 180; // up in 20 s, there for 70 s, down in 20 s, there for 70 s
        set_path((s < 20) ? 70 + 2 * s : (s < 90) ? 112 : (s < 110) ? 112 - 2 * (s - 90) : 70);
        set_loss((s < 90) ? LOSS / 100.0 : 0.02); // with more the link is not good enough to go up
        run_ms(10);
        if (!get(0, "connected") || !get(1, "connected")) { away_ms += 10; away += 10; away_most = std::max(away_most, away); continue; }
        if (away > 1500 || get(0, "mode") != last) printf("       %3d s of the round: mode %d to %d, %d ms without a link\n", s, last, get(0, "mode"), away);
        away = 0;
        if (get(0, "mode") != last) modes++;
        last = get(0, "mode");
    }
    printf("       %d changes of the mode, %d ms without a link on average, %d at most\n", modes, away_ms / std::max(modes, 1), away_most);
    check(modes >= 6, "it changes the mode");
    check(away_most < 1500, "each time the link is back soon");
    for (auto f : feeds) f->bytes_per_s = 0;
    run_ms(5000);
    feeds.clear();
    at_fc.Whole("from ground"); at_gcs.Whole("to ground");
}


// the same with two bands, two lanes on the one and a single radio on the other (868 MHz in the EU): what lane B had on its way
// goes on without lanes
template <int LOSS> static void s_auto_lanes(void)
{
    world_init(1, 48 + LOSS);
    board_tx = board_rx = "-lr";
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868" }, { "Region", "EU" }, { "Mode", "Auto" } });
    for (int n = 0; n < 2; n++) set(n, { { "RF Band 2", "2.4" } });
    check_ms(run_until_true(20000, all_up), 20000, "with RF Band 2, connected");
    tFeed gcs = { 0, 0, 115200, 500, 250 }, fc = { 1, 1, 115200, 700, 350 };
    feeds = { &gcs, &fc };
    tTake at_fc(1, &gcs), at_gcs(0, &fc);
    int last = get(0, "band"), bands = 0, with_lanes = 0, away_ms = 0;
    for (int k = 0; k < 30000; k++) {
        int s = (k / 100) % 60; // up in 15 s, there for 15 s, down in 15 s, there for 15 s
        set_path((s < 15) ? 70 + 3 * s : (s < 30) ? 115 : (s < 45) ? 115 - 3 * (s - 30) : 70);
        set_loss(LOSS / 100.0);
        int lanes = get(0, "lanes");
        gcs.bytes_per_s = fc.bytes_per_s = (lanes == 2) ? 3000 : 300; // so that lane B has some
        run_ms(10);
        if (!all_up()) away_ms += 10;
        if (get(0, "band") == last) continue;
        last = get(0, "band");
        bands++;
        if (lanes == 2) with_lanes++;
    }
    printf("       %d changes of the band, %d of them out of two lanes\n", bands, with_lanes);
    check(with_lanes >= 4, "out of two lanes");
    check(!away_ms, "the link is never lost with it");
    for (auto f : feeds) f->bytes_per_s = 0;
    run_ms(5000);
    feeds.clear();
    at_fc.Whole("from ground"); at_gcs.Whole("to ground");
}


// every change of the mode in the middle of a second where half the frames get lost, with a lot to send: the ends hear of it
// at other times, and what was on its way in two lanes still goes on, whole and in order. On 2.4 GHz, or to and from a band
// without lanes. On 2.4 GHz one end at a time is not heard: the receiver just before the change, and then the ground radio
template <int BANDS> static void s_auto_rough(void)
{
    world_init(1, 90 + BANDS);
    if (BANDS) board_tx = board_rx = "-lr";
    tSettings settings = { { "Bind Phrase", "simula" }, { "RF Band", (BANDS) ? "868" : "2.4" }, { "Mode", "Auto" } };
    if (BANDS) settings.push_back({ "Region", "EU" });
    const uint32_t fc_baud = (BANDS) ? 115200 : 230400; // a burst in one cycle
    bind_all(settings, { { "Rx Ser Baudrate", (BANDS) ? "115200" : "230400" } });
    if (BANDS) {
        for (int n = 0; n < 2; n++) set(n, { { "RF Band 2", "2.4" } });
        check_ms(run_until_true(20000, all_up), 20000, "with RF Band 2, connected");
    }
    run_ms(8000);
    const int far_db = (BANDS) ? 115 : 112;
    int changes = 0, stuck = 0, broken = 0;
    for (int i = 0; i < 120; i++) {
        uint32_t cycle_ms = get(0, "cycle_ms");
        bool lanes = (get(0, "lanes") == 2);
        if (!(i & 1) && cycle_ms > 40) continue; // it is not up yet
        tFeed gcs = { 0, 0, 115200, (cycle_ms < 100) ? 400u : 50u, 50 };
        const uint32_t fc_bytes_per_s = (cycle_ms < 20 && lanes) ? 5000 : (cycle_ms < 100) ? 400 : 50;
        tFeed fc = { 1, 1, fc_baud, fc_bytes_per_s, (!lanes) ? 50u : (BANDS) ? 350u : 160u }; // a full frame in lane A and little in lane B, or full ones in both
        feeds = { &gcs, &fc };
        tTake at_fc(1, &gcs), at_gcs(0, &fc);
        int mode = get(0, "mode");
        set_path((i & 1) ? 75 : far_db);
        for (int k = 0, rough = 0; k < 3000 && get(0, "mode") == mode; k++) {
            if (get(0, "move") && BANDS) rough = 50;
            set_loss((rough && rough--) ? 0.5 : 0);
            if (!BANDS && !(i & 1) && get(1, "move")) W.loss[1][0] = 1;
            fc.bytes_per_s = (get(1, "serial_in") > 1000) ? 0 : fc_bytes_per_s; // it stops when the receiver has enough
            run_ms(10);
        }
        if (get(0, "mode") != mode) changes++;
        set_loss((BANDS) ? 0.5 : 0);
        if (!BANDS && !(i & 1)) { W.loss[0][1] = 1; W.loss[1][0] = 0; }
        gcs.bytes_per_s = fc.bytes_per_s = 50; // no more than the slowest takes
        run_ms(120);
        if (!BANDS) set_loss(0);
        run_ms(500);
        set_loss(0);
        for (auto f : feeds) f->bytes_per_s = 0;
        size_t left;
        do { // what waited in the radios
            left = W.node[0].out.size() + W.node[1].out.size();
            run_ms(3000);
        } while (W.node[0].out.size() + W.node[1].out.size() != left);
        feeds.clear();
        at_fc.Do(); at_gcs.Do();
        bool all = (at_fc.got == gcs.sent.size() && at_gcs.got == fc.sent.size());
        if (!all) printf("       %3d: mode %d to %d, lost from ground:%s, to it:%s, %u and %u never came\n", i, mode, get(0, "mode"), at_fc.gaps.c_str(), at_gcs.gaps.c_str(), (int)gcs.sent.size() - at_fc.got - at_fc.lost, (int)fc.sent.size() - at_gcs.got - at_gcs.lost);
        if (!all && all_up() && !at_fc.gap_num && !at_gcs.gap_num) stuck++; else if (!all) broken++;
        if (!all) { power_off(0); power_off(1); run_ms(300); power_on(0); power_on(1); run_until_true(20000, all_up); run_ms(8000); }
    }
    char s[120];
    snprintf(s, sizeof(s), "%d changes of the mode: %d times the data stopped for good, %d times some was missing", changes, stuck, broken);
    check(changes >= 60 && !stuck && !broken, s);
}


// lost for a while and back, near and far: the ends meet again soon in every region, also where one of the modes they look
// for each other in has frames of half a second
template <int REGION> static void s_auto_return(void)
{
    world_init(1, 49 + REGION);
    board_tx = board_rx = "-lr";
    tSettings settings = { { "Bind Phrase", "simula" }, { "RF Band", "868" }, { "Mode", "Auto" } };
    if (REGION) settings.push_back({ "Region", "EU" });
    bind_all(settings);
    for (int n = 0; n < 2; n++) set(n, { { "RF Band 2", "2.4" } });
    check_ms(run_until_true(20000, all_up), 20000, "with RF Band 2, connected");
    static const int away_most_ms[2][3] = { { 5000, 5000, 5000 }, { 9000, 9000, 9000 } };
    int k = 0;
    for (int db : { 75, 115, 130 }) {
        double sum = 0;
        int most = 0;
        for (int i = 0; i < 6; i++) {
            set_path(75);
            run_ms(6000); // up to the fastest
            set_path(220);
            run_ms(3000 + 3300 * i);
            set_path(db);
            int ms = run_until_true(60000, all_up);
            if (ms < 0) ms = 60000;
            sum += ms;
            most = std::max(most, ms);
        }
        char s[80];
        snprintf(s, sizeof(s), "back at %d dB: %.1f s on average, at most", db, sum / 6e3);
        check_ms(most, away_most_ms[REGION][k++], s);
    }
}


// the ground radio starts again, at any moment of the turns both take without a link: once there is one it stays, also when
// the receiver was about to look elsewhere and does not know yet that it was heard
static void s_auto_back(void)
{
    world_init(1, 51);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Auto" } });
    int gone = 0, apart = 0, most = 0;
    for (int i = 0; i < 90; i++) {
        run_ms(3000 + 37 * i % 700);
        power_off(0);
        run_ms(100 + 67 * i % 3000);
        power_on(0);
        int ms = run_until_true(20000, all_up);
        if (ms < 0) { check(false, "connected"); return; }
        most = std::max(most, ms);
        int lost_ms = 0, apart_ms = 0;
        for (int k = 0; k < 2500; k += 10) {
            run_ms(10);
            if (!all_up()) lost_ms += 10;
            if (get(0, "mode") != get(1, "mode")) apart_ms += 10;
        }
        if (lost_ms) gone++;
        if (apart_ms > 300) apart++;
    }
    printf("       90 starts, connected after %d ms at most, %d times gone again, %d times in two modes\n", most, gone, apart);
    check(!gone && !apart, "once it is there the link stays");
}


// the longest time without data at a device's port, where some is due every few ms
static int longest_pause_ms(int n, size_t from)
{
    auto& out = W.node[n].out;
    int64_t most = 0;
    for (size_t i = from + 1; i < out.size(); i++) most = std::max(most, out[i].t - out[i - 1].t);
    return most / MS;
}


// the signal goes away and comes back, slowly, fast, and at once: the mode is changed before the link is lost, no data is
// lost with it and none waits long
template <int MODE> static void s_auto_fade(void)
{
    world_init(1, 45 + MODE);
    tSettings settings = { { "Bind Phrase", "simula" }, { "Mode", "Auto" } };
    if (MODE) settings.push_back({ "Privacy", "strong" });
    bind_all(settings);
    for (int slope : { 1, 2, 3, 5, 10, 20, 40, 1000 }) {
        set_path(75);
        run_ms(8000);
        int fastest = get(0, "mode");
        tFeed gcs = { 0, 0, 115200, 2000, 40 }, fc = { 1, 1, 115200, 2000, 40 };
        feeds = { &gcs, &fc };
        tTake at_fc(1, &gcs), at_gcs(0, &fc);
        run_ms(500);
        size_t from[2] = { W.node[0].out.size(), W.node[1].out.size() };
        int away_ms = 0, last = fastest, modes = 0;
        int64_t t = W.now;
        auto go = [&](int64_t until) {
            while (W.now < until) {
                double s = (W.now - t) / 1e9, fade_s = 41.0 / slope;
                set_path((s < fade_s) ? 75 + slope * s : (s < fade_s + 5) ? 116 : std::max(75.0, 116 - slope * (s - fade_s - 5)));
                run_ms(1);
                if (!get(0, "connected") || !get(1, "connected")) away_ms++;
                if (get(0, "mode") != last) { last = get(0, "mode"); modes++; }
            }
        };
        go(t + (int64_t)((41.0 / slope + 5) * 1e9));
        int slowest = last;
        go(t + (int64_t)((82.0 / slope + 11) * 1e9));
        for (auto f : feeds) f->bytes_per_s = 0;
        run_ms(1000);
        feeds.clear();
        int pause[2] = { longest_pause_ms(0, from[0]), longest_pause_ms(1, from[1]) };
        printf("       %4d dB/s: mode %d, %d and %d, %d changes; %d ms without a link, %d ms without data at the most\n", slope, fastest, slowest, last, modes, away_ms, std::max(pause[0], pause[1]));
        check(!away_ms, "the link stayed");
        check(std::max(pause[0], pause[1]) < 1000, "the data did not wait long");
        check(last == fastest, "it is as fast as before");
        at_fc.Whole("from ground"); at_gcs.Whole("to ground");
    }
}


template <int NUM> static void s_receivers(void) // several receivers; one goes away and comes back
{
    static const char* const names[] = { "", "1", "2", "3", "4" };
    world_init(NUM, 50 + NUM);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", names[NUM] } });
    printf("       a cycle of %d ms\n", get(0, "cycle_ms"));
    data_both_ways(200, 200, 10, "data");
    set_loss(0.1);
    data_both_ways(150, 150, 15, "one of 10 frames lost");
    set_loss(0);

    power_off(NUM);
    check_ms(run_until_true(5000, [] { return !get(0, "slot", NUM - 1); }), 5000, "the last one is off, the ground radio says so");
    bool others = true;
    for (int n = 1; n < NUM; n++) if (!get(0, "slot", n - 1) || !get(n, "connected")) others = false;
    check(others, "the others stay connected");
    run_ms(3000);
    power_on(NUM);
    check_ms(run_until_true(20000, all_up), 20000, "it is back");
    data_both_ways(200, 200, 5, "data");
}


static void s_receivers_mixed(void) // the last one bound has one radio, the others two: they still get each frame on two channels
{
    world_init(3, 61);
    board_of[3] = "-1";
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "3" } });
    check(get(0, "scheme") == 2 && get(1, "scheme") == 2 && get(2, "scheme") == 2, "the ends with two radios use both");
    check(get(3, "scheme") == 1, "the one with one radio has the first channel");
    data_both_ways(200, 200, 5, "data");
}


// two receivers, then only the first: how many radios it has says how the frames go out, not what the other one had
template <int FIRST> static void s_receivers_fewer(void)
{
    world_init(2, 62 + FIRST);
    board_of[(FIRST == 1) ? 1 : 2] = "-1";
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    check(get(0, "scheme") == 2, "with two receivers it sends on both channels");
    W.node[0].fn->set("Rx Count", "1");
    get(0, "pstore");
    run_ms(4000);
    power_off(2);
    check_ms(run_until_true(10000, [] { return get(0, "slot", 0) && get(1, "connected"); }), 10000, "the first one is connected");
    check(get(0, "scheme") == ((FIRST == 1) ? 1 : 3) && get(1, "scheme") == get(0, "scheme"), (FIRST == 1) ? "both ends use one channel" : "both ends are bonded");
    data_both_ways(200, 200, 5, "data", 1);
}


// the same phrase flashed into both, and no bind: they link, and still do after a save
static void s_never_bound(void)
{
    world_init(1, 64);
    power_on(0);
    power_on(1);
    run_ms(1500);
    for (int n : { 0, 1 }) set(n, { { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    check_ms(run_until_true(15000, all_up), 15000, "connected");
    for (const char* count : { "2", "1", "1" }) {
        W.node[0].fn->set("Rx Count", count);
        get(0, "pstore");
        run_ms(3000);
        check_ms(run_until_true(15000, all_up), 15000, (std::string("saved, connected: Rx Count = ") + count).c_str());
        check(get(1, "scheme") == get(0, "scheme"), "both ends use as many radios");
        data_both_ways(200, 200, 3, "data");
    }
}


static void s_receivers_far(void) // one of them is far away: what goes to all waits for it, not for ever
{
    world_init(3, 60);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "3" } });
    for (int i = 0; i < 4; i++) {
        W.path_db[0][2] = W.path_db[2][0] = (i & 1) ? 70 : 200;
        run_ms(4000);
        check(get(0, "slot", 0) && get(0, "slot", 2), "the near ones are connected");
        check(get(0, "slot", 1) == (i & 1), (i & 1) ? "the far one is back" : "the far one is lost");
        if (i & 1) data_both_ways(150, 150, 5, "data");
    }
}


//-- Relay: the receivers pass each other's frames on


static const tSettings net_settings(const char* count, const char* mode = "Fast", const char* net = "auto", const char* privacy = "off", const char* scheme = "single")
{
    return { { "Bind Phrase", "simula" }, { "Mode", mode }, { "Rx Count", count }, { "Relay", net }, { "Radio Scheme", scheme }, { "Privacy", privacy } };
}

static void net_print(void)
{
    printf("       ");
    for (int n = 1; n < W.num; n++) {
        printf("receiver %d: ", n);
        if (get(0, "net_hidden", n - 1)) printf("by %d", get(0, "net_via", n - 1) + 1); else printf("itself");
        printf(", %d %% without help, repeated %d; ", get(0, "net_direct", n - 1) * 100 / 255, get(n, "net_repeated"));
    }
    printf("\n");
}


template <int LEVEL> static void s_net(void) // nobody, then one, then two of three hear the ground radio only through the first
{
    world_init(3, 300 + LEVEL);
    bind_all(net_settings("3", "Fast", "auto", (LEVEL) ? "max" : "off"));
    data_both_ways(150, 150, 6, "all of them near");
    net_print();
    for (int far = 3; far > 1; far--) {
        path(0, far, 200);
        run_ms(3000);
        check(all_up(), (far == 3) ? "the third one is hidden: connected" : "the second one as well: connected");
        data_both_ways(100, 100, 8, "data");
        net_print();
    }
    power_off(3);
    check_ms(run_until_true(8000, [] { return !get(0, "slot", 2); }), 8000, "the third one is off");
    power_on(3);
    check_ms(run_until_true(12000, all_up), 12000, "it starts again, hidden");
    power_off(0);
    run_ms(500);
    power_on(0);
    check_ms(run_until_true(12000, all_up), 12000, "the ground radio starts again, with two hidden ones");
    data_both_ways(100, 100, 8, "data");
    path(0, 2, 70);
    path(0, 3, 70);
    check_ms(run_until_true(10000, [] { return !get(0, "net_hidden", 1) && !get(0, "net_hidden", 2); }), 10000, "near again, without help");
    data_both_ways(150, 150, 6, "data");
    net_print();
}


static void s_net_bind(void) // a receiver that has Relay on already binds again: in the middle of the turns, and while it hears nobody
{
    world_init(2, 305);
    bind_all(net_settings("2"));
    int longest = 0;
    for (int i = 0; i < 12; i++) {
        run_ms(500 + 137 * i);
        get(0, "start_bind", 1);
        if (i & 1) run_ms(3000); // the ground radio is gone for it
        get(2, "start_bind");
        run_ms(200);
        int ms = run_until_true(20000, [] { return !get(0, "bind") && !get(2, "bind"); });
        if (ms < 0) { check(false, "it binds"); return; }
        if (ms > longest) longest = ms;
        check_ms(run_until_true(12000, all_up), 12000, "both are there");
    }
    check_ms(longest, 9000, "12 binds: the longest");
}


template <int MODE> static void s_net_messages(void) // messages to and from a hidden receiver
{
    const char* modes[] = { "transparent", "mavlink", "mavlinkX" };
    world_init(2, 306 + MODE);
    bind_all(net_settings("2", "Medium"), { { "Rx Ser Link Mode", modes[MODE] } });
    std::vector<uint8_t> t0 = from_ground(false, 100000), t1 = telemetry(0, 100000), t2 = telemetry(0, 100000);
    for (int hidden = 0; hidden < 2; hidden++) {
        if (hidden) { path(0, 2, 200); run_ms(5000); }
        for (int rate : { 60, 180 }) {
            tFeed gcs = { 0, 0, 115200, (uint32_t)rate, 10 }, fc1 = { 1, 1, 115200, (uint32_t)rate, 10 }, fc2 = { 2, 2, 115200, (uint32_t)rate, 10 };
            gcs.own = t0;
            fc1.own = t1;
            fc2.own = t2;
            tTakeMessages at_fc1(1, &gcs), at_fc2(2, &gcs), of_fc1(0, &fc1), of_fc2(0, &fc2);
            feeds = { &gcs, &fc1, &fc2 };
            run_ms(15000);
            for (auto f : feeds) f->LastWhole();
            run_ms(3000);
            feeds.clear();
            printf("       %s, %d bytes/s each\n", (hidden) ? "the second one is hidden" : "both near", rate);
            at_fc1.Most("from ground to the first", 100);
            at_fc2.Most("from ground to the second", 100);
            of_fc1.Most("to ground from the first", 100);
            of_fc2.Most("to ground from the second", 100);
        }
    }
}


static void s_net_two_ways(void) // four receivers, two of them hidden, each behind another one
{
    world_init(4, 310);
    path(0, 3, 200); path(0, 4, 200); path(1, 4, 200); path(2, 3, 200); path(3, 4, 200);
    path(0, 3, 70); path(0, 4, 70); // to bind
    bind_all(net_settings("4"));
    path(0, 3, 200); path(0, 4, 200);
    run_ms(4000);
    check(all_up(), "all are connected");
    check(get(0, "net_via", 2) == 0 && get(0, "net_via", 3) == 1, "each over the one it hears");
    data_both_ways(80, 80, 8, "data");
    net_print();
    power_off(0);
    run_ms(500);
    power_on(0);
    check_ms(run_until_true(15000, all_up), 15000, "the ground radio starts again");
    data_both_ways(80, 80, 8, "data");
}


static void s_net_two(void) // two receivers
{
    world_init(2, 311);
    bind_all(net_settings("2"));
    data_both_ways(200, 200, 5, "both near");
    for (int far = 1; far < 3; far++) {
        path(0, far, 200);
        run_ms(3000);
        check(all_up(), "one is hidden: connected");
        data_both_ways(100, 100, 8, "data");
        net_print();
        int lq[3] = { get(0, "slot_lq", 0), get(0, "slot_lq", 1), get(0, "lq_serial") };
        printf("       LQ %d and %d, serial %d\n", lq[0], lq[1], lq[2]);
        check(lq[0] >= 90 && lq[1] >= 90 && lq[2] >= 90, "cycles without a turn do not count as lost");
        path(0, far, 70);
        run_ms(2000);
    }
}


static void s_net_eu(void) // Relay = auto where the region leaves no time for it: the link is as with it off
{
    board_tx = board_rx = "-lr";
    world_init(2, 315);
    auto s = net_settings("2");
    s.push_back({ "RF Band", "868" });
    s.push_back({ "Region", "EU" });
    bind_all(s);
    check(!get(0, "net") && !get(1, "net") && !get(2, "net"), "off on 868 MHz");
    data_both_ways(20, 20, 10, "data");
    set(0, { { "RF Band", "2.4" } });
    for (int n : { 1, 2 }) set(n, { { "RF Band", "2.4" } });
    check_ms(run_until_true(20000, all_up), 20000, "connected on 2.4 GHz");
    check(get(0, "net") && get(1, "net") && get(2, "net"), "on there");
}


static void s_net_silent(void) // a receiver that only listens, in the slot of one that answers
{
    world_init(3, 316);
    W.num = 3;
    bind_all(net_settings("2"));
    W.num = 4;
    power_on(3);
    run_ms(1500);
    set(3, { { "Rx Downlink", "off" } });
    get(0, "start_bind", 0);
    get(3, "start_bind");
    run_ms(200);
    run_until_true(20000, [] { return !get(0, "bind") && !get(3, "bind") && get(3, "connected"); });
    path(0, 2, 200);
    run_ms(5000);
    int sent = W.node[3].sent;
    check(get(0, "slot", 0) && get(0, "slot", 1) && get(2, "connected") && get(3, "connected"), "the second one is hidden: connected, and so is the silent one");
    data_both_ways(100, 100, 8, "data", 2);
    char s[60];
    snprintf(s, sizeof(s), "the silent one has sent %d frames", W.node[3].sent - sent);
    check(W.node[3].sent == sent, s);
}


template <int REDUNDANT> static void s_net_radios(void) // boards with two radios: they listen with both, and send with one or both
{
    world_init(3, 313 + REDUNDANT);
    bind_all(net_settings("3", "Fast", "auto", "off", (REDUNDANT) ? "dual redund" : "single"));
    data_both_ways(150, 150, 5, "all near");
    path(0, 3, 200);
    run_ms(3000);
    check(all_up(), "the third one is hidden: connected");
    data_both_ways(100, 100, 8, "data");
    net_print();
    power_off(3);
    run_ms(3000);
    power_on(3);
    check_ms(run_until_true(20000, all_up), 20000, "it starts again, hidden");
    W.antenna_db[1][0] = 60; // the one in between has one antenna left
    run_ms(2000);
    data_both_ways(100, 100, 8, "one antenna of the one in between is broken");
    W.antenna_db[1][0] = 0;
    path(2, 3, 200); // no other one can help
    for (int radio = 0; radio < 2; radio++) { // it does not wait for the end of what that one never sends
        get(1, "radio_dead", radio);
        run_ms(3000);
        int down = 0;
        for (int i = 0; i < 100; i++) { run_ms(100); if (!all_up()) down++; }
        char s[90];
        snprintf(s, sizeof(s), "a radio of the one in between is dead: %d ms without all of them", 100 * down);
        check(!down, s);
        get(1, "radio_well", radio);
        run_ms(61000);
    }
}


static void s_net_cut(void) // a frame that is lost was heard by the other one, or not: its payload comes once, and whole
{
    world_init(2, 340);
    bind_all(net_settings("2"));
    for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) W.loss[a][b] = 0.3;
    W.loss[0][2] = W.loss[2][0] = 0.7;
    data_both_ways(100, 300, 40, "data");
    net_print();
}


static void s_net_moves(void) // the way to a receiver goes and comes back while the data flows, and so does the one in between
{
    world_init(4, 312);
    bind_all(net_settings("4"));
    tFeed gcs = { 0, 0, 115200, 60, 20 };
    std::vector<tFeed> fc;
    for (int n = 1; n <= 4; n++) fc.push_back({ n, (uint8_t)(n % 4), 115200, 60, 20 });
    feeds = { &gcs };
    for (auto& f : fc) feeds.push_back(&f);
    std::vector<tTake> takes;
    for (int n = 1; n <= 4; n++) if (n != 3) { takes.push_back(tTake(n, &gcs)); takes.push_back(tTake(0, &fc[n - 1])); }
    run_ms(1000);
    struct { const char* what; void (*go)(void); int ms; } steps[] = {
        { "all near", [] {}, 3000 },
        { "the fourth goes, at once", [] { path(0, 4, 200); }, 6000 },
        { "back", [] { path(0, 4, 70); }, 6000 },
        { "the fourth goes again, the third is its best way", [] { path(0, 4, 200); path(3, 4, 60); }, 6000 },
        { "the third is off", [] { power_off(3); }, 8000 },
        { "and on", [] { power_on(3); }, 8000 },
        { "the first is hidden too", [] { path(0, 1, 200); }, 8000 },
        { "all near again", [] { path(0, 1, 70); path(0, 4, 70); }, 6000 },
    };
    for (auto& s : steps) {
        size_t from[5];
        for (int n = 1; n <= 4; n++) from[n] = W.node[n].out.size();
        s.go();
        run_ms(s.ms);
        int pause = 0;
        printf("       %s: ", s.what);
        for (int n = 1; n <= 4; n++) {
            int ms = longest_pause_ms(n, from[n]);
            printf("%d, ", ms);
            if (n != 3) pause = std::max(pause, ms);
        }
        printf("ms without data at most\n");
        check(pause < 1000, "no long silence");
    }
    for (auto f : feeds) f->bytes_per_s = 0;
    run_ms(3000);
    feeds.clear();
    const char* const names[] = { "receiver 1 from ground", "receiver 1 to ground", "receiver 2 from ground", "receiver 2 to ground", "receiver 4 from ground", "receiver 4 to ground" };
    for (size_t i = 0; i < takes.size(); i++) takes[i].Whole(names[i]);
}


// everybody moves about, with shadows, near the end of the range: what the network brings
struct tNetArea { double up, down, direct, by_one, by_more; int away; }; // the last ones: how much of the time there is a way

static tNetArea net_area(const char* net, int seed, double side, int seconds)
{
    world_init(4, 320);
    bind_all(net_settings("4", "Long", net));
    float even = get(0, "power") - (NOISE_DBM - 7.5f);
    srand48(seed);
    auto gauss = [] { return sqrt(-2 * log(1 - drand48())) * cos(2 * M_PI * drand48()); };
    double x[5], y[5], to_x[5], to_y[5], shadow[5][5];
    for (int n = 0; n < 5; n++) {
        x[n] = drand48() * side; y[n] = drand48() * side; to_x[n] = drand48() * side; to_y[n] = drand48() * side;
        for (int m = 0; m < 5; m++) shadow[n][m] = 6 * gauss();
    }
    x[0] = side / 2; y[0] = 0;
    double step = 0.1;
    auto move = [&] {
        for (int n = 1; n < 5; n++) {
            double dx = to_x[n] - x[n], dy = to_y[n] - y[n], d = hypot(dx, dy);
            if (d < 30) { to_x[n] = drand48() * side; to_y[n] = drand48() * side; } else { x[n] += dx / d * 15 * step; y[n] += dy / d * 15 * step; }
        }
        for (int n = 0; n < 5; n++) for (int m = 0; m < n; m++) {
            shadow[n][m] += -shadow[n][m] * step / 8 + 6 * sqrt(2 * step / 8) * gauss();
            path(n, m, even - std::min(40.0, 27 * log10(3000 / std::max(10.0, hypot(x[n] - x[m], y[n] - y[m])))) + shadow[n][m]);
        }
    };
    tFeed gcs = { 0, 0, 115200, 20, 20 };
    std::vector<tFeed> fc;
    for (int n = 1; n <= 4; n++) fc.push_back({ n, (uint8_t)(n % 4), 115200, 20, 20 });
    feeds = { &gcs };
    for (auto& f : fc) feeds.push_back(&f);
    tNetArea a = {};
    for (int i = 0; i < 100; i++) { move(); run_ms(100); }
    std::vector<tTake> up, down;
    for (int n = 1; n <= 4; n++) { up.push_back(tTake(n, &gcs)); down.push_back(tTake(0, &fc[n - 1])); }
    for (int i = 0; i < seconds * 10; i++) {
        move();
        run_ms(100);
        int hops[5] = { 0, 9, 9, 9, 9 };
        for (int k = 0; k < 4; k++) for (int n = 1; n < 5; n++) for (int m = 0; m < 5; m++) if (m != n && W.path_db[m][n] < even) hops[n] = std::min(hops[n], hops[m] + 1);
        for (int n = 1; n <= 4; n++) {
            if (!get(0, "slot", n - 1)) a.away++;
            if (hops[n] <= 1) a.direct++;
            if (hops[n] <= 2) a.by_one++;
            if (hops[n] <= 4) a.by_more++;
        }
    }
    for (double* p : { &a.direct, &a.by_one, &a.by_more }) *p /= seconds * 0.4;
    for (int n = 0; n < 4; n++) {
        up[n].Do(); down[n].Do();
        a.up += 25.0 * up[n].got / (gcs.sent.size() - up[n].first);
        a.down += 25.0 * down[n].got / (fc[n].sent.size() - down[n].first);
    }
    a.away = a.away * 100 / (seconds * 40);
    feeds.clear();
    return a;
}

template <int NET> static void s_net_area(void)
{
    double side = (getenv("SIM_SIDE")) ? atof(getenv("SIM_SIDE")) : 4000;
    tNetArea a = net_area((NET) ? "auto" : "off", (getenv("SIM_SEED")) ? atoi(getenv("SIM_SEED")) : 1, side, 200);
    printf("       %.0f m, %s: %.1f %% to the receivers, %.1f %% from them, away %d %% of the time; a way: direct %.0f %%, over one %.0f %%, over more %.0f %%\n", side, (NET) ? "with" : "without", a.up, a.down, a.away, a.direct, a.by_one, a.by_more);
    if (NET) check(a.up > a.by_one - 8 && a.down > a.by_one - 8, "nearly all of what one in between can bring");
}


// somebody plays every answer again, late, louder than they are themselves
static void spy_late_answers(const tSimFrame* f)
{
    if (!f->node || f->node == 3 || f->node >= W.num) return;
    tSimFrame r = *f;
    r.t0 += 300 * MS;
    r.t1 += 300 * MS;
    r.node = SIM_NODES - 1;
    W.air.push_back(r);
}

// all of them start again, as after a store, while one is hidden already; data only some seconds later. LBT: they listen
// to the channel before each frame
template <int LBT> static void s_net_starts_hidden(void)
{
    static const char* const modes[] = { "Medium", "Fast" };
    int most = 0;
    for (int k = 0; k < ((LBT) ? 8 : 12); k++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        bool lr1121 = LBT || (k & 2), much = k % 4 != 3; // full frames of chips that begin late are over last
        board_tx = board_rx = (lr1121) ? "-lr" : "";
        world_init(2, 780 + k);
        auto settings = net_settings("2", modes[k & 1], "auto", (k % 3) ? "max" : "off");
        if (lr1121) settings.push_back({ "RF Band", "2.4" });
        if (LBT) { settings.push_back({ "Region", "EU" }); settings.push_back({ "most power", "" }); } // above 10 dBm
        bind_all(settings, (LBT) ? tSettings{ { "most power", "" } } : tSettings{});
        run_ms(2000 + 100 * k);
        if (LBT) check(get(0, "listens_first") && get(1, "listens_first") && get(2, "listens_first"), "they listen first");
        path(0, 2, 200);
        run_ms((k % 4) * 500);
        get(0, "pstore");
        run_ms(2500); // it stores and starts
        run_until_true(10000, all_up);
        run_ms(500 * k);
        size_t from = W.node[2].out.size();
        tFeed gcs = { 0, 0, 115200, 100, 66 }, fc = { 2, 1, 115200, (!much) ? 100u : (k & 1) ? 700u : 350u, 66 }, near = { 1, 2, 115200, 100, 66 };
        feeds = { &gcs, &fc, &near };
        tTake up(2, &gcs), down(0, &fc);
        run_ms(20000);
        int pause = longest_pause_ms(2, from);
        for (auto f : feeds) f->bytes_per_s = 0;
        run_ms(3000);
        feeds.clear();
        printf("       %s, %s, keys %d, data %d ms after it: a pause of %d ms, the ground radio %s it\n", modes[k & 1], (lr1121) ? "LR1121" : "SX1280", (k % 3) != 0, 500 * k, pause, (get(0, "slot", 1)) ? "hears" : "does not hear");
        up.Whole("from ground");
        down.Whole("to ground");
        most = std::max(most, pause);
    }
    check_ms(most, 2000, "the longest pause");
}


// a receiver without a link goes along with the others' answers: not for good with late ones. One that starts cannot know
// better: about 1 of 60 has no link while that goes on
static void s_net_late(void)
{
    static const char* const levels[] = { "signed", "max" };
    for (int start = 0; start < 2; start++) {
        int most = 0, sum = 0, long_ones = 0;
        for (int k = 0; k < 10; k++) {
            for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
            world_init(3, 760 + k);
            bind_all(net_settings("3", "Fast", "auto", levels[k & 1]));
            air_spy = spy_late_answers;
            if (start) power_off(3); else for (int n = 0; n < 3; n++) path(n, 3, 200);
            run_ms(3000 + k * 37);
            if (start) power_on(3); else for (int n = 0; n < 3; n++) path(n, 3, 70);
            int ms = run_until_true(20000, all_up);
            if (ms < 0) ms = 20000;
            most = std::max(most, ms);
            sum += ms;
            if (ms > 6000) long_ones++;
            air_spy = nullptr;
        }
        char s[120];
        snprintf(s, sizeof(s), "%s: connected after %d ms on average, %d at most", (start) ? "it starts" : "its link was gone", sum / 10, most);
        check(long_ones <= start, s);
    }
}


static void s_bonded(void) // two lanes; then one antenna, one channel is bad
{
    world_init(1, 70);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "dual bonded" } });
    check_ms(run_until_true(6000, [] { return get(0, "lanes") == 2; }), 6000, "two lanes");
    int up, down;
    data_most(10, &up, &down);
    printf("       at most %d bytes/s to the receiver and %d from it at once\n", up, down);
    data_both_ways(up / 3, down / 3, 10, "a third of it");
    set_loss(0.1);
    data_both_ways(up / 5, down / 5, 15, "one of 10 frames lost");
    set_loss(0);
    for (int radio = 0; radio < 2; radio++) {
        W.antenna_db[1][radio] = 60;
        run_ms(8000);
        check(get(0, "connected") && get(1, "connected"), (radio) ? "the receiver's second antenna is off: connected" : "the receiver's first antenna is off: connected");
        check(get(0, "lanes") == 1, "one frame on both radios");
        data_both_ways(200, 200, 5, "data");
        for (int n = 1; n >= 0; n--) { // also from the start
            power_off(n);
            run_ms(300);
            power_on(n);
            check_ms(run_until_true(15000, all_up), 15000, (n) ? "the receiver restarted, connected" : "the ground radio restarted, connected");
        }
        W.antenna_db[1][radio] = 0;
        check_ms(run_until_true(30000, [] { return get(0, "lanes") == 2; }), 30000, "the antenna is back, two lanes");
        data_both_ways(up / 3, down / 3, 5, "data");
    }
}


static void s_bonded_turbo(void) // the shortest cycle
{
    world_init(1, 77);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo" } });
    check_ms(run_until_true(6000, [] { return get(0, "lanes") == 2; }), 6000, "two lanes");
    data_both_ways(2000, 2000, 10, "data");
    set_loss(0.1);
    data_both_ways(2000, 2000, 20, "one of 10 frames lost");
}


static void s_bonded_turbo_plus(void)
{
    world_init(1, 78);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo+" }, { "Tx Ser Baudrate", "230400" } }, { { "Rx Ser Baudrate", "230400" } });
    check_ms(run_until_true(6000, [] { return get(0, "lanes") == 2; }), 6000, "two lanes");
    data_both_ways(15000, 15000, 10, "data", 1, 230400);
    set_loss(0.1);
    data_both_ways(10000, 10000, 20, "one of 10 frames lost", 1, 230400);
}


static void s_redundant(void) // the same frame on two channels
{
    world_init(1, 71);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "dual redund" } });
    check(get(0, "scheme") == 2, "dual redundant");
    data_both_ways(400, 800, 5, "data");
    set_loss(0.3);
    data_both_ways(300, 500, 15, "three of 10 frames lost");
    set_loss(0);
    W.antenna_db[1][0] = 60;
    data_both_ways(300, 500, 10, "the receiver's first antenna is off");
    W.antenna_db[1][0] = 0;
    W.antenna_db[0][1] = 60;
    data_both_ways(300, 500, 10, "the ground radio's second antenna is off");
}


static void s_wifi(void) // three access points beside the ground radio, on the air a third of the time
{
    world_init(1, 72);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    set_path(105);
    W.jammer = { { 0, 2402, 2422, -70, 30 * MS, 10 * MS }, { 0, 2427, 2447, -65, 23 * MS, 8 * MS }, { 0, 2452, 2472, -75, 37 * MS, 12 * MS } };
    run_ms(5000);
    check(all_up(), "connected");
    data_both_ways(200, 300, 20, "data");
}


// ExpressLRS on 2.4 GHz, its ground end beside the ground radio and its receiver beside the receiver: src/src/common.cpp there
static tOther elrs(int rate, float dbm, float path, float beside_ground, float beside_rx)
{
    tOther o = {};
    o.channels = 80; o.mhz = 2400.4;
    o.hop = (rate == 1000) ? 2 : 4;
    o.answer = (rate == 150) ? 32 : (rate == 333) ? 16 : 128;
    o.period = 1000000000LL / rate;
    o.airtime = ((rate == 1000) ? 389 : (rate == 500) ? 1507 : (rate == 333) ? 2374 : (rate == 250) ? 3300 : 5871) * 1000LL;
    o.needed = (rate == 1000) ? -1.5f : (rate == 150) ? -7.5f : (rate == 250) ? -5.0f : -2.5f;
    o.dbm = dbm; o.path = path;
    for (int n = 0; n < SIM_NODES; n++) { o.to[0][n] = (n) ? path : beside_ground; o.to[1][n] = (n) ? beside_rx : path; }
    return o;
}


// another pair of radios like these, in Fast: down and up on a channel
static tOther tetherlrs(float dbm, float path, float from_ground, float from_rx)
{
    tOther o = {};
    o.channels = 80; o.mhz = 2400.4;
    o.hop = o.answer = 2;
    o.period = 10 * MS; o.airtime = 8 * MS;
    o.needed = -5.0f;
    o.dbm = dbm; o.path = path;
    for (int n = 0; n < SIM_NODES; n++) { o.to[0][n] = from_ground; o.to[1][n] = from_rx; }
    return o;
}


// data for ten seconds with others on the air: what comes through of it, and of theirs
struct tBeside { int mode, changes, away_ms, lq[2]; double data[2], late_ms, theirs; };

static tBeside beside(const char* what, int up, int down)
{
    for (auto& o : W.other) o.sent[0] = o.sent[1] = o.lost[0] = o.lost[1] = 0;
    tFeed gcs = { 0, 0, 115200, (uint32_t)up, 40 }, fc = { 1, 1, 115200, (uint32_t)down, 60 };
    feeds = { &gcs, &fc };
    tTake at_fc(1, &gcs), at_gcs(0, &fc);
    tBeside b = {};
    b.mode = get(0, "mode");
    for (int i = 0; i < 1000; i++) {
        run_ms(10);
        if (!(i % 100)) { b.lq[0] += get(0, "slot_lq"); b.lq[1] += get(1, "lq"); }
        if (get(0, "mode") != b.mode) { b.mode = get(0, "mode"); b.changes++; }
        if (!get(0, "connected") || !get(1, "connected")) b.away_ms += 10;
    }
    for (auto f : feeds) f->bytes_per_s = 0;
    run_ms(1000);
    feeds.clear();
    at_fc.Do(); at_gcs.Do();
    b.data[0] = 100.0 * at_fc.got / gcs.sent.size();
    b.data[1] = 100.0 * at_gcs.got / fc.sent.size();
    b.late_ms = at_gcs.late_sum / 1e6 / std::max(1u, at_gcs.got);
    int sent = 0, lost = 0;
    for (auto& o : W.other) { sent += o.sent[0] + o.sent[1]; lost += o.lost[0] + o.lost[1]; }
    b.theirs = 100.0 * lost / std::max(1, sent);
    printf("       %s: mode %d, %d changes, LQ %d and %d, data %.1f %% and %.1f %%, %.0f ms late, %d ms away; they lose %.1f %%\n", what, b.mode, b.changes,
        b.lq[0] / 10, b.lq[1] / 10, b.data[0], b.data[1], b.late_ms, b.away_ms, b.theirs);
    if (at_fc.gap_num + at_gcs.gap_num) printf("       lost from ground:%s; to it:%s\n", at_fc.gaps.c_str(), at_gcs.gaps.c_str());
    return b;
}


// The same aircraft has both. With Mode = Auto the data gets through as long as this link is not much weaker than what is
// left of the other one's transmitter beside it; short frames do so where long ones do not
static void s_elrs(void)
{
    world_init(1, 140);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Auto" } });
    for (int rate : { 333, 150, 500, 1000 }) {
        for (int path : { 60, 80, 100 }) {
            set_path(path);
            W.other = { elrs(rate, 20, path, 45, 35) };
            run_ms(4000);
            char what[60];
            snprintf(what, sizeof(what), "%4d Hz, %3d dB", rate, path);
            tBeside b = beside(what, 200, 1500);
            check(b.data[0] == 100 && b.data[1] == 100 && b.late_ms < 100 && !b.away_ms, "all the data is there, soon");
            check(b.theirs < ((path < 100) ? 8 : 18), "and theirs");
        }
        for (int i = 0; i < 3; i++) {
            set_path(200);
            run_ms(3000 + 700 * i);
            set_path(100);
            check_ms(run_until_true(12000, [] { return get(0, "connected") && get(1, "connected"); }), 12000, "gone for a while, back");
            run_ms(5000);
        }
        set_path(110);
        run_ms(4000);
        beside("  farther", 200, 1500);
    }
}


static void s_crowd(void) // three WiFi networks, two pairs of radios like these and an ELRS, all of other people
{
    world_init(1, 141);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Auto" } });
    for (int path : { 70, 90, 100, 105 }) {
        set_path(path);
        W.jammer = { { -1, 2402, 2422, -70, 7 * MS, 3 * MS }, { -1, 2427, 2447, -75, 5 * MS, 1 * MS }, { -1, 2452, 2472, -80, 11 * MS, 5 * MS } };
        W.other = { tetherlrs(20, 90, 80, 85), tetherlrs(20, 90, 85, 75), elrs(250, 20, 80, 75, 75) };
        run_ms(4000);
        char what[60];
        snprintf(what, sizeof(what), "%3d dB", path);
        tBeside b = beside(what, 200, 1500);
        check(b.data[0] == 100 && b.data[1] == 100 && b.late_ms < ((path == 105) ? 250 : 100) && !b.away_ms, "all the data is there, soon"); // farther off a mode that turns out too slow costs more
        check(b.theirs < 5, "and theirs");
    }
    // and in one mode, with much data
    int up, down;
    data_most(10, &up, &down);
    printf("       at most %d bytes/s to the receiver and %d from it at once, mode %d, lanes %d\n", up, down, get(0, "mode"), get(0, "lanes"));
    W.other.clear();
    W.jammer.clear();
    check_ms(run_until_true(30000, [] { return get(0, "mode") <= 3; }), 30000, "they are gone, a fast mode");
}


// channels of a node inside a span, and whether both ends have the same ones
static int channels_in(int n, int mhz1, int mhz2)
{
    int num = 0;
    for (int i = 0; i < get(n, "channels"); i++) if (get(n, "channel_khz", i) >= mhz1 * 1000 && get(n, "channel_khz", i) <= mhz2 * 1000) num++;
    return num;
}


static bool channels_alike(void)
{
    for (int i = 0; i < get(0, "channels"); i++) if (get(0, "channel_khz", i) != get(1, "channel_khz", i)) return false;
    return true;
}


static int lq_worst(int seconds) // of both ends, as each counts what it hears
{
    int lq = 100;
    for (int s = 0; s < seconds; s++) { run_ms(1000); lq = std::min(lq, std::min(get(0, "slot_lq"), get(1, "lq"))); }
    return lq;
}


// somebody sends all the time on a part of the band: these channels are given up for others. WHERE: 0 beside both ends,
// 1 beside the receiver
template <int SCHEME, int WHERE> static void s_disturbed(void)
{
    world_init(1, 80 + SCHEME * 2 + WHERE);
    tSettings settings = { { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", (WHERE) ? "light" : "off" } };
    if (SCHEME) settings.push_back({ "Radio Scheme", (SCHEME == 1) ? "dual bonded" : "dual redund" });
    bind_all(settings);
    int mhz1 = 2402, mhz2 = 2422;
    set_path(105);
    run_ms(3000);
    int lq0 = lq_worst(5), in = channels_in(0, mhz1, mhz2);
    W.jammer = { { (WHERE) ? 1 : -1, mhz1 - 0.4, mhz2 + 0.4, -65, 1000 * MS, 1000 * MS } };
    int ms = run_until_true(40000, [&] { return !channels_in(0, mhz1, mhz2) && channels_alike(); });
    check_ms(ms, 4000, "none of the disturbed channels is in use any more");
    int lq1 = lq_worst(1);
    run_ms(2000);
    int lq2 = lq_worst(10);
    printf("       LQ at least %d, with %d of %d channels disturbed %d, then %d; %d places changed\n", lq0, in, get(0, "channels"), lq1, lq2, get(0, "swapped"));
    check(in > 0 && lq2 >= lq0 - 6, "the link is as good as before");
    data_both_ways(100, 200, 5, "data");

    int swapped = get(0, "swapped");
    set_path(125); // the frames are lost now and then on all of them
    set_loss(0.35);
    run_ms(20000);
    check(get(0, "swapped") <= swapped + 1, "a poor link changes nothing");
    set_loss(0);
    set_path(105);
    run_until_true(20000, all_up);

    for (int n = 1; n >= 0; n--) {
        power_off(n);
        run_ms(500);
        power_on(n);
        check_ms(run_until_true(15000, all_up), 15000, (n) ? "the receiver restarted, connected" : "the ground radio restarted, connected");
        ms = run_until_true(40000, [&] { return !channels_in(0, mhz1, mhz2) && channels_alike(); });
        check_ms(ms, 40000, "both have the same channels, none of them disturbed");
    }
}


static void s_disturbed2(void) // beside one of two receivers
{
    world_init(2, 95);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" }, { "Privacy", "strong" } });
    set_path(105);
    W.jammer = { { 2, 2439.6, 2462.4, -65, 1000 * MS, 1000 * MS } };
    int in = channels_in(0, 2440, 2462);
    int ms = run_until_true(60000, [&] { return !channels_in(0, 2440, 2462) && !channels_in(1, 2440, 2462) && !channels_in(2, 2440, 2462) && channels_alike(); });
    check_ms(ms, 4000, "none of the disturbed channels is in use any more");
    run_ms(3000);
    int lq = 100;
    for (int s = 0; s < 10; s++) { run_ms(1000); lq = std::min(lq, std::min(get(0, "slot_lq", 0), std::min(get(0, "slot_lq", 1), get(2, "lq")))); }
    printf("       %d of them, LQ at least %d\n", in, lq);
    check(in > 0 && lq >= 95, "the link is as good as before");
    data_both_ways(100, 200, 5, "data");
    power_off(1);
    run_ms(5000);
    power_on(1);
    check_ms(run_until_true(20000, all_up), 20000, "the other one went and came back");
    check_ms(run_until_true(5000, [&] { return !channels_in(1, 2440, 2462) && channels_alike(); }), 5000, "it has the channels of the others");
}


static void s_europe(void) // listen before talk: frames are held back, none is lost
{
    world_init(1, 73);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Region", "EU" } });
    data_both_ways(300, 400, 10, "data");
    W.jammer = { { -1, 2427, 2447, -60, 23 * MS, 8 * MS } };
    run_ms(2000);
    check(all_up(), "a busy channel: connected");
    data_both_ways(200, 300, 15, "data");
}


static void s_clocks(void) // the crystals at their worst, and a pause without a frame
{
    world_init(1, 74);
    W.node[0].host.drift = 40e-6;
    W.node[1].host.drift = -40e-6;
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo" } });
    data_both_ways(400, 800, 10, "80 ppm apart");
    for (int i = 0; i < 5; i++) {
        set_path(200);
        run_ms(300 + 100 * i);
        set_path(70);
        run_ms(500);
    }
    check_ms(run_until_true(5000, all_up), 5000, "after short pauses connected");
    data_both_ways(400, 800, 5, "data");
}


static void s_settings(void) // changed over the air, from the ground radio's command line
{
    world_init(1, 75);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
    check(has(type(0, "p mode = medium;", 500), "Mode"), "mode");
    check(has(type(0, "p rx_ser_link_mode = mavlink;", 500), "mavlink"), "the receiver's serial link mode");
    type(0, "pstore;", 1000);
    check_ms(run_until_true(15000, [] { return all_up() && get(0, "mode") == 5 && get(1, "mode") == 5; }), 15000, "both restarted in Medium");
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++ again");
    std::string s = type(0, "pl rx;", 2000);
    check(has(s, "Rx Ser Link Mode = mavlink"), "the receiver has stored it");
    s = type(0, "stats;", 3000);
    check(s.size() > 50, "stats");
}


// from the display while data goes up and half of the frames get lost: no receiver is left behind with the old ones
template <int KIND> static void s_settings_far(void)
{
    static const char* const kinds[] = { "transp.", "mavlink", "mavlink" };
    bool one_way = (KIND == 2);
    world_init((one_way) ? 1 : 2, 210 + KIND);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", (one_way) ? "1" : "2" } }, { { "Rx Ser Link Mode", kinds[KIND] } });
    if (one_way) set(0, { { "Tx Downlink", "off" } });
    auto there = [&] { for (int n = 1; n < W.num; n++) if (!get(n, "connected") || (!one_way && !get(0, "slot", n - 1))) return false; return true; };
    std::vector<uint8_t> up = from_ground(false, 200000);
    int behind = 0;
    for (int i = 0; i < 16; i++) {
        tFeed gcs = { 0, 0, 115200, 1500, 40 };
        gcs.own = up;
        feeds = { &gcs };
        run_ms(4000);
        W.node[0].fn->set("Mode", (i & 1) ? "Fast" : "Medium");
        set_loss_of_two(0.7); // half of the frames
        get(0, "pstore");
        run_ms(4000);
        feeds.clear();
        set_loss(0);
        if (run_until_true(15000, there) >= 0) continue;
        behind++;
        for (int n = 1; n < W.num; n++) if (!get(n, "connected")) for (int k : { 0, n }) get(k, "start_bind", n - 1);
        run_until_true(30000, there);
    }
    char s[80];
    snprintf(s, sizeof(s), "left behind %d times of 16", behind);
    check(!behind, s);
}


// a receiver that is not heard for a while just when the settings are stored: it is waited for, and what would take them
// back meanwhile waits too. ONE: it is the only one; SETS: the change itself still waits for its answer
template <int ONE, int SETS> static void s_settings_gap(void)
{
    world_init((ONE) ? 1 : 2, 214 + ONE);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", (ONE) ? "1" : "2" } });
    int behind = 0;
    for (int i = 0; i < 12; i++) {
        run_ms(3000);
        path(0, 1, 200);
        run_ms(100 * i);
        if (SETS) get(0, "set_mode", (i & 1) ? 3 : 5); else W.node[0].fn->set("Mode", (i & 1) ? "Fast" : "Medium");
        get(0, "pstore");
        run_ms(200);
        if (i & 2) get(0, "reload");
        run_ms(1400 - 100 * i);
        path(0, 1, 70);
        run_ms(4000);
        if (run_until_true(15000, all_up) >= 0) continue;
        behind++;
        for (int k : { 0, 1 }) get(k, "start_bind");
        run_until_true(30000, all_up);
    }
    char s[80];
    snprintf(s, sizeof(s), "left behind %d times of 12", behind);
    check(!behind, s);
}


// the receivers are away while Relay changes: they must not half hear a ground radio whose frames they cannot read. With the
// old setting they are back, without a bind
static void s_settings_relay(void)
{
    world_init(2, 218);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    for (const char* relay : { "auto", "off" }) {
        for (int n : { 1, 2 }) path(0, n, 200);
        W.node[0].fn->set("Relay", relay);
        get(0, "pstore");
        run_ms(6000);
        check(get(0, "stored") && get(0, "net") == (relay == std::string("auto")), (std::string("stored: Relay = ") + relay).c_str());
        for (int n : { 1, 2 }) path(0, n, 70);
        if (get(0, "net")) {
            run_ms(8000);
            check(!get(0, "connected") && !get(1, "connected") && !get(2, "connected"), "nobody takes the other for its own");
        }
    }
    check_ms(run_until_true(15000, all_up), 15000, "all of them are back");
    data_both_ways(300, 400, 3, "data");
}


// the same with Rx Count, whose frames differ too
static void s_settings_count(void)
{
    world_init(1, 220);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    for (const char* count : { "3", "1", "2" }) {
        path(0, 1, 200);
        W.node[0].fn->set("Rx Count", count);
        get(0, "pstore");
        run_ms(6000);
        check(get(0, "stored"), (std::string("stored: Rx Count = ") + count).c_str());
        path(0, 1, 70);
        if (count[0] == '2') break;
        run_ms(8000);
        check(!get(0, "connected") && !get(1, "connected"), "nobody takes the other for its own");
    }
    check_ms(run_until_true(15000, all_up), 15000, "it is back");
    data_both_ways(300, 400, 3, "data");
}


// a receiver that is there and does not answer what it is asked for: what is stored waits for that, but not for ever
static void s_settings_unanswered(void)
{
    world_init(1, 219);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    get(1, "tells_nothing", 1);
    get(0, "reload");
    run_ms(200);
    W.node[0].fn->set("Tx Snd RadioStat", "off");
    get(0, "pstore");
    check_ms(run_until_true(10000, [] { return get(0, "stored"); }), 10000, "stored");
    get(1, "tells_nothing", 0);
    check_ms(run_until_true(15000, all_up), 15000, "and the link goes on");
}


// a store that waits for a receiver whose power went, and somebody binds or changes something meanwhile: first all of them get
// what is stored
static void s_settings_then_bind(void)
{
    world_init(3, 217);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "3" } });
    int behind = 0, taken = 0;
    for (int i = 0; i < 12; i++) {
        run_ms(3000);
        W.node[0].fn->set("Mode", (i & 1) ? "Fast" : "Medium");
        if (i % 3) run_ms(300);
        get(0, "pstore");
        run_ms(10 * i);
        power_off(1);
        run_ms(60);
        if (get(0, "storing")) taken += get(0, "set_mode", 6);
        run_ms(40 * i);
        power_on(1);
        get(0, "start_bind", 0);
        run_ms(1500);
        for (int k = 0; k < 8 && !get(1, "bind"); k++) { get(1, "start_bind"); run_ms(1000); }
        if (run_until_true(30000, [] { return !get(0, "bind") && !get(1, "bind"); }) >= 0 && run_until_true(15000, all_up) >= 0) continue;
        behind++;
        printf("       time %d, %.2f s: the ground radio in mode %d%s;", i, W.now / 1e9, get(0, "mode"), (get(0, "bind")) ? ", binds" : "");
        for (int n : { 1, 2, 3 }) printf(" receiver %d in %d%s%s;", n, get(n, "mode"), (get(n, "connected")) ? ", connected" : "", (get(n, "bind")) ? ", binds" : "");
        printf("\n");
        for (int n : { 1, 2, 3 }) {
            get(0, "start_bind", n - 1);
            get(n, "start_bind");
            run_ms(200);
            run_until_true(30000, [&] { return !get(0, "bind") && !get(n, "bind"); });
            run_ms(2000);
        }
    }
    char s[80];
    snprintf(s, sizeof(s), "left behind %d times of 12, %d changes taken on the way", behind, taken);
    check(!behind && !taken, s);
}


static void mode_and_store(const char* mode) { W.node[0].fn->set("Mode", mode); get(0, "pstore"); }


// what else the command line can do while a store is on its way
static void s_settings_then_line(void)
{
    world_init(1, 220);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    static const char* const lines[] = { "scan\r", "customplan = 2440000/3300/0/10\r", "linkkey = 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1eff\r", "p mode = long\r" };
    int behind = 0, taken = 0;
    for (int i = 0; i < 12; i++) {
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), "+++");
        path(0, 1, 200); // the receiver does not hear it for a moment
        run_ms(60);
        mode_and_store((i & 1) ? "Fast" : "Medium");
        run_ms(100);
        if (!has(type(0, lines[i % 4], 300), "err: storing")) taken++;
        path(0, 1, 60);
        run_ms(4000);
        if (run_until_true(20000, all_up) < 0 || get(0, "mode") != ((i & 1) ? 3 : 5) || get(1, "mode") != get(0, "mode")) behind++;
    }
    char s[80];
    snprintf(s, sizeof(s), "left behind %d times of 12, %d lines taken on the way", behind, taken);
    check(!behind && !taken, s);
}


// the ground radio cannot send any more just when the settings are to be stored, as its chips are dead or its channels
// always taken: it stores them all the same
template <int BUSY> static void s_settings_dead(void)
{
    world_init(2, 221);
    bind_all({ { "Bind Phrase", "simula" }, { "Region", (BUSY) ? "custom" : "free" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    power_off(2);
    int longest = 0;
    for (int i = 0; i < 24; i++) {
        run_until_true(8000, [] { return get(1, "connected"); });
        run_ms(1500 + 7 * i);
        if (BUSY) W.jammer = { { 0, 2400, 2484, -30, 1000 * MS, 1000 * MS } }; else for (int a = 0; a < 2; a++) get(0, "radio_dead", a);
        if (i % 3) run_until_true(1000, [] { return (get(0, "task") & 15) != 0; }); else run_ms(i); // behind another command
        mode_and_store((i & 1) ? "Fast" : "Medium");
        int ms = run_until_true(20000, [&] { return get(0, "mode") == ((i & 1) ? 3 : 5); });
        longest = (ms < 0 || longest < 0) ? -1 : std::max(longest, ms);
        W.jammer.clear();
        for (int a = 0; a < 2; a++) get(0, "radio_well", a);
        power_off(0);
        run_ms(20);
        power_on(0);
        run_ms(500);
        set(1, { { "Mode", (get(0, "mode") == 3) ? "Fast" : "Medium" } });
    }
    check_ms(longest, 6000, "24 stores, and nothing goes out: the longest");
}


// a store, then a bind of a receiver that cannot run the mode, at any time after it: the one already there stays
static void s_settings_then_bind_fewer(void)
{
    world_init(2, 219);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    power_off(2);
    board_of[2] = "-lr"; // no Turbo
    int alone = 0;
    static const int after[] = { 0, 60, 200, 400, 600, 800, 1000, 1500, 2500, 6000 };
    for (int ms : after) {
        W.node[2].host.nvs_len = 0;
        power_on(2);
        run_ms(2000);
        mode_and_store("Turbo");
        run_ms(ms);
        get(0, "start_bind", 1);
        run_ms(1500);
        get(2, "start_bind");
        run_ms(200);
        bool bound = (run_until_true(30000, [] { return !get(0, "bind") && !get(2, "bind"); }) >= 0);
        bool there = (run_until_true(8000, [] { return get(0, "slot", 0) && get(1, "connected"); }) >= 0);
        if (!bound || !there || get(0, "mode") != 1) {
            alone++;
            printf("       a bind %d ms after the store: the ground radio in mode %d, receiver 1 in %d%s\n", ms, get(0, "mode"), get(1, "mode"), (bound) ? "" : ", the bind goes on");
        }
        power_off(2);
        if (!there) set(1, { { "Mode", "Fast" } });
        mode_and_store("Fast");
        run_until_true(8000, [] { return get(1, "connected"); });
    }
    char s[80];
    snprintf(s, sizeof(s), "the receiver already there left alone %d times of 10", alone);
    check(!alone, s);
}


// Tx Downlink = off: a store that comes while something else goes to the receiver, which nobody hears
static void s_settings_silent(void)
{
    world_init(1, 218);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", "strong" } });
    set(0, { { "Tx Downlink", "off" } });
    int behind = 0;
    for (int i = 0; i < 40; i++) {
        run_until_true(15000, [] { return get(1, "connected"); });
        run_ms(1000 + 37 * i % 400);
        get(0, "set_mode", (i & 1) ? 3 : 5);
        get(0, "pstore");
        run_ms(4000);
        if (get(0, "mode") == get(1, "mode")) continue;
        behind++;
        set(1, { { "Mode", (i & 1) ? "Fast" : "Medium" } });
    }
    char s[80];
    snprintf(s, sizeof(s), "left behind %d times of 40", behind);
    check(!behind, s);
}


static void s_settings_slow(void) // the same out of XLong in the EU, whose cycle is longer than half a second
{
    board_tx = board_rx = "-lr";
    for (int i = 0; i < 4; i++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 95 + i);
        bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868" }, { "Region", "EU" }, { "Mode", "XLong" } });
        run_ms(1100 + 140 * i);
        check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
        type(0, "p mode = long;", 3000);
        type(0, "pstore;", 1000);
        check_ms(run_until_true(20000, [] { return all_up() && get(0, "cycle_ms") < 100 && get(1, "cycle_ms") < 100; }), 20000, "both restarted in Long");
    }
}


static void s_change_region(void) // to the EU, out of XLong: each end finds the mode by itself, also one whose chip has not the EU's XLong
{
    board_tx = board_rx = "-lr";
    world_init(1, 99);
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868" }, { "Mode", "XLong" } });
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
    type(0, "p region = EU;", 1000);
    type(0, "pstore;", 1000);
    check_ms(run_until_true(20000, [] { return all_up() && get(0, "cycle_ms") != 120; }), 20000, "both restarted in the EU region");
    check(get(0, "cycle_ms") == 55, "in Long, which every chip has there");
}


// what a command gives; CLI_OUT=<file> keeps all of it, to compare with another version's
static std::string command(const char* text, int ms = 1000)
{
    std::string s = type(0, (std::string(text) + "\r").c_str(), ms);
    if (getenv("CLI_OUT")) {
        FILE* f = fopen(getenv("CLI_OUT"), "ab");
        fprintf(f, "=== %s\n%s\n", text, s.c_str());
        fclose(f);
    }
    return s;
}


// a command and all of its answer, and not a moment more
static std::string ask(const std::string& text, int quiet_ms = 20)
{
    tNode* node = &W.node[0];
    size_t from = node->out.size();
    put(0, text + "\r");
    std::string s;
    run_until_true(3000, [&] {
        while (from < node->out.size()) s += node->out[from++].c;
        return has(s, (text + ">").c_str()) && W.now - node->out.back().t > quiet_ms * MS;
    });
    return s;
}


static void s_receivers_set(void) // each one's own settings, one receiver right after the other: none is lost, none goes to another
{
    static const char* const bauds[] = { "57600", "230400", "460800" };
    static const char* const modes[] = { "Fast", "Long" };
    for (int m = 0; m < 2; m++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(3, 61 + m);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", modes[m] }, { "Rx Count", "3" } });
        if (m) set_loss(0.1);
        std::string s;
        auto select = [&](int slot) {
            ask("setrx = " + std::to_string(slot));
            int64_t t = W.now;
            while (!has(s = ask("v"), "Rx: " + board_name()) && W.now - t < 10000 * MS) {}
        };
        auto see_all = [&](const char* what) {
            bool ok = true;
            for (int slot = 2; slot >= 0; slot--) {
                select(slot);
                s = ask("pl rx", 300);
                if (!has(s, (std::string("Rx Ser Baudrate = ") + bauds[slot]).c_str()) || !has(s, "Rx Ser Link Mode = mavlink [1]") || !has(s, "Rx Snd RadioStat = off") ||
                    !has(s, ("Rx Slot = " + std::to_string(slot)).c_str())) { ok = false; printf("receiver %d:\n%s", slot, s.c_str()); }
            }
            check(ok, what);
        };
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), modes[m]);
        for (int slot = 0; slot < 3; slot++) {
            select(slot);
            for (auto& c : { std::string("p rx_ser_baudrate = ") + bauds[slot], std::string("p rx_ser_link_mode = mavlink"), std::string("p rx_snd_radiostat = off") }) {
                s = ask(c);
                if (!has(s, "  Rx S")) { printf("%s", s.c_str()); check(false, c.c_str()); }
            }
        }
        see_all("each has its own, and the slot it had");
        ask("pstore");
        run_ms(1000);
        check_ms(run_until_true(20000, all_up), 20000, "stored, and connected");
        run_ms(3000);
        type(0, "+++", 1500);
        see_all("each has stored them");

        // pasted, without waiting for an answer; with losses the first frame of a change is often not enough
        if (m) set_loss(0.4);
        bool right = true, soon = false;
        for (int i = 0; i < 6; i++) {
            int slot = i % 3, next = (i + 1) % 3;
            const char* baud = (i < 3) ? "115200" : bauds[slot];
            select(slot);
            s = type(0, ("p rx_ser_baudrate = " + std::string(baud) + "\rp rx_ser_link_mode = " + ((i < 3) ? "mspx" : "mavlink") + "\rsetrx = " + std::to_string(next) + "\rv\r").c_str(), 1500);
            if (has(s.substr(std::min(s.size(), s.find("setrx"))), "Rx: " + board_name())) soon = true;
            select(slot);
            s = ask("pl rx", 300);
            if (!has(s, (std::string("Rx Ser Baudrate = ") + baud).c_str()) || !has(s, (i < 3) ? "Rx Ser Link Mode = mspX" : "Rx Ser Link Mode = mavlink [1]")) { right = false; printf("receiver %d:\n%s", slot, s.c_str()); }
        }
        check(!soon, "another one picked: it is not there before it answered");
        check(right, "what was set right before still arrived");
        if (m) set_loss(0.1);
        see_all("and each has its own");
        check(run_until_true(5000, all_up) >= 0, "all of them are connected");
    }
}


static void s_commands(void) // the ground radio's command line
{
    world_init(1, 88);
    for (int linked = 0; linked < 2; linked++) {
        if (linked) bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "single" } }); else power_on(0);
        run_ms(3000);
        check(has(type(0, "+++", 1500), "OK"), (linked) ? "+++ with a receiver" : "+++ without a receiver");
        for (const char* c : { "v", "pl", "pl c", "pl tx", "pl rx", "p mode = ?", "p tx_power", "p rf_band = ?", "p rx_ser_link_mode", "p tx_diversity = ?",
                               "p bind_phrase = ?", "p nothing", "p mode =", "p mode = nonsense", "p mode = 25", "p mode = 12", "p mode = 5", "p mode = Fast",
                               "p rf_band = 868", "p privacy = strong", "p privacy = 0", "p bind_phrase = short", "p bind_phrase = simulb", "p bind_phrase = simula",
                               "p rx_ser_link_mode = MAVLINK", "p rx_ser_link_mode = transp.", "p rx_count = 3", "p rx_count = 0", "p tx_ser_baudrate = auto", "p tx_ser_baudrate = 1",
                               "linkkey", "linkkey = 12", "linkkey = 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1eff", "linkkey", "linkkey = none",
                               "customplan", "customplan = 2440000/3300/1/10", "customplan = 2440000 / 3300 / 0 / 20", "customplan = 1/2/3", "customplan = 868000/200/1/10",
                               "setconfigid = 0", "setconfigid = 12", "setrx = 0", "setrx = 4", "rxlist", "listfreqs", "log", "log rx", "timing", "history", "history 77", "bind = 5",
                               "nonsense", "", "AT", "ATI", "ATI5", "RTI5", "ATS2?", "ATS3=77", "ATS3?", "ATS1=57", "ATS1=115", "ATS2=64", "ATS4=20", "ATS16?", "ATX", "reload" }) command(c, 2500);
        if (linked) command("stats", 2200); else type(0, "stats\r", 2200);
        command(" ", 500);

        // what a line can be
        check(has(command("p tx_power = 1"), "  Tx Power = ") && has(command("P  Tx Power=0"), " [0]"), "names as they are typed");
        check(has(command("p rf_band = 2.4"), "RF Band = 2.4 GHz [0]") && has(command("p mode = 1.5"), "err: invalid value"), "an option or its number, nothing that begins like one");
        check(has(command("p mode = medium"), "Mode = Medium [5]") && has(command("p mode = fast"), "Mode = Fast [3]"), "two options have a name, the one of this band is taken");
        std::string s = type(0, "p modd\be = ?\r", 500);
        check(has(s, "Mode = Fast [3]") && has(s, "  5 = Medium"), "a character is taken back");
        for (int len : { 80, 91, 120, 300 }) {
            s = command(("p mode = " + std::string(len, '5')).c_str(), 1000);
            check(has(s, (len < 81) ? "err: invalid value" : "err: the line is too long"), "a long line does no harm");
        }
        check(has(type(0, "p ab", 3500), "timeout") && has(command("v"), "Tx:"), "half a line is forgotten");
        s = type(0, "pl tx\r\nv\r\npl c;v,", 4000);
        check(s.find("Tx Downlink") < s.find("Tx: ") && s.find("Bind Phrase") < s.rfind("Tx: ") && s.find("Bind Phrase") > s.find("Tx: ") && !has(s, "empty"), "several at once, one after the other");
        check(has(type(0, "stats\r\n", 1700), ";") && has(type(0, "\r\n", 300), "stats stopped") && !has(type(0, "", 1000), ";"), "stats go on after CR LF, and end with a key");
        s = command("h", 1500);
        check(has(s, "  p name [= value]       -> ") && has(s, "systemboot") == false && has(s, "scan"), "the help");
        if (getenv("SHOW")) printf("%s", s.c_str());
        if (!linked) {
            check(!has(command("p tx_downlink = off"), "warn") && has(command("p mode = medium"), "warn: Tx Downlink is off"), "a silent receiver may not follow a change");
        }
        check(has(command("p mode = medium"), "Medium") && has(command("reload"), "reloaded"), "back to what is stored");
        command("exit");
        run_ms(1500);
        if (linked) { check(all_up(), "the link did not notice"); data_both_ways(300, 400, 5, "data"); } else power_off(0);
    }
}


static void s_no_key(void) // the same phrase and never a bind: Privacy would end the link
{
    for (int i = 0; i < 2; i++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 86 + 10 * i);
        power_on(0);
        power_on(1);
        check_ms(run_until_true(15000, all_up), 15000, "linked by the phrase alone");
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), "+++");
        std::string s = command("p privacy = strong");
        check(has(s, "err: the receiver does not have this radio's key") && has(command("p privacy"), "Privacy = off [0]"), "Privacy is refused, and why");
        check(!has(command("p privacy = off"), "err"), "off is not");
        if (i) { // a key for the ground radio alone does not change that
            command("linkkey = 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1eff");
            check(has(command("p privacy = max"), "err: the receiver does not have"), "a link key of its own does not help");
            command("linkkey = none");
        }
        power_off(1);
        run_ms(3000);
        s = command("p privacy = strong");
        check(has(s, "warn: no link without a key") && has(s, "Privacy = strong"), "without a receiver it can be set, with a warning");
        command("pstore", 3000);
        power_on(1);
        run_ms(1500);
        get(0, "start_bind", 0);
        get(1, "start_bind");
        run_ms(200);
        check_ms(run_until_true(20000, [] { return !get(0, "bind") && !get(1, "bind") && all_up(); }), 20000, "bound, with Privacy");
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK") && has(command("p privacy"), "Privacy = strong"), "it is on");
        s = command("p privacy = max");
        check(has(s, "Privacy = max") && !has(s, "err") && !has(s, "warn"), "and can be another");
        command("pstore", 3000);
        check_ms(run_until_true(15000, all_up), 15000, "linked again");
        data_both_ways(300, 400, 3, "data");
    }
}


static void s_custom(void) // a frequency plan of one's own, set on the ground radio
{
    world_init(1, 87);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
    check(has(type(0, "customplan = 2440000/3300/1/10;", 500), "4 channel(s) of 800 kHz at Fast"), "the plan");
    check(has(type(0, "p region = custom;", 500), "custom"), "the region");
    type(0, "pstore;", 1000);
    run_ms(3000);
    check_ms(run_until_true(15000, all_up), 15000, "both restarted in it");
    W.sent_hz_min = 1e12;
    W.sent_hz_max = 0;
    data_both_ways(300, 400, 10, "data");
    printf("  sent on %.3f to %.3f MHz\n", W.sent_hz_min / 1e6, W.sent_hz_max / 1e6);
    check(W.sent_hz_min - 400e3 >= 2440e6 - 1650e3 && W.sent_hz_max + 400e3 <= 2440e6 + 1650e3, "nothing outside the plan");
    check(W.sent_hz_max - W.sent_hz_min > 2.3e6, "all of it in use");
}


static void s_custom_band(void) // Region = custom with the plan of another band, as the one from the factory is on 2.4 GHz
{
    board_tx = board_rx = "-lr";
    world_init(1, 88);
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "2.4" }, { "Mode", "Fast" } });
    run_ms(1100);
    type(0, "+++", 1500);
    check(has(type(0, "customplan = 2482000/4000/0/10;", 500), "err: the plan leaves the band") && has(type(0, "customplan = 2481000/4000/0/10;", 500), "4000 kHz span"), "a plan has to be all inside the band");
    type(0, "exit;", 300);
    static const struct { const char* set; double min_mhz, max_mhz; } to[] = { { "p region = custom;", 2479, 2483 }, { "p rf_band = 915 MHz US;", 902, 928 }, { "p rf_band = 868;", 863, 870 }, { "p rf_band = 2.4;", 2400, 2483.5 } };
    for (auto& t : to) {
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
        type(0, t.set, 1000);
        type(0, "pstore;", 1000);
        run_ms(4000);
        W.sent_hz_min = 1e12;
        W.sent_hz_max = 0;
        check_ms(run_until_true(15000, all_up), 15000, t.set);
        data_both_ways(100, 100, 5, "data");
        printf("       sent on %.3f to %.3f MHz\n", W.sent_hz_min / 1e6, W.sent_hz_max / 1e6);
        check(W.sent_hz_min > t.min_mhz * 1e6 && W.sent_hz_max < t.max_mhz * 1e6, "inside the band");
    }
}


// bonded radios close to each other: the ground radio's second one is not heard any more, and the receiver's hears the other
// one's frames on the channel beside its own. They are no data of its lane
template <int PRIVACY> static void s_lane_beside(void)
{
    static const char* const privacy[] = { "off", "strong" };
    board_tx = board_rx = "-lr";
    world_init(1, 720 + PRIVACY);
    path(0, 1, 40);
    bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "868" }, { "Mode", "Medium" }, { "Radio Scheme", "dual bonded" }, { "Privacy", privacy[PRIVACY] } });
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
    ask("customplan = 868300/2000/0/10"); // few channels: the two radios are often side by side
    ask("p Region = custom");
    ask("p Radio Scheme = dual bonded");
    ask("pstore");
    run_ms(3000);
    check_ms(run_until_true(15000, all_up), 15000, "four channels");
    run_ms(8000);
    for (int side = 0; side < 2; side++) {
        tFeed gcs = { 0, 0, 115200, 200, 20 }, fc = { 1, 1, 115200, 200, 20 };
        tTake at_fc(1, &gcs), at_gcs(0, &fc);
        feeds = { &gcs, &fc };
        run_ms(5000);
        W.antenna_db[side][1] = 100;
        run_ms(12000);
        W.antenna_db[side][1] = 0;
        run_ms(10000);
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(2500);
        feeds.clear();
        at_fc.Whole((side) ? "the receiver's second radio deaf and mute, from ground" : "the ground radio's, from ground");
        at_gcs.Whole((side) ? "the receiver's second radio deaf and mute, to ground" : "the ground radio's, to ground");
    }
}


static void s_silent_back(void) // Downlink = off with a key: how soon an end that starts again has the link
{
    static const char* const modes[] = { "Fast", "Medium", "Long" };
    static const char* const schemes[] = { "single", "dual redund" };
    for (int m = 0; m < 6; m++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 750 + m);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", modes[m / 2] }, { "Radio Scheme", schemes[m & 1] }, { "Privacy", "strong" } });
        set(0, { { "Tx Downlink", "off" } });
        run_until_true(20000, [] { return get(1, "connected"); });
        for (int k = 1; k >= 0; k--) {
            int sum = 0, most = 0;
            for (int i = 0; i < 12; i++) {
                power_off(k); run_ms(1500 + rnd() % 500); power_on(k);
                int ms = run_until_true(20000, [] { return get(1, "connected"); });
                if (ms < 0) ms = 20000;
                sum += ms;
                most = std::max(most, ms);
                run_ms(2000);
            }
            char s[100];
            snprintf(s, sizeof(s), "%s, %s, the %s restarts: back after %d ms on average, %d at most", modes[m / 2], schemes[m & 1], (k) ? "receiver" : "ground radio", sum / 12, most);
            check(most < 8000, s);
        }
        if (m) continue;
        for (int i = 0; i < 2; i++) { // where a waiting receiver is every other time, nothing gets through
            double mhz = get(1, "channel_khz", (i) ? get(1, "channels") / 2 : 0) / 1e3;
            W.jammer.push_back({ -1, mhz - 0.3, mhz + 0.3, -40, 1000 * MS, 1000 * MS });
        }
        power_off(1); run_ms(1000); power_on(1);
        check_ms(run_until_true(120000, [] { return get(1, "connected"); }), 120000, "two channels jammed, the receiver restarted: connected");
        W.jammer.clear();
    }
}


static void s_silent(void) // Tx Downlink = off: the receiver takes what comes and never sends
{
    static const char* const levels[] = { "off", "strong" };
    for (int privacy = 0; privacy < 2; privacy++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 76 + privacy);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", levels[privacy] } });
        set(0, { { "Tx Downlink", "off" } });
        run_ms(5000);
        int sent = W.node[1].sent;
        for (int i = 0; i < 2; i++) {
            check(get(1, "connected"), "the receiver has a link");
            tFeed gcs = { 0, 0, 115200, 400, 40 };
            tTake at_fc(1, &gcs);
            feeds = { &gcs };
            run_ms(5000);
            gcs.bytes_per_s = 0;
            run_ms(500);
            feeds.clear();
            at_fc.Whole("data");
            power_off(1); // it comes back without having heard of the ground radio's setting
            power_on(1);
            check_ms(run_until_true(5000, [] { return get(1, "connected"); }), 5000, "the receiver restarted, connected");
        }
        check(W.node[1].sent == sent, "it never sends");
    }
}


static void s_stranger(void) // the receiver of another ground radio, with the same Bind Phrase, does not disturb
{
    static const char* const levels[] = { "off", "signed", "light", "strong", "max" };
    for (int privacy = 1; privacy < 5; privacy++) {
        for (int n = 0; n < 3; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(2, 78 + privacy);
        W.num = 2;
        bind_all({ { "Bind Phrase", "simula" }, { "Privacy", levels[privacy] } });
        W.node[2].host.nvs_len = W.node[1].host.nvs_len; // it goes to another plane, and the ground radio starts afresh
        memcpy(W.node[2].host.nvs, W.node[1].host.nvs, sizeof(W.node[1].host.nvs));
        for (int n = 0; n < 2; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        bind_all({ { "Bind Phrase", "simula" }, { "Privacy", levels[privacy] } });

        W.num = 3;
        int sent = W.node[2].sent;
        power_on(2);
        run_ms(5000);
        data_both_ways(400, 800, 10, "the other one is on", 1);
        check(get(0, "connected") && get(1, "connected"), "connected all the time");
        printf("       the other one: %s, %d frames sent\n", get(2, "connected") ? "connected" : "no link", W.node[2].sent - sent);
        check(!get(2, "connected") && W.node[2].sent == sent, "it stays silent");
    }
}


// someone who records the air, and sends it again and again: with a key it is worth nothing
static uint16_t crc_x25(const uint8_t* data, size_t len);
static std::deque<tSimFrame> recorded;

static void spy_repeats(const tSimFrame* f)
{
    recorded.push_back(*f);
    for (int i = 0; i < 2; i++) { // one of the last seconds, one of any time: also of before a restart
        size_t n = recorded.size();
        tSimFrame r = recorded[(i) ? rnd() % n : n - 1 - rnd() % std::min<size_t>(n, 100)];
        int64_t t = f->t1 + rnd() % (20 * MS);
        r.t1 = t + (r.t1 - r.t0);
        r.t0 = t;
        r.node = SIM_NODES - 1;
        W.air.push_back(r);
    }
}

static void s_recorded(void)
{
    static const char* const levels[] = { "signed", "light", "strong", "max" };
    for (int privacy = 0; privacy < 4; privacy++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 110 + privacy);
        recorded.clear();
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", levels[privacy] } });
        air_spy = spy_repeats;
        for (int n = 0; n < 2; n++) { power_off(n); run_ms(1500); power_on(n); run_until_true(8000, all_up); } // it has some STARTUPs too
        printf("       %s, every frame comes again twice\n", levels[privacy]);
        int down_ms = 0, lq = 0;
        for (int i = 0; i < 1000; i++) { run_ms(10); if (!all_up()) down_ms += 10; lq += get(1, "lq"); }
        char s[100];
        snprintf(s, sizeof(s), "without the link for %d ms, LQ %d", down_ms, lq / 1000);
        check(!down_ms && lq / 1000 > 75, s);
        data_both_ways(300, 300, 5, "data");
        for (int n = 1; n >= 0; n--) {
            power_off(n); run_ms(2000); power_on(n);
            check_ms(run_until_true(8000, all_up), 8000, (n) ? "the receiver restarted, connected" : "the ground radio restarted, connected");
        }
        data_both_ways(300, 300, 5, "data");
        air_spy = nullptr;
    }
}


// a frame that comes late is a true one when the receiver missed it before: many starts while old and late frames come.
// Now and then a start follows old frames several times: 2 of 100 take 7 to 16 s
template <int SEED> static void s_replays(void)
{
    world_init(1, 500 + SEED);
    recorded.clear();
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Privacy", (SEED & 1) ? "max" : "light" } });
    air_spy = spy_repeats;
    int down_ms = 0, slow = 0;
    for (int k = 0; k < 6; k++) {
        int n = k & 1;
        power_off(n); run_ms(1500); power_on(n);
        int ms = run_until_true(20000, all_up);
        if (ms > 5000) slow++;
        check_ms(ms, 20000, (n) ? "the receiver restarted, connected" : "the ground radio restarted, connected");
        for (int i = 0; i < 500; i++) { run_ms(10); if (!all_up()) down_ms += 10; }
    }
    check(slow <= 1, "at most one of the starts takes more than 5 s");
    check(!down_ms, "no loss of the link after any start");
    air_spy = nullptr;
}


// someone who knows even the next channel and the time, and is a moment ahead of the ground radio with a frame that looks
// like its own
static void spy_forges(const tSimFrame* f)
{
    if (f->node != 0 || f->radio != 0 || f->t1 - f->t0 > 7 * MS || !get(0, "connected")) return;
    tSimFrame r = *f;
    r.hz = get(0, "next_khz") * 1e3;
    r.node = SIM_NODES - 1;
    for (int i = 3; i < r.len - 2; i++) if (!(rnd() % 8)) r.data[i] ^= rnd();
    r.data[2] = f->data[2]; // still of the ground radio
    uint16_t crc = crc_x25(r.data, r.len - 2);
    memcpy(r.data + r.len - 2, &crc, 2);
    r.t1 = f->t0 + get(0, "cycle_ms") * MS - 300000;
    r.t0 = r.t1 - (f->t1 - f->t0);
    W.air.push_back(r);
}

static void s_forged(void)
{
    static const char* const levels[] = { "signed", "light", "strong", "max", "off" };
    for (int privacy = 0; privacy < 5; privacy++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 115 + privacy);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "single" }, { "Privacy", levels[privacy] } });
        air_spy = spy_forges;
        int down_ms = 0, lq = 0;
        for (int i = 0; i < 1000; i++) { run_ms(10); if (!all_up()) down_ms += 10; lq += get(1, "lq"); }
        char s[100];
        snprintf(s, sizeof(s), "%s, a forged frame before each: without the link for %d ms, LQ %d", levels[privacy], down_ms, lq / 1000);
        if (privacy < 4) {
            check(!down_ms && lq / 1000 > 85, s);
            data_both_ways(100, 100, 5, "data");
        } else {
            printf("       %s\n", s);
        }
        air_spy = nullptr;
    }
}


// the ground radio's frames, kept to be played later
static void spy_records(const tSimFrame* f) { if (f->node == 0) recorded.push_back(*f); }

static void play(tSimFrame f, int64_t t0)
{
    f.t1 += t0 - f.t0;
    f.t0 = t0;
    f.node = SIM_NODES - 1;
    W.air.push_back(f);
    air_changed();
}

static void play_everywhere(const tSimFrame& f) // whatever channel the receiver listens on
{
    for (int i = 0; i < get(1, "channels"); i++) {
        tSimFrame r = f;
        r.hz = get(1, "channel_khz", i) * 1e3;
        play(r, W.now + 1 * MS);
    }
}


static void s_old_keys(void) // the link is jammed, and the receiver gets a STARTUP of an earlier session with a later time
{
    static const char* const levels[] = { "light", "max" };
    static const char* const schemes[] = { "single", "dual bonded" };
    for (int k = 0; k < 4; k++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 700 + k);
        recorded.clear();
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", schemes[k & 1] }, { "Privacy", levels[k >> 1] } });
        power_off(1);
        run_ms(1500);
        air_spy = spy_records;
        run_ms(500);
        air_spy = nullptr;
        int then = get(0, "time_ms");
        power_on(1);
        do {
            power_off(0); run_ms(1500); power_on(0);
            if (run_until_true(8000, all_up) < 0) { check(false, "connected"); return; }
        } while (then - get(0, "time_ms") < 100000);
        printf("       %s, %s, recorded: %d frames\n", schemes[k & 1], levels[k >> 1], (int)recorded.size());

        set_path(200);
        run_ms(1500);
        check(!get(1, "connected"), "the link is jammed");
        play_everywhere(recorded[7]);
        run_ms(500);
        set_path(90);
        check_ms(run_until_true(10000, all_up), 2000, "one old STARTUP, then the jammer goes: connected");
        int down_ms = 0;
        for (int i = 0; i < 500; i++) { run_ms(10); if (!all_up()) down_ms += 10; }
        check(!down_ms, "and it lasts");

        set_path(200);
        run_ms(1500);
        for (int i = 0; i < 5; i++) { play_everywhere(recorded[i]); run_ms(200); }
        set_path(90);
        int ms = -1;
        for (int i = 0; i < 50 && ms < 0; i++) { play_everywhere(recorded[i % recorded.size()]); int r = run_until_true(200, all_up); if (r >= 0) ms = 200 * i + r; }
        check_ms(ms, 2000, "one every 200 ms on all channels: connected");
        data_both_ways(300, 300, 5, "data");
    }
}


// some of the ground radio's empty frames become commands that end too early
static int cut_commands;

static void spy_cuts_commands(const tSimFrame* f)
{
    if (f->node || (f->data[2] >> 6) != 2 || f->len != 9 || rnd() % 4) return;
    tSimFrame* r = &W.air.back();
    uint8_t seq = cut_commands & 0x07, k = rnd() % 5; // of a new payload
    r->data[2] = (r->data[2] & 0x38) | seq | (1 << 6);
    for (uint8_t i = 0; i < k; i++) r->data[7 + i] = (i) ? rnd() : 32 + rnd() % 13;
    if (r->data[7] == 35) r->data[7] = 34; // the one to store needs no data, and the receiver starts again
    r->len = 9 + k;
    uint16_t crc = crc_x25(r->data, r->len - 2);
    memcpy(r->data + r->len - 2, &crc, 2);
    cut_commands++;
}

static void s_short_commands(void)
{
    world_init(1, 745);
    cut_commands = 0;
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "single" } });
    std::vector<int> khz;
    for (int i = 0; i < get(1, "channels"); i++) khz.push_back(get(1, "channel_khz", i));
    air_spy = spy_cuts_commands;
    int down_ms = 0, other = 0;
    for (int i = 0; i < 2000; i++) {
        run_ms(10);
        if (!get(1, "connected")) down_ms += 10;
        for (size_t c = 0; c < khz.size(); c++) if (get(1, "channel_khz", c) != khz[c]) other++;
    }
    air_spy = nullptr;
    char s[100];
    snprintf(s, sizeof(s), "%d commands without all of their data: without the link for %d ms, other channels %d times", cut_commands, down_ms, other);
    check(cut_commands > 50 && !down_ms && !other, s);
}


static void s_old_session(void) // a recorded ground radio is on the air beside the true one, while the receiver starts
{
    static const char* const levels[] = { "light", "max" };
    int most = 0, sum = 0;
    for (int k = 0; k < 10; k++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 720 + k);
        recorded.clear();
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "single" }, { "Privacy", levels[k & 1] } });
        power_off(1);
        run_ms(1500);
        air_spy = spy_records;
        run_ms(10000);
        air_spy = nullptr;
        power_off(0); run_ms(1000); power_on(0); run_ms(1500);
        int64_t t = W.now - recorded[0].t0;
        for (auto& f : recorded) play(f, f.t0 + t);
        power_on(1);
        int ms = run_until_true(9000, all_up);
        if (ms < 0) ms = 9000;
        most = std::max(most, ms);
        sum += ms;
    }
    char s[100];
    snprintf(s, sizeof(s), "10 starts: connected after %d ms on average, %d at most", sum / 10, most);
    check(most < 6000, s);
}


// the frames for the receiver are jammed, and sent on a second later
static void spy_holds_back(const tSimFrame* f)
{
    if (f->node) return;
    for (int i = 0; i < get(1, "channels"); i++) {
        tSimFrame r = *f;
        r.hz = get(1, "channel_khz", i) * 1e3;
        r.t0 += 1000 * MS;
        r.t1 += 1000 * MS;
        r.node = SIM_NODES - 1;
        W.air.push_back(r);
    }
}

static void s_held_back(void)
{
    for (int k = 0; k < 2; k++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 740 + k);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "single" }, { "Privacy", (k) ? "max" : "light" } });
        tFeed gcs = { 0, 0, 115200, 400, 40 };
        feeds = { &gcs };
        run_ms(3000);
        W.loss[0][1] = 1;
        run_ms(100);
        size_t bytes = W.node[1].out.size();
        air_spy = spy_holds_back;
        int up_ms = 0;
        for (int i = 0; i < 400; i++) { run_ms(10); if (i >= 150 && get(1, "connected")) up_ms += 10; }
        air_spy = nullptr;
        char s[100];
        snprintf(s, sizeof(s), "every frame a second late: linked for %d ms, %d bytes of them", up_ms, (int)(W.node[1].out.size() - bytes));
        check(!up_ms && W.node[1].out.size() == bytes, s);
        feeds.clear();
        W.loss[0][1] = 0;
        check_ms(run_until_true(5000, all_up), 5000, "the jammer goes: connected");
        data_both_ways(300, 300, 5, "data");
    }
}


static void s_old_one_way(void) // Downlink = off: a recording of an earlier session, then a changed one of this session
{
    static const char* const levels[] = { "light", "max" };
    for (int k = 0; k < 2; k++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 710 + k);
        recorded.clear();
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Radio Scheme", "single" }, { "Privacy", levels[k] } });
        set(0, { { "Tx Downlink", "off" } });
        run_until_true(8000, [] { return !get(1, "connected"); });
        check_ms(run_until_true(8000, [] { return get(1, "connected"); }), 8000, "one way, the receiver has a link");
        tFeed gcs = { 0, 0, 115200, 400, 40 };
        feeds = { &gcs };
        air_spy = spy_records;
        run_ms(4000);
        air_spy = nullptr;
        feeds.clear();
        std::deque<tSimFrame> old = recorded;

        power_off(0); run_ms(2000); power_on(0);
        check_ms(run_until_true(8000, [] { return get(1, "connected"); }), 8000, "the ground radio restarted, connected");
        run_ms(2000);
        recorded.clear();
        air_spy = spy_records;
        run_ms(4000);
        air_spy = nullptr;

        power_off(0); power_off(1); run_ms(1000); power_on(1); run_ms(1500);
        size_t bytes = W.node[1].out.size();
        int sent = W.node[1].sent, up_ms = 0;
        for (int r = 0; r < 3; r++) {
            int64_t t = W.now + 5 * MS - old[0].t0;
            for (auto& f : old) play(f, f.t0 + t);
            for (int i = 0; i < 450; i++) { run_ms(10); if (get(1, "connected")) up_ms += 10; }
        }
        char s[100];
        snprintf(s, sizeof(s), "an earlier session comes again: linked for %d ms, %d bytes of it", up_ms, (int)(W.node[1].out.size() - bytes));
        check(!up_ms && W.node[1].out.size() == bytes, s);

        for (auto& f : recorded) { // "the receiver may send"
            f.data[2 + 4] ^= 0x02;
            uint16_t crc = crc_x25(f.data, f.len - 2);
            memcpy(f.data + f.len - 2, &crc, 2);
        }
        int64_t t = W.now + 5 * MS - recorded[0].t0;
        for (auto& f : recorded) play(f, f.t0 + t);
        run_ms(4500);
        snprintf(s, sizeof(s), "this session's, changed: %d frames sent", W.node[1].sent - sent);
        check(W.node[1].sent == sent, s);

        power_on(0);
        check_ms(run_until_true(8000, [] { return get(1, "connected"); }), 8000, "the ground radio is on: connected");
        tTake at_fc(1, &gcs);
        feeds = { &gcs };
        run_ms(5000);
        gcs.bytes_per_s = 0;
        run_ms(500);
        feeds.clear();
        at_fc.Whole("data");
        check(W.node[1].sent == sent, "it never sends");
    }
}


static void s_restart2(void) // with several receivers the ground radio's frames go on while one still has the old keys
{
    static const char* const levels[] = { "off", "light", "strong" };
    for (int privacy = 0; privacy < 3; privacy++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(2, 90 + privacy);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" }, { "Privacy", levels[privacy] } });
        for (int k = 0; k < 3; k++) {
            int sum = 0, most = 0;
            for (int i = 0; i < 6; i++) {
                power_off(k);
                run_ms(300 + 517 * i);
                power_on(k);
                run_ms(50);
                int ms = run_until_true(20000, all_up);
                if (ms < 0) ms = 20000;
                sum += ms; most = std::max(most, ms);
                run_ms(1500);
            }
            char s[120];
            snprintf(s, sizeof(s), "privacy %s, %s restarted: all back after %d ms on average, %d at most", levels[privacy],
                     (k) ? (k == 1) ? "receiver 1" : "receiver 2" : "the ground radio", sum / 6, most);
            check(most <= 3000, s);
            data_both_ways(200, 200, 3, "data");
        }
    }
}


static const std::string gcs_heartbeat("\xFD\x09\0\0\0\xFF\xBE\0\0\0\0\0\0\0\x06\x08\0\x04\x03\x3D\x48", 21);

static std::string speed_call(void) // as the app sends it before its +++
{
    const char* hex = "596db04537a874d3d4c7f038e73b683d9bf1573a2626855fdcebdf0bbc12f94bd8301e797e4bf23bda6f67a68b84b256bddcdda5795815da084ce5a10bb3bb4c";
    std::string s;
    for (unsigned int c; sscanf(hex, "%2x", &c) == 1; hex += 2) s += (char)c;
    return s;
}


static void s_serial(void) // the ground radio finds the speed of whatever is on its serial port
{
    world_init(1, 90);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    check(get(0, "baud") == 115200, "115200 from the start");

    static const uint32_t bauds[] = { 57600, 230400, 115200, 57600, 115200 };
    for (uint32_t baud : bauds) {
        run_ms(700);
        int ms = 0;
        for (; ms < 20000 && get(0, "baud") != (int)baud; ms += 100) { if (ms % 1000 == 0) put(0, gcs_heartbeat, baud); run_ms(100); }
        char s[100];
        snprintf(s, sizeof(s), "a ground station's heartbeats at %u: its speed", baud);
        check_ms((ms < 20000) ? ms : -1, 20000, s);
        for (int i = 0; i < 5; i++) { put(0, gcs_heartbeat, baud); run_ms(1000); }
        run_ms(1000);

        tFeed gcs = { 0, 0, baud, 400, 40 }, fc = { 1, 1, 115200, 800, 60 };
        feeds = { &gcs, &fc };
        tTake at_fc(1, &gcs), at_gcs(0, &fc);
        size_t from = W.node[0].out.size();
        run_ms(5000);
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(2000);
        feeds.clear();
        at_fc.Whole("data from it"); at_gcs.Whole("data to it");
        bool all = true;
        for (size_t i = from; i < W.node[0].out.size(); i++) if (W.node[0].out[i].baud != baud) all = false;
        check(all && get(0, "baud") == (int)baud, "and all of it at its speed");
    }

    int found = 0;
    for (int i = 0; i < 9; i++) { // the app after a ground station: it calls at its speed, then +++
        uint32_t baud = bauds[i % 3], app = (i < 3) ? 115200 : (i < 6) ? 57600 : 230400;
        for (int k = 0; k < 12; k++) { put(0, gcs_heartbeat, baud); run_ms(1000); }
        for (int k = 0; k < 4; k++) { put(0, speed_call(), app); run_ms(50); }
        run_ms(1100);
        if (has(type(0, "+++", 1900, app), "OK")) found++;
        type(0, "exit\r", 1500, app);
    }
    check(found == 9, "the app is heard at its first try, whatever was there before");

    for (int k = 0; k < 4; k++) { put(0, speed_call(), 57600); run_ms(50); }
    run_ms(1100);
    type(0, "+++", 1900, 57600);
    check(has(type(0, "ATS1?\r", 500, 57600), "57"), "ATS1? tells the speed in use");
    type(0, "pstore\r", 3000, 57600);
    check(get(0, "baud") == 57600, "a restart with new settings keeps the speed");
    run_ms(5000);

    set(0, { { "Tx Ser Baudrate", "230400" } });
    for (int k = 0; k < 10; k++) { put(0, gcs_heartbeat, 57600); run_ms(300); }
    check(get(0, "baud") == 230400, "a speed which was chosen stays");
}


// the port at one end is slower than what comes over the air: the burst waits in both radios' queues
template <int SLOW> static void s_slow_port(void)
{
    world_init(1, 98 + SLOW);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo+" }, { "Tx Ser Baudrate", (SLOW) ? "230400" : "57600" } },
             { { "Rx Ser Baudrate", (SLOW) ? "57600" : "230400" } });
    check_ms(run_until_true(6000, [] { return get(0, "lanes") == 2; }), 6000, "two lanes");
    for (float loss : { 0.0f, 0.2f }) {
        set_loss(loss);
        tFeed feed = { 1 - SLOW, 1, 230400, 2800, (SLOW) ? 2800u : 2300u }; // as much as the two queues hold
        tTake take(SLOW, &feed);
        feeds = { &feed };
        run_ms(20000);
        feed.bytes_per_s = 0;
        run_ms(3000);
        feeds.clear();
        take.Whole((loss) ? "bursts at 230400 to a port at 57600, one of 5 frames lost" : "bursts at 230400 to a port at 57600");
    }
}


static void s_slow_port_of2(void) // the same at the ground radio, which two receivers fill
{
    world_init(2, 106);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo+" }, { "Rx Count", "2" }, { "Tx Ser Baudrate", "57600" } }, { { "Rx Ser Baudrate", "230400" } });
    tFeed feed[2] = { { 1, 1, 230400, 1500, 1500 }, { 2, 2, 230400, 1500, 1500 } };
    tTake first(0, &feed[0]), second(0, &feed[1]);
    feeds = { &feed[0], &feed[1] };
    run_ms(20000);
    feed[0].bytes_per_s = feed[1].bytes_per_s = 0;
    run_ms(3000);
    feeds.clear();
    first.Whole("from the first");
    second.Whole("from the second");
}


template <int BAUD> static void s_fast_port(void) // more than a port at 230400 can take: telemetry, compressed
{
    char baud[8];
    snprintf(baud, sizeof(baud), "%d", BAUD);
    world_init(1, 107);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo+" }, { "Radio Scheme", "dual bonded" }, { "Tx Ser Baudrate", baud } }, { { "Rx Ser Baudrate", baud } });
    run_ms(3000);
    data_both_ways(15000, 15000, 5, "data", 1, BAUD);
    tFeed gcs = { 0, 0, BAUD, 5000, 200 }, fc = { 1, 1, BAUD, 30000, 400 };
    gcs.own = from_ground(false, 50000);
    fc.own = telemetry(0, 200000);
    tTake at_fc(1, &gcs), at_gcs(0, &fc);
    feeds = { &gcs, &fc };
    run_ms(10000);
    gcs.bytes_per_s = fc.bytes_per_s = 0;
    run_ms(2000);
    feeds.clear();
    at_fc.Whole("5000 bytes/s from ground");
    at_gcs.Whole("telemetry, 30000 bytes/s to ground");
}


// telemetry gets compressed: more than twice what the link carries of anything else goes through, whole
template <int BONDED> static void s_compressed(void)
{
    world_init(1, 101 + BONDED);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Long" }, { "Radio Scheme", (BONDED) ? "dual bonded" : "single" } }, { { "Rx Mav Round", "off" } });
    int up, down;
    data_most(10, &up, &down);
    std::vector<uint8_t> telemetry_down = telemetry(0, 200000), telemetry_up = from_ground(false, 50000);
    struct { float loss; float times; const char* what; } c[] = {
        { 0, 2.4f, "telemetry, 2.4 times as much" }, { 0.2f, 1.2f, "one of 5 frames lost, 1.2 times as much" } };
    for (auto& k : c) {
        set_loss(k.loss);
        tFeed gcs = { 0, 0, 115200, (uint32_t)(up * k.times), 40 };
        tFeed fc = { 1, 1, 115200, (uint32_t)(down * k.times), 60 };
        gcs.own = telemetry_up;
        fc.own = telemetry_down;
        tTake at_fc(1, &gcs), at_gcs(0, &fc);
        feeds = { &gcs, &fc };
        run_ms(30000);
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(3000);
        feeds.clear();
        printf("       at most %d bytes/s each way of other data; %s\n", down, k.what);
        at_fc.Whole("from ground");
        at_gcs.Whole("to ground");
    }
    set_loss(0);

    // one end starts again, the other goes on: what comes after is whole
    for (int n = 1; n >= 0; n--) {
        tFeed gcs = { 0, 0, 115200, 500, 40 }, fc = { 1, 1, 115200, 1500, 60 };
        gcs.own = telemetry_up;
        fc.own = telemetry_down;
        feeds = { &gcs, &fc };
        run_ms(5000);
        power_off(n);
        run_ms(300);
        power_on(n);
        check_ms(run_until_true(10000, all_up), 10000, (n) ? "the receiver starts again" : "the ground radio starts again");
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(3000);
        feeds.clear();
        tFeed gcs2 = { 0, 0, 115200, 500, 40 }, fc2 = { 1, 1, 115200, 1500, 60 };
        gcs2.own = telemetry_up;
        fc2.own = telemetry_down;
        tTake at_fc(1, &gcs2), at_gcs(0, &fc2);
        feeds = { &gcs2, &fc2 };
        run_ms(8000);
        gcs2.bytes_per_s = fc2.bytes_per_s = 0;
        run_ms(2000);
        feeds.clear();
        at_fc.Whole("from ground");
        at_gcs.Whole("to ground");
    }

    // a spoiled frame got by its check: an end asks once for a new start, and then as much goes through as before
    for (int n = 1; n >= 0; n--) {
        tFeed gcs = { 0, 0, 115200, 500, 40 }, fc = { 1, 1, 115200, 1500, 60 };
        gcs.own = telemetry_up;
        fc.own = telemetry_down;
        feeds = { &gcs, &fc };
        run_ms(2000);
        int asked[2] = { get(0, "stream_asked"), get(1, "stream_asked") };
        get(n, "stream_spoil");
        run_ms(3000);
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(2000);
        feeds.clear();
        for (int k = 0; k < 2; k++) asked[k] = get(k, "stream_asked") - asked[k];
        check(asked[n] == 1 && !asked[1 - n], (n) ? "a spoiled payload, the receiver asks once" : "a spoiled payload, the ground radio asks once");
        tFeed gcs2 = { 0, 0, 115200, (uint32_t)(up * 2.4f), 40 }, fc2 = { 1, 1, 115200, (uint32_t)(down * 2.4f), 60 };
        gcs2.own = telemetry_up;
        fc2.own = telemetry_down;
        tTake at_fc(1, &gcs2), at_gcs(0, &fc2);
        feeds = { &gcs2, &fc2 };
        run_ms(10000);
        gcs2.bytes_per_s = fc2.bytes_per_s = 0;
        run_ms(3000);
        feeds.clear();
        at_fc.Whole("then 2.4 times as much, from ground");
        at_gcs.Whole("then 2.4 times as much, to ground");
    }
}


// Rx Mav Round, auto from the factory: with the link full telemetry comes with fewer digits, and more of it. Else as it was sent
template <int MODE> static void s_rounded(void)
{
    world_init(1, 103 + MODE);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Long" }, { "Radio Scheme", "single" } }, { { "Rx Ser Link Mode", (MODE) ? "mavlink" : "transp." } });
    std::vector<uint8_t> down;
    for (int n = 0; down.size() < 200000; n++) { // ATTITUDE, LOCAL_POSITION_NED and PARAM_VALUE, whose floats all move
        tBytes p(4);
        float f[6] = { 0.1f * sinf(n * 0.01f), 0.2f * cosf(n * 0.013f), n * 0.0001f, sinf(n * 0.02f), cosf(n * 0.02f), 12.3f + sinf(n * 0.03f) };
        for (float& x : f) x += telemetry_rnd(10000) * 1e-6f; // noise
        p[0] = n; p[1] = n >> 8;
        p.insert(p.end(), (uint8_t*)f, (uint8_t*)(f + 6));
        if (n % 20 == 19) { p.resize(25); mavlink_frame(down, true, n, 1, 22, p, 220); } else mavlink_frame(down, true, n, 1, (n & 1) ? 32 : 30, p, (n & 1) ? 185 : 39);
    }
    for (int full = 0; full < 2; full++) {
        tFeed fc = { 1, 1, 115200, (full) ? 8500u : 500u, 100 };
        fc.own = down;
        size_t from = W.node[0].out.size();
        feeds = { &fc };
        run_ms(15000);
        fc.LastWhole();
        run_ms(4000);
        feeds.clear();
        tBytes got;
        for (size_t i = from; i < W.node[0].out.size(); i++) got.push_back(W.node[0].out[i].c);
        std::vector<tBytes> a = messages(down), b = messages(got);
        int same = 0, rounded = 0, wrong = 0, left_out = 0; // the MAVLink modes leave out one that a newer one follows
        size_t len = 0, other = 0;
        for (size_t i = 0; i < b.size(); i++) {
            if (b[i][5] != 1) { other += b[i].size(); b.erase(b.begin() + i--); continue; } // the radio's own
            len += b[i].size();
            while (i < a.size() && a[i][4] != b[i][4]) { a.erase(a.begin() + i); left_out++; }
            if (i >= a.size()) { wrong++; break; }
            if (a[i] == b[i]) { same++; continue; }
            uint16_t crc = 0xFFFF;
            for (size_t k = 1; k + 2 < b[i].size(); k++) crc = crc16(crc, b[i][k]);
            crc = crc16(crc, (b[i][7] == 32) ? 185 : 39);
            bool ok = b[i].size() == a[i].size() && (b[i][7] == 30 || b[i][7] == 32) && b[i][b[i].size() - 2] == (uint8_t)crc && b[i].back() == crc >> 8;
            int first = (b[i][7] == 32) ? 26 : 14; // behind the position, which stays
            for (size_t k = 0; ok && k + 2 < b[i].size(); k += 1) if (a[i][k] != b[i][k] && (int)k < first) ok = false;
            for (size_t k = first; ok && k + 4 < b[i].size(); k += 4) {
                float x, y;
                memcpy(&x, &a[i][k], 4); memcpy(&y, &b[i][k], 4);
                if (fabsf(x - y) > fabsf(x) * 0.000125f) ok = false;
            }
            if (ok) rounded++; else wrong++;
        }
        printf("       %d messages as they were sent, %d rounded, %d wrong, %d left out\n", same, rounded, wrong, left_out);
        check(len + other == got.size() && len > ((full) ? 115000 : 7000) && !wrong && left_out <= ((MODE) ? (int)b.size() / 10 : 0), (full) ? "whole with the link full" : "whole with the link at ease");
        check((full) ? rounded > (int)b.size() / 2 : !rounded, (full) ? "most of them rounded" : "none is rounded");
    }
}


// so do the messages of the MAVLink and MSP modes
template <int MODE> static void s_messages(void)
{
    const char* modes[] = { "transparent", "mavlink", "mavlinkX", "mspX" };
    int kind = (MODE == 3) ? 3 : 0;
    std::vector<uint8_t> telemetry_down = telemetry(kind, 200000), telemetry_up = from_ground(kind == 3, 50000);
    struct { float loss; int up, down; } c[] = { { 0, 1000, 3300 }, { 0.2f, 500, 1600 } };
    for (auto& k : c) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 110 + MODE);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Long" }, { "Radio Scheme", "single" } }, { { "Rx Ser Link Mode", modes[MODE] } });
        set_loss(k.loss);
        tFeed gcs = { 0, 0, 115200, (uint32_t)k.up, 40 }, fc = { 1, 1, 115200, (uint32_t)k.down, 60 };
        gcs.own = telemetry_up;
        fc.own = telemetry_down;
        tTakeMessages at_fc(1, &gcs), at_gcs(0, &fc);
        feeds = { &gcs, &fc };
        run_ms(20000);
        int data_up = get(1, "data_up"), data_max = get(1, "data_max");
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(3000);
        feeds.clear();
        printf("       a frame has room for %d bytes, the autopilot is told of %d\n", data_max, data_up);
        check(data_up > 2 * data_max, "it can send more");
        printf("       %s, %.0f %% of the frames lost, %d and %d bytes/s\n", modes[MODE], k.loss * 100, k.up, k.down);
        at_fc.Most("from ground", 100);
        at_gcs.Most("to ground", 100);
    }
}


// the tool's loopback test: its data is no message, and comes back whole in any mode. OF: receivers, the others keep sending
template <int MODE, int OF> static void s_loopback(void)
{
    const char* modes[] = { "transp.", "mavlink", "mavlinkX", "mspX" };
    int kind = (MODE == 3) ? 3 : 0;
    world_init(OF, 230 + MODE + 10 * OF);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", (OF == 1) ? "1" : "2" } }, { { "Rx Ser Link Mode", modes[MODE] } });
    std::vector<uint8_t> telemetry_down = telemetry(kind, 100000), telemetry_up = from_ground(kind == 3, 50000);
    tFeed fc1 = { 1, 1, 115200, 600, 60 }, fc2 = { 2, 2, 115200, 600, 60 };
    if (MODE) fc1.own = fc2.own = telemetry_down;
    auto test = [](const char* on) {
        run_ms(1100);
        bool ok = has(type(0, "+++", 1500), "OK") && has(ask(std::string("p Rx Test = ") + on), on);
        run_ms(500);
        type(0, "exit;", 300);
        check(ok, (std::string("Rx Test = ") + on).c_str());
    };
    test("loopback");
    feeds = { &fc1 }; // what comes in at the receiver under test goes nowhere
    if (OF > 1) feeds.push_back(&fc2);
    run_ms(1000);

    tFeed tool = { 0, 0, 115200, 700, 48 };
    tTake back(0, &tool);
    size_t from = W.node[1].out.size(), at_tool = W.node[0].out.size();
    feeds.push_back(&tool);
    run_ms(8000);
    tool.bytes_per_s = 0;
    run_ms(2500);
    back.Whole("it comes back, all of it");
    check(W.node[0].out.size() - at_tool == tool.sent.size(), "and nothing else");
    check(W.node[1].out.size() == from, "and not out of the receiver's port");
    feeds.clear();
    run_ms(1000);

    test("off");
    tFeed gcs = { 0, 0, 115200, 400, 40 }, fc = { 1, 1, 115200, 600, 60 };
    feeds = { &gcs, &fc };
    if (MODE) {
        gcs.own = telemetry_up;
        fc.own = telemetry_down;
        tTakeMessages at_fc(1, &gcs), at_gcs(0, &fc);
        run_ms(8000);
        gcs.LastWhole();
        fc.LastWhole();
        run_ms(2500);
        at_fc.Most("after it, from ground", 100);
        at_gcs.Most("after it, to ground", 100);
    } else {
        tTake at_fc(1, &gcs), at_gcs(0, &fc);
        run_ms(8000);
        gcs.bytes_per_s = fc.bytes_per_s = 0;
        run_ms(2500);
        at_fc.Whole("after it, from ground");
        at_gcs.Whole("after it, to ground");
    }
    feeds.clear();
}


template <int MODE> static void s_messages_of2(void)
{
    const char* modes[] = { "transparent", "mavlink", "mavlinkX" };
    world_init(2, 115 + MODE);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } }, { { "Rx Ser Link Mode", modes[MODE] } });
    std::vector<uint8_t> t0 = from_ground(false, 100000), t1 = telemetry(0, 100000), t2 = telemetry(0, 100000);
    tFeed gcs = { 0, 0, 115200, 500, 40 }, fc1 = { 1, 1, 115200, 900, 60 }, fc2 = { 2, 2, 115200, 900, 60 };
    gcs.own = t0;
    fc1.own = t1;
    fc2.own = t2;
    tTakeMessages at_fc1(1, &gcs), at_fc2(2, &gcs), of_fc1(0, &fc1), of_fc2(0, &fc2);
    feeds = { &gcs, &fc1, &fc2 };
    run_ms(10000);
    gcs.bytes_per_s = fc1.bytes_per_s = fc2.bytes_per_s = 0;
    run_ms(2000);
    feeds.clear();
    at_fc1.Most("from ground to the first", 100);
    at_fc2.Most("from ground to the second", 100);
    of_fc1.Most("to ground from the first", 100);
    of_fc2.Most("to ground from the second", 100);
}


// what each of several receivers sends is compressed too: about twice what its answers carry of anything else
template <int NUM> static void s_compressed_of(void)
{
    static const char* const names[] = { "", "1", "2", "3", "4" };
    world_init(NUM, 118 + NUM);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", names[NUM] } }, { { "Rx Ser Link Mode", "mavlink" } });
    int room = get(1, "data_max") * 1000 / get(0, "cycle_ms");
    std::vector<uint8_t> own[NUM + 1];
    own[0] = from_ground(false, 50000);
    for (int n = 1; n <= NUM; n++) own[n] = telemetry(0, 200000);

    auto send = [&](float times, int ms, const char* what, int percent = 100) {
        std::vector<tFeed> f;
        for (int n = 0; n <= NUM; n++) {
            f.push_back({ n, (uint8_t)n, 115200, (uint32_t)((n) ? room * times : 200), 60 });
            f[n].own = own[n];
        }
        std::vector<tTakeMessages> at;
        for (int n = 1; n <= NUM; n++) { at.push_back(tTakeMessages(n, &f[0])); at.push_back(tTakeMessages(0, &f[n])); }
        for (auto& k : f) feeds.push_back(&k);
        run_ms(ms);
        for (auto& k : f) k.LastWhole();
        run_ms(2000);
        feeds.clear();
        for (size_t i = 0; i < at.size(); i++) {
            char s[100];
            snprintf(s, sizeof(s), "%s, receiver %d %s", what, (int)i / 2 + 1, (i & 1) ? "to ground" : "from ground");
            at[i].Most(s, percent);
        }
    };

    printf("       the answers of one receiver have room for %d bytes/s\n", room);
    float most = (NUM > 2) ? 1.8f : 2.2f; // the shorter the frames, the more of each the coder's ends take
    const char* most_text = (NUM > 2) ? "1.8 times as much" : "2.2 times as much";
    send(most, 20000, most_text);
    set_loss(0.2f);
    send(1.2f, 20000, "one of 5 frames lost, 1.2 times as much");
    set_loss(0);
    for (int n = NUM; n >= 0; n -= NUM) {
        power_off(n);
        run_ms((n) ? 4000 : 300);
        power_on(n);
        check_ms(run_until_true(20000, all_up), 20000, (n) ? "a receiver was off, all are back" : "the ground radio was off, all are back");
        run_ms(1000);
        send(most, 5000, most_text);
    }
    int asked = get(0, "stream_asked");
    get(0, "stream_spoil");
    send(most, 5000, "a spoiled payload, most of it", 70);
    send(most, 5000, "after that");
    check(get(0, "stream_asked") == asked + 1, "the ground radio asked once");
}


static void s_scan(void) // the channel scan shows where the WiFi is, and the link comes back after it
{
    world_init(1, 95);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    W.jammer = { { 0, 2427, 2447, -50, 23 * MS, 8 * MS } };
    run_ms(1100);
    check(has(type(0, "+++", 1500), "OK"), "+++ opens the command line");
    std::string s = type(0, "scan;", 5000);
    check(!get(0, "connected") && !get(1, "connected"), "the link stands still");

    int passes = 0, loudest[80] = {};
    for (size_t at = 0; (at = s.find("scan 2401000+1000:", at)) != std::string::npos; passes++) {
        const char* p = s.c_str() + at + 18;
        char* end;
        int v[80], n = 0;
        while (n < 80 && *p == ' ') { v[n++] = -strtol(p, &end, 10); p = end; }
        at++;
        if (n < 80) break; // it was not over yet
        for (int i = 0; i < 80; i++) {
            loudest[i] = (passes) ? std::max(loudest[i], v[i]) : v[i];
        }
    }
    printf("       %d passes, 2411 MHz %d dBm, 2437 MHz %d dBm\n", passes, loudest[10], loudest[36]);
    check(passes >= 8, "a pass takes about half a second");
    bool there = true, only = true;
    for (int i = 0; i < 80; i++) {
        int mhz = 2401 + i;
        if (mhz >= 2428 && mhz <= 2446 && loudest[i] < -55) there = false;
        if ((mhz <= 2425 || mhz >= 2449) && loudest[i] > -90) only = false;
    }
    check(there, "it shows on every channel of the WiFi");
    check(only, "and on no other");

    check(has(type(0, "x", 500), "scan stopped"), "a character stops it");
    check_ms(run_until_true(5000, all_up), 5000, "connected again");
    check(has(type(0, "log;", 1500), "channel scan"), "the log tells of it");
    type(0, "scan;", 1000);
    run_ms(58000);
    check(!get(0, "connected"), "left alone it goes on for a minute");
    check_ms(run_until_true(8000, all_up), 8000, "then the link is back");
    check(has(type(0, "v;", 1000), "Tx:"), "the command line works as before");
    type(0, "exit;", 1500);
    data_both_ways(400, 800, 5, "data");
}


//-- a new firmware for the receiver over the link: the tool's end, as tool/src/lib/device/rx-update.ts has it

static uint16_t crc_x25(const uint8_t* data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        uint8_t t = data[i] ^ (crc & 0xFF);
        t ^= t << 4;
        crc = (crc >> 8) ^ (t << 8) ^ (t << 3) ^ (t >> 4);
    }
    return crc;
}


static std::string update_image(int len, const std::string& marker, uint8_t id)
{
    std::string s;
    for (int i = 0; i < len; i++) s += (char)rnd();
    s[0] = 0xE9;
    for (int i = 0; i < 32; i++) s[SIM_ID_AT + i] = id;
    s.replace(len / 2, marker.size(), marker);
    do { // its last byte is not one of an erased flash
        s[1]++;
        uint32_t sum = 0;
        for (int i = 0; i < len - 4; i++) sum = sum * 31 + (uint8_t)s[i];
        memcpy(&s[len - 4], &sum, 4);
    } while (s[len - 1] == '\xFF');
    return s;
}


static const uint32_t WINDOW = 960; // of what is on its way

struct tUpdater
{
    enum { ASK, BEGIN, DATA, END, GO };
    enum { NOT_HERE, READY, WRITING, CHECKED, DONE, FAILED };

    const std::string& image;
    size_t pos = W.node[0].out.size();
    std::string in;
    int state = -1, error = 0, running = -1;
    uint32_t next = 0, sent = 0;
    int64_t t_moved = W.now, t_asked = 0, t_begun = 0;
    bool begun = false;

    tUpdater(const std::string& _image) : image(_image) {}

    void Send(uint8_t what, uint32_t value, const std::string& data = "")
    {
        std::string f("U");
        f += (char)what;
        f += (char)data.size();
        f.append((char*)&value, 4);
        f += data;
        uint16_t crc = crc_x25((const uint8_t*)f.data(), f.size());
        f.append((char*)&crc, 2);
        put(0, f);
        t_asked = W.now;
    }

    bool Heard(void) // the newest status
    {
        bool any = false;
        for (auto& out = W.node[0].out; pos < out.size(); pos++) in += (char)out[pos].c;
        while (in.size() >= 18) {
            const uint8_t* d = (const uint8_t*)in.data();
            uint16_t crc = crc_x25(d, 16);
            if (d[0] != 'U' || memcmp(d + 16, &crc, 2)) { in.erase(0, 1); continue; }
            if (begun && d[3] != (uint8_t)image.back() && d[1] != READY) { in.erase(0, 18); continue; } // of the one before
            state = d[1]; error = d[2]; running = d[8];
            uint32_t n;
            memcpy(&n, d + 4, 4);
            if (n != next) t_moved = W.now;
            next = n;
            if (sent < next) sent = next;
            in.erase(0, 18);
            any = true;
        }
        return any;
    }

    // goes on until it is done, failed, or the time or the bytes are over; hold: without the restart
    void Run(int ms, uint32_t until = UINT32_MAX, bool hold = false)
    {
        int64_t end = W.now + ms * MS;
        t_moved = W.now;
        while (W.now < end && state != DONE && next < until) {
            run_ms(10);
            Heard();
            if (state == FAILED && begun) return;
            if (state == READY && running == (uint8_t)image[SIM_ID_AT]) { state = DONE; return; } // the one status was lost
            if (state == NOT_HERE) return;
            if (state == CHECKED && begun) { if (hold) return; if (W.now - t_asked > 300 * MS) Send(GO, 0); continue; }
            if (state != WRITING || !begun) {
                if (state >= 0 && state != FAILED && (!begun || W.now - t_begun > 3000 * MS)) {
                    Send(BEGIN, image.size(), image.substr(image.size() - 8));
                    begun = true;
                    t_begun = W.now;
                    sent = 0;
                } else if (W.now - t_asked > 300 * MS) {
                    Send(ASK, 0);
                }
                continue;
            }
            if (next == image.size()) { if (W.now - t_asked > 1000 * MS || sent == next) { Send(END, next); sent = next + 1; } continue; }
            if (W.now - t_moved > 500 * MS) { sent = next; t_moved = W.now; }
            while (sent < image.size() && sent - next < WINDOW) {
                size_t n = std::min<size_t>(240, image.size() - sent);
                Send(DATA, sent, image.substr(sent, n));
                sent += n;
            }
            if (W.now - t_asked > 300 * MS) Send(ASK, 0);
        }
    }

    // what runs there after the restart
    int Running(int ms)
    {
        int64_t end = W.now + ms * MS;
        state = -1;
        while (W.now < end && state != READY) { run_ms(250); Send(ASK, 0); Heard(); }
        return (state == READY) ? running : -1;
    }
};


static std::string marker(void) { return "TetherLRS:Rx:" + board_name() + ":v2."; }

static void update_open(void)
{
    run_ms(1100);
    std::string s = type(0, "+++", 1500);
    if (!has(s, "OK")) type(0, ";", 200); // it was in command mode already
    check(has(type(0, "update rx;", 30), "sends the receiver a firmware"), "update rx opens the way");
}


static void update_close(void)
{
    check(has(type(0, "", 3500), "update rx: over"), "the command line is back when nothing comes");
}


static void s_update(void)
{
    world_init(1, 97);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    std::string good = update_image(80000, marker(), 0x5A);

    update_open();
    size_t fc_from = W.node[1].out.size();
    int64_t t = W.now;
    tUpdater u(good);
    u.Run(60000);
    char s[120];
    snprintf(s, sizeof(s), "80000 bytes and the check of them in %.1f s", (W.now - t) / 1e9);
    check(u.state == tUpdater::DONE, s);
    snprintf(s, sizeof(s), "its commands count as heard: LQ %d %% and %d %%", get(0, "lq_serial"), get(1, "lq_serial"));
    check(get(0, "lq_serial") >= 95 && get(1, "lq_serial") >= 95, s);
    check(W.node[1].out.size() == fc_from, "nothing of it reaches the autopilot");
    check(u.Running(10000) == 0x5A, "the new firmware runs");
    run_ms(200); // it writes that to its flash
    check(get(1, "slot_running") == 1 && W.node[1].host.slot_state[1] == 2, "and is good to stay");
    update_close();
    check(has(type(0, "log rx;", 1500), "new firmware is in use"), "the receiver's log tells of it");
    type(0, "exit;", 1500);
    data_both_ways(400, 800, 5, "data");

    set_loss(0.1); // and the ground radio goes in between
    std::string next = update_image(80000, marker(), 0x33);
    update_open();
    tUpdater a(next);
    a.Run(60000, 30000);
    check(a.next >= 30000 && a.state == tUpdater::WRITING, "one frame in ten lost: it goes on");
    power_off(0);
    run_ms(8000);
    power_on(0);
    check_ms(run_until_true(10000, all_up), 10000, "the ground radio was away: connected");
    update_open();
    tUpdater b(next);
    b.Run(3000);
    check(b.next >= 30000, "it goes on where it was");
    b.Run(60000);
    check(b.state == tUpdater::DONE && b.Running(10000) == 0x33, "and that firmware runs");
    update_close();
    set_loss(0);
}


// a receiver that starts again before the ground radio misses it says what it is and how it is set, or the ground radio
// would go on with what it knew: after an update, the old version
static void s_back_told(void)
{
    static const char* const privacy[] = { "off", "strong" };
    const std::string none;
    for (int k = 0; k < 2; k++) {
        for (int n = 0; n < W.num; n++) { power_off(n); W.node[n].host.nvs_len = 0; }
        world_init(1, 262 + k);
        bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Medium" }, { "Privacy", privacy[k] } });
        run_ms(1100);
        check(has(type(0, "+++", 1500), "OK"), privacy[k]);
        int told = 0, unnoticed = 0;
        for (int i = 0; i < 10; i++) {
            if (i >= 5) set_loss(0.3);
            bool is_set = has(ask("p rx_snd_radiostat = off"), "Rx Snd RadioStat = off"); // not stored: gone when it starts again
            bool update = (i & 1); // the tool asks it about its update meanwhile, and that is the first the receiver hears
            tFeed fc = { 1, 1, 115200, 300, 60 };
            feeds = { &fc };
            run_ms(500 + 37 * i);
            tUpdater u(none);
            if (update) { type(0, "update rx;", 30); u.Running(300); }
            power_off(1);
            run_ms(20);
            power_on(1);
            bool missed = false;
            if (run_until_true(20000, [&] { missed = missed || !get(0, "connected"); return all_up(); }) < 0) { check(false, "connected"); return; }
            if (!missed) unnoticed++;
            if (update) u.Running(2000);
            run_ms((update) ? 4000 : 3000);
            feeds.clear();
            if (is_set && has(ask("p rx_snd_radiostat"), "Rx Snd RadioStat = auto")) told++;
            set_loss(0);
            run_ms(500);
        }
        printf("       10 restarts, %d which the ground radio did not notice, told after %d\n", unnoticed, told);
        check((k || unnoticed >= 3) && told == 10, "it knows how the receiver is set after each of them");
    }
}


static void s_update_bad(void)
{
    world_init(1, 98);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Turbo" }, { "Privacy", "strong" } });

    int starts = W.node[1].starts;

    const struct { std::string marker; bool damaged; int error; const char* what; } bad[] = {
        { "TetherLRS:Rx:GENERIC 900 TD PA:v2.", false, 3, "another board's firmware is refused" },
        { "TetherLRS:Tx:GENERIC 2400 TD PA:v2.", false, 3, "a ground radio's too" },
        { "TetherLRS:Rx:GENERIC 2400 TD PA:v1.", false, 3, "and one of another major version" },
        { marker(), true, 4, "a damaged one too" },
    };
    for (auto& b : bad) {
        std::string image = update_image(20000, b.marker, 0x77);
        if (b.damaged) image[5000] ^= 1;
        update_open();
        tUpdater u(image);
        u.Run(30000);
        check(u.state == tUpdater::FAILED && u.error == b.error, b.what);
        update_close();
    }
    std::string large = update_image(SIM_SLOT_SIZE + 4, marker(), 0x78);
    update_open();
    tUpdater l(large);
    l.Run(30000);
    check(l.state == tUpdater::FAILED && l.error == 1, "one that has no room is refused");
    update_close();
    check(get(1, "slot_running") == 0 && W.node[1].starts == starts, "the receiver runs what it ran");

    std::string deaf = update_image(20000, marker(), 0x44);
    update_open();
    tUpdater u(deaf);
    u.Run(30000);
    check(u.state == tUpdater::DONE, "a good one goes in");
    set_path(200); // as if it could not hear the ground radio
    run_ms(20000);
    check(get(1, "slot_running") == 1, "it runs, and hears nothing");
    int ms = run_until_true(60000, [] { return get(1, "slot_running") == 0; });
    check_ms(ms, 60000, "it goes back to the one before");
    set_path(70);
    check_ms(run_until_true(10000, all_up), 10000, "which has the link");
    run_ms(4000);
    check(has(type(0, "log rx;", 1500), "back to the one before"), "the receiver's log tells of it");
    run_ms(8000);
    check(get(1, "slot_running") == 0 && !W.node[1].host.nvs_update, "and it stays");
    type(0, "exit;", 1500);
    data_both_ways(400, 800, 5, "data");
}


// Both ends get a firmware whose frames the one before cannot hear: the receivers hold it until all of them have it, and
// then look for the ground radio with either
static void s_update_pair(void)
{
    world_init(2, 96);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" }, { "Rx Count", "2" } });
    int ground = 0; // the firmware it has
    auto go_on = [&](int ms, bool until_all_up = false) {
        for (int64_t end = W.now + ms * MS; W.now < end; ) {
            run_ms(50);
            for (int n = 1; n <= 2; n++) W.path_db[0][n] = W.path_db[n][0] = (get(n, "slot_running") == ground) ? 70 : 200;
            if (until_all_up && all_up()) return true;
        }
        return false;
    };
    auto runs = [](int slot) { return get(1, "slot_running") == slot && get(2, "slot_running") == slot; };
    auto select = [](int slot) {
        run_ms(1100);
        if (!has(type(0, "+++", 1500), "OK")) type(0, ";", 200); // it was in command mode already
        ask("setrx = " + std::to_string(slot));
        check(run_until_true(10000, [] { return has(ask("v"), "Rx: " + board_name()); }) >= 0, "the receiver is picked");
    };

    std::string image = update_image(60000, marker(), 0x5A);
    for (int round = 0; round < 2; round++) { // 0: the ground radio does not get it after all
        for (int slot = 0; slot < 2; slot++) {
            select(slot);
            update_open();
            tUpdater u(image);
            u.Run(60000, UINT32_MAX, true);
            check(u.state == tUpdater::CHECKED, "it is there and checked");
            run_ms(6000);
            check(all_up() && runs(0), "and waits, the link goes on");
            type(0, "", 3500);
        }
        for (int slot = 0; slot < 2; slot++) {
            select(slot);
            update_open();
            tUpdater u(image);
            u.Run(8000); // it is there already
            check(u.state == tUpdater::DONE, "it restarts with it");
            W.path_db[0][slot + 1] = W.path_db[slot + 1][0] = 200;
            if (!slot) type(0, "", 3500);
        }
        power_off(0);
        go_on(7000); // the last one waits 5 s for the ground radio to know
        check(runs(1), "both run the new one");
        if (round) { // the power goes and comes back in between
            power_off(1);
            power_on(1);
            go_on(1000);
            check(get(1, "slot_running") == 0, "after a power cut the one before runs");
        }
        go_on(90000); // it takes longer than their first turn
        ground = round;
        power_on(0);
        check(go_on(130000, true) && runs(ground), (ground) ? "both have the link, with the new firmware" : "both have the link, with the one before");
        go_on(130000);
        check(all_up() && runs(ground) && !W.node[1].host.nvs_update && !W.node[2].host.nvs_update, "and it stays");
        type(0, "exit;", 1500);
    }
    data_both_ways(400, 800, 5, "data");

    // a firmware that came by cable meanwhile does not take turns with an older one
    power_off(0);
    power_off(1);
    W.node[1].host.nvs_update = 0x1111111122222222;
    power_on(1);
    int starts = W.node[1].starts;
    run_ms(130000);
    check(W.node[1].starts == starts && !W.node[1].host.nvs_update, "one that came by cable stays");
}


// what history says, a line per session
static std::vector<std::string> sessions(void)
{
    std::string s = type(0, "history;", 800), l;
    std::vector<std::string> v;
    for (char c : s) { if (c != '\n') { l += c; continue; } if (has(l, " s, at worst")) v.push_back(l); l.clear(); }
    return v;
}


static void s_history(void) // the ground radio's link history
{
    world_init(1, 99);
    bind_all({ { "Bind Phrase", "simula" }, { "Mode", "Fast" } });
    run_ms(100000); // what another firmware left is erased while no receiver is there, or after a session
    power_off(1);
    run_ms(61000);
    type(0, "+++", 1500);
    size_t before = sessions().size();
    run_ms(20000);
    type(0, "exit;", 1500);
    check(W.node[0].host.spare_erased >= SIM_SPARE_SIZE / 4096 / 2, "half of its flash is erased for the next session");
    int erased = W.node[0].host.spare_erased;

    power_on(1);
    check_ms(run_until_true(10000, all_up), 10000, "a session begins");
    data_both_ways(400, 800, 60, "data");
    set_path(105); // weak for a while
    run_ms(10000);
    set_path(200); // away and back
    run_ms(8000);
    set_path(70);
    run_ms(30000);
    set_path(200);
    run_ms(70000);
    check(W.node[0].host.spare_erased == erased || !all_up(), "nothing is erased while there is a link");
    type(0, "+++", 1500);
    std::vector<std::string> f = sessions();
    check(f.size() == before + 1, "it is one session, also with the link lost for 8 s");
    if (f.size()) printf("     %s\n", f.back().c_str());
    check(f.size() && has(f.back(), "link lost 1 time") && !has(f.back(), "now"), "the link lost once: the end does not count");

    std::string s = type(0, ("history " + std::to_string((f.size()) ? atoi(f.back().c_str()) : 1) + ";").c_str(), 3000);
    int seconds = 0, events = 0, lines = -1, last = -1, jumps = 0, without = 0;
    std::string l;
    for (char c : s) {
        if (c != '\n') { l += c; continue; }
        if (l[0] == '#') events++;
        if (isdigit(l[0]) && has(l, ",Fast,2.4")) {
            int t = atoi(l.c_str());
            if (last >= 0 && abs(t - last - 1) > 1) jumps++;
            last = t;
            seconds++;
            if (has(l, ",,,0,0,,")) without++;
        }
        sscanf(l.c_str(), "  end, %d lines", &lines);
        l.clear();
    }
    if (getenv("SHOW")) printf("%s", s.c_str());
    printf("       %d seconds, %d of them without the link, %d events\n", seconds, without, events);
    check(seconds > 160 && !jumps && lines == seconds + events, "a line for every second, and the end tells how many");
    check(without > 60 && without < 75 && has(s, "link lost, last heard at"), "and what happened in between");

    set_path(70);
    run_until_true(10000, all_up);
    run_ms(3000);
    set_path(200);
    run_ms(65000);
    check(sessions().size() == f.size(), "a link of some seconds is no session");
    set_path(70);
    run_until_true(10000, all_up);
    run_ms(20000);
    f = sessions();
    check(f.size() == before + 2 && has(f.back(), ", now"), "the next one has the next line, while it goes on");
    power_off(0);
    run_ms(1000);
    power_on(0);
    run_until_true(10000, all_up);
    run_ms(20000);
    type(0, "+++", 1500);
    f = sessions();
    check(f.size() == before + 3 && has(f.back(), ", now") && !has(f[f.size() - 2], "now"), "after the power went the record is there, and a new session begins");
    check(has(type(0, "history 999;", 1000), "no such session"), "a number that is not there");
}


//-- the ground radio's display

enum { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_CENTER };


static bool dot(int x, int y) { return get(0, "screen", y / 8 * 128 + x) >> (y % 8) & 1; }


// whether the small letters of a text are there, anywhere, also dark on light
static bool shows(const char* text)
{
    static bool d[64][128];
    for (int y = 0; y < 64; y++) for (int x = 0; x < 128; x++) d[y][x] = dot(x, y);
    int len = strlen(text);
    for (int y = 0; y < 57; y++) {
        for (int x = 0; x + 6 * len <= 129; x++) {
            bool same = true, other = true;
            for (int i = 0; i < 6 * len && (same || other); i++) {
                for (int k = 0; k < 7 && x + i < 128; k++) {
                    bool want = font6x8[(text[i / 6] - ' ') * 6 + i % 6] >> k & 1;
                    if (d[y + k][x + i] == want) other = false; else same = false;
                }
            }
            if (same || other) return true;
        }
    }
    return false;
}


static void shot(const char* name) // SHOTS=<directory>: as a picture
{
    if (!getenv("SHOTS")) return;
    FILE* f = fopen((std::string(getenv("SHOTS")) + "/" + name + ".pgm").c_str(), "wb");
    if (!f) return;
    fprintf(f, "P5 128 64 255\n");
    for (int y = 0; y < 64; y++) for (int x = 0; x < 128; x++) fputc((dot(x, y)) ? 255 : 0, f);
    fclose(f);
}


static void press(int key, int ms = 100)
{
    get(0, "keys", 1 << key);
    run_ms(ms);
    get(0, "keys", 0);
    run_ms(150);
}


static void see(const char* name, std::initializer_list<const char*> texts, int ms = 0)
{
    run_ms(ms);
    shot(name);
    for (auto s : texts) if (!shows(s)) { printf("  BAD  %s does not show '%s'\n", name, s); failures++; }
    printf("  ok   %s\n", name);
}


static void s_display(void)
{
    world_init(1, 61);
    set_path(75);
    power_on(0);
    check_ms(run_until_true(3000, [] { return get(0, "screen_on"); }), 3000, "it is on");
    run_ms(400);
    see("start", { "v2.0" });
    run_ms(1300);
    see("link_none", { "Link", "No link", "LQ" });
    power_off(0);

    W.node[0].host.nvs_len = 0;
    bind_all({ { "Mode", "Fast" }, { "Privacy", "strong" } }, { { "Rx Ser Link Mode", "mavlink" } });
    run_ms(4000);
    see("link", { "Link", "Fast", "Tx ", "Rx ", " dBm", "Margin ", " dB" });
    int bytes = get(0, "screen_bytes");
    run_ms(20000);
    bytes = get(0, "screen_bytes") - bytes;
    printf("       %d bytes a second go to it, a whole picture four times a second were 4096\n", bytes / 20);
    check(bytes / 20 < 1200, "only what changed goes to it");

    // an autopilot at the other end
    tFeed fc = { 1, 1, 115200, 1500, 60 };
    std::vector<uint8_t> m;
    uint8_t seq = 0;
    for (int i = 0; i < 500; i++) {
        std::vector<uint8_t> battery(31), gps(30), hud(20);
        battery[14] = 15800 & 0xFF; battery[15] = 15800 >> 8; // mV
        battery[16] = 1230 & 0xFF; battery[17] = 1230 >> 8; // cA
        battery[30] = 87;
        gps[28] = 3;
        gps[29] = 17;
        float v[3] = { 21.0f, 19.6f, 123.0f }; // airspeed, ground speed, height
        memcpy(hud.data(), v, 12);
        mavlink_frame(m, true, seq++, 1, 0, { 0, 0, 0, 0, 1, 3, 0x81, 4, 3 }, 50); // an ArduPilot plane, armed
        mavlink_frame(m, true, seq++, 1, 1, battery, 124);
        mavlink_frame(m, true, seq++, 1, 24, gps, 24);
        mavlink_frame(m, true, seq++, 1, 74, hud, 20);
    }
    fc.own = m;
    feeds = { &fc };
    run_ms(5000);
    press(KEY_DOWN);
    see("autopilot", { "Autopilot", "ArduPilot plane", "ARMED", "Bat 15.8V 12.3A 87%", "GPS 3D 17 sats", "Alt 123m Spd 20m/s", "Messages 100%" });
    press(KEY_DOWN);
    see("session", { "Session", "Link up 0:", "Links lost 0", "Received " });
    press(KEY_DOWN);
    see("radio", { "Radio", "Mode", "Fast", "Sens.", "both" });
    press(KEY_DOWN);
    see("data", { "Data", "0 B/s", "a1", "a2" });
    press(KEY_DOWN);
    see("about", { "About", "v2.0" });
    press(KEY_DOWN);
    see("about2", { "About" }); // the last one
    feeds.clear();

    press(KEY_RIGHT);
    see("common", { "Common", "Bind Phrase", "Mode", "RF Band", "strong" });
    press(KEY_CENTER);
    see("phrase", { "Bind Phrase" });
    for (int i = 0; i < 6; i++) press(KEY_CENTER);
    press(KEY_RIGHT);
    see("tx", { "Tx", "Power", "Diversity" });
    press(KEY_DOWN, 4000); // held, it goes on
    see("tx_end", { "Downlink" });

    // a setting of the receiver, changed and stored there
    press(KEY_RIGHT);
    see("rx", { "Rx", "Power", "Ser Baudrate" });
    for (int i = 0; i < 7; i++) press(KEY_DOWN);
    press(KEY_CENTER);
    see("edit", { "Mav Coalesce", "auto" });
    press(KEY_LEFT);
    press(KEY_LEFT); // there is no further one
    see("edited", { "Mav Coalesce", "off" });
    press(KEY_CENTER);
    press(KEY_CENTER); // and once more, to leave another in the middle of it
    press(KEY_RIGHT);
    press(KEY_LEFT);
    press(KEY_CENTER);

    press(KEY_RIGHT);
    see("actions", { "Actions" });
    press(KEY_RIGHT); // there is nothing beyond
    get(0, "keys", 1 << KEY_CENTER);
    run_ms(150);
    shot("store");
    get(0, "keys", 0);
    check_ms(run_until_true(5000, [] { return !all_up(); }), 5000, "stored, they start again");
    check_ms(run_until_true(15000, all_up), 15000, "connected again");
    run_ms(1000);
    type(0, "+++", 1500);
    std::string s = type(0, "pl rx;", 2000);
    size_t from = s.find("Rx Mav Coalesce");
    if (getenv("SHOW")) printf("%s", s.c_str());
    check(from != std::string::npos && has(s.substr(from, 26), "off"), "the receiver has the new setting");
    run_ms(1000);

    // it comes off for a while
    run_ms(3000);
    get(0, "screen_gone", 1);
    run_ms(3000);
    check(all_up(), "without it the link goes on");
    get(0, "screen_gone", 0);
    run_ms(600);
    check(get(0, "screen_on"), "back, it is set up again");
    see("link_again", { "Link", "Margin " });

    set_path(200);
    run_ms(5000);
    see("link_lost", { "No link" });
    set_path(75);
    run_until_true(20000, all_up);
    press(KEY_DOWN);
    press(KEY_DOWN);
    see("session2", { "Links lost 1" });
    get(0, "start_bind", 0);
    run_ms(500);
    shot("bind");

    // never bound: Privacy would end the link
    for (int n = 0; n < 2; n++) { power_off(n); W.node[n].host.nvs_len = 0; power_on(n); }
    check_ms(run_until_true(15000, all_up), 15000, "linked by the phrase alone");
    run_ms(2000);
    press(KEY_RIGHT);
    for (int i = 0; i < 4; i++) press(KEY_DOWN);
    see("privacy", { "Privacy" });
    press(KEY_CENTER);
    press(KEY_RIGHT);
    shot("bind_first");
    check(!shows("Privacy"), "it says to bind first");
    run_ms(6000);
    see("privacy_off", { "Privacy" });
    press(KEY_CENTER);
    run_ms(1000);
    type(0, "+++", 1500);
    check(has(type(0, "p privacy;", 1000), "Privacy = off [0]"), "and Privacy is still off");
}


//-- Whoever uses them: any setting, binds, power switches, places, one after the other and at odd moments. Whatever was
//   done, the radios find each other afterwards and the data is whole

static bool user_stale[SIM_NODES]; // was not there when the settings changed: needs a bind
static bool user_cli;
static int64_t user_stored; // the settings are on their way until then
static bool user_storing;
static int user_kind; // of the receivers' data: transparent, mavlink, mavlinkX, mspX
static uint32_t user_baud; // of their serial ports

static int any(int n) { return rnd() % n; }


static void user_says(const std::string& s) { printf("       %7.2f s: %s\n", W.now / 1e9, s.c_str()); }

static bool here(int n) { return W.node[n].on; }

static void user_moves(int n) // it may not hear of the new settings any more
{
    if (W.now >= user_stored) return;
    for (int k = 1; k < W.num; k++) if (!n || k == n || W.path_db[0][k] >= 100) user_stale[k] = true; // or the one behind it
}


static void user_differs(int n) // what the two ends have not in common
{
    printf("       receiver %d: %s, %s;", n, (get(0, "slot", n - 1)) ? "there" : "not there", (get(n, "connected")) ? "connected" : "not connected");
    int a;
    for (int i = 0; (a = get(0, "param", i)) != -1; i++) if (a != get(n, "param", i)) printf(" common setting %d: %d and %d", i, a, get(n, "param", i));
    if (get(0, "phrase") != get(n, "phrase")) printf(" the phrase");
    if (get(0, "sync_word") != get(n, "sync_word")) printf(" what the link runs with");
    printf("\n");
}


static bool user_up(void)
{
    for (int n = 1; n < W.num; n++) if (here(n) && (!get(0, "slot", n - 1) || !get(n, "connected"))) return false;
    return true;
}


static void user_store_done(void)
{
    if (!user_storing) return;
    if (W.now < user_stored) run_ms((user_stored - W.now) / MS + 1);
    if (run_until_true(5000, [] { return get(0, "stored"); }) < 0) check(false, "the settings are stored"); // a change still on its way goes first
    user_storing = false;
}


static bool user_open(void) // the command line
{
    user_store_done();
    if (user_cli && has(ask("customplan"), "customplan>")) return true;
    for (int i = 0; i < 3; i++) {
        run_ms(1100);
        std::string s = type(0, "+++", 1500);
        if (has(s, "OK")) return user_cli = true;
        printf("       +++ gives %d bytes, the port runs at %d, task %d, %d starts\n", (int)s.size(), get(0, "baud"), get(0, "task"), get(0, "starts"));
    }
    check(false, "+++ opens the command line");
    return false;
}


static std::vector<std::pair<std::string, std::string>> user_params(void) // the names and values that can be changed
{
    std::string s = ask("pl", 200), line;
    std::vector<std::pair<std::string, std::string>> p;
    for (char c : s) {
        if (c != '\n') { if (c != '\r') line += c; continue; }
        size_t eq = line.find(" = ");
        if (!line.compare(0, 2, "  ") && eq != std::string::npos && !has(line, "(un")) p.push_back({ line.substr(2, eq - 2), line.substr(eq + 3) });
        line.clear();
    }
    return p;
}


static void user_settings(void)
{
    if (!here(0) || !user_open()) return;
    if (!any(3)) ask("setrx = " + std::to_string(any(W.num - 1)));
    int changes = 1 + any(4);
    for (int i = 0; i < changes; i++) {
        static const char* const not_these[] = { "Bind Phrase", "Ser Baudrate", "Ser Port", "Ser Link Mode", "Downlink", "Rx Test", "Rx Slot" };
        static const char* const often[] = { "Mode", "Privacy", "Relay", "RF Band", "Radio Scheme" };
        auto p = user_params();
        if (p.empty()) return;
        std::string name = (any(2)) ? p[any(p.size())].first : often[any(5)];
        bool leave = false;
        for (auto s : not_these) if (has(name, s)) leave = true;
        if (leave) continue;
        std::string s = ask("p " + name, 100), line;
        std::vector<std::string> options;
        for (char c : s) {
            if (c != '\n') { if (c != '\r') line += c; continue; }
            size_t eq = line.find(" = ");
            if (!line.compare(0, 2, "  ") && eq != std::string::npos && eq > 2 && isdigit(line[2])) options.push_back(line.substr(eq + 3));
            line.clear();
        }
        if (options.size() < 2) continue;
        std::string value = options[any(options.size())];
        if (name == "Rx Count" && value[0] - '0' < W.num - 1) continue;
        if (value == "custom") ask((get(0, "band")) ? "customplan = 868300/2000/0/10" : "customplan = 2440000/20000/0/10");
        if (name == "RF Band" || name == "RF Band 2") for (int n = 1; n < W.num; n++) if (!has(board_of[n], "-lr")) value = "2.4 GHz";
        for (int n = 1; n < W.num; n++) if (!get(0, "setup_of", n - 1)) user_stale[n] = true; // the ground radio does not know yet what it can do
        s = ask("p " + name + " = " + value, 100);
        user_says(name + " = " + value + ((has(s, "err")) ? ": refused" : ""));
        if (!any(3)) run_ms(any(400));
    }
    if (!any(10)) {
        std::string phrase = "user" + std::to_string(10 + any(90));
        user_says("Bind Phrase = " + phrase);
        ask("p Bind Phrase = " + phrase);
    }
    if (!any(6)) { user_says("reload"); ask("reload"); return; }
    if (!any(8)) { user_says("not stored"); return; }
    for (int n = 1; n < W.num; n++) if (!here(n) || !get(0, "slot", n - 1) || !get(n, "connected") || get(n, "lq") < 40) user_stale[n] = true;
    user_says("pstore");
    user_storing = true;
    ask("pstore");
    user_stored = W.now + 2000 * MS + 30 * get(0, "cycle_ms") * MS;
    user_cli = false;
}


static void user_near(int n) { path(0, n, 60 + any(40)); }

static void user_bind(int n)
{
    if (!here(0)) power_on(0);
    if (!here(n)) power_on(n);
    if (!any(2)) run_ms(any(2000));
    path(0, n, 45 + any(25)); // on the same table: a bind has one channel, and somebody else's radio may be on it
    user_says("bind receiver " + std::to_string(n));
    user_cli = false;
    bool first = any(2);
    run_ms(1500); // a radio needs about a second to start
    user_storing = false;
    if (!get(n, "can_mode", get(0, "mode"))) { // the others keep theirs in a bind
        user_says("it cannot run this mode: Fast first");
        for (int k = 1; k < W.num; k++) user_stale[k] = true;
        set(0, { { "Mode", "Fast" } });
    }
    get((first) ? 0 : n, "start_bind", n - 1);
    run_ms(any(3000));
    get((first) ? n : 0, "start_bind", n - 1);
    run_ms(200);
    auto both = [&] { return get(0, "bind") && get(n, "bind"); };
    for (int i = 0; i < 5 && !both(); i++) { // one that was about to start over with new settings: its LED tells
        for (int k : { 0, n }) if (!get(k, "bind")) get(k, "start_bind", n - 1);
        if (run_until_true(1000, both) >= 0) break;
    }
    int ms = run_until_true(90000, [&] { return !get(0, "bind") && !get(n, "bind"); });
    if (ms < 0) { printf("       the ground radio %s, the receiver %s\n", (get(0, "bind")) ? "binds" : "does not", (get(n, "bind")) ? "binds" : "does not"); check(false, "it binds"); }
    user_stale[n] = false;
}


static void user_data(bool down) // both ways, or up only
{
    static const std::vector<uint8_t> up_msp = from_ground(true, 60000), up_mav = from_ground(false, 60000);
    static std::vector<uint8_t> own[SIM_NODES];
    int cycle_ms = get(0, "cycle_ms");
    int rate = std::max(2, std::min(60, 4000 / cycle_ms));
    if (user_kind) rate = std::max(10, 3 * rate);
    tFeed gcs = { 0, 0, 115200, (uint32_t)rate, 10 };
    if (user_kind) gcs.own = (user_kind == 3) ? up_msp : up_mav;
    std::vector<tFeed> fc;
    for (int n = 1; n < W.num; n++) {
        fc.push_back({ n, (uint8_t)(n % 4), user_baud, (uint32_t)rate, 10 });
        if (!user_kind) continue;
        if (own[n].empty()) own[n] = telemetry((user_kind == 3) ? 3 : 0, 60000);
        fc.back().own = own[n];
    }
    feeds = { &gcs };
    if (down) for (auto& f : fc) feeds.push_back(&f);
    std::vector<tTake> takes;
    std::vector<tTakeMessages> messages;
    for (int n = 1; n < W.num; n++) for (int k = 0; k <= down; k++) {
        if (user_kind) messages.push_back((k) ? tTakeMessages(0, &fc[n - 1]) : tTakeMessages(n, &gcs));
        else takes.push_back((k) ? tTake(0, &fc[n - 1]) : tTake(n, &gcs));
    }
    run_ms(4000 + 10 * cycle_ms);
    for (auto f : feeds) if (user_kind) f->LastWhole(); else f->bytes_per_s = 0;
    run_ms(3000 + 30 * cycle_ms);
    feeds.clear();
    char s[120];
    for (int i = 0; i < (W.num - 1) * (1 + down); i++) {
        snprintf(s, sizeof(s), "receiver %d %s, all of it", (down) ? i / 2 + 1 : i + 1, (down && (i & 1)) ? "to ground" : "from ground");
        if (user_kind) {
            messages[i].Do();
            if (messages[i].got < messages[i].sent) messages[i].Most(s, 100);
        } else {
            takes[i].Do();
            if (takes[i].got != takes[i].from->sent.size() - takes[i].first || takes[i].spoiled) takes[i].Whole(s);
        }
    }
}


static bool user_choose(const char* text) // one setting, stored
{
    if (!user_open()) return false;
    user_says(text);
    ask(std::string("p ") + text);
    ask("pstore");
    user_cli = false;
    run_ms(2000 + 30 * get(0, "cycle_ms"));
    return true;
}


static void user_look(void);

static void user_one_way(void) // the ground radio does not listen for a while
{
    user_look();
    if (failures) return;
    for (int n = 1; n < W.num; n++) user_near(n);
    set_loss(0);
    run_ms(5000);
    if (!user_choose("Tx Downlink = off")) return;
    int ms = run_until_true(40000 + 60 * get(0, "cycle_ms"), [] { for (int n = 1; n < W.num; n++) if (!get(n, "connected")) return false; return true; });
    if (ms < 0) { for (int n = 1; n < W.num; n++) user_differs(n); check(false, "one way: they hear the ground radio"); return; }
    run_ms(3000);
    user_data(false);
    user_choose("Tx Downlink = on");
}


static void user_look(void)
{
    set_loss_of_two(0.05 * any(3));
    W.jammer.clear();
    for (int n = 0; n < W.num; n++) if (!here(n)) power_on(n);
    if (user_cli) { ask("exit"); user_cli = false; }
    run_ms(1500);
    user_store_done();
    if (!get(0, "net")) for (int n = 1; n < W.num; n++) user_near(n);
    for (int k = 0; k < 2; k++) for (int n = 1; n < W.num; n++) if (user_stale[n]) user_bind(n); // one may change the mode for those before it
    int cycle_ms = get(0, "cycle_ms");
    int ms = run_until_true(20000 + 60 * cycle_ms, user_up);
    cycle_ms = get(0, "cycle_ms");
    char s[120];
    if (ms < 0) {
        for (int n = 1; n < W.num; n++) user_differs(n);
        check(false, "all of them are there");
        return;
    }
    snprintf(s, sizeof(s), "all there after %d ms, mode %d, %d ms", ms, get(0, "mode"), cycle_ms);
    user_says(s);

    run_ms(1000);
    user_data(true);
}


template <int SEED> static void s_user(void)
{
    static const char* const commands[] = { "v", "stats", "log", "log rx", "history", "rxlist", "timing", "listfreqs", "pl", "scan" };
    world_init(SIM_NODES - 1, 1000 + SEED);
    W.num = 2 + ((any(3)) ? any(SIM_NODES - 1) : 1);
    static const struct { const char *board, *radios; } boards[] = { { "", "2 SX1280" }, { "-lr", "2 LR1121" }, { "-1", "SX1280" }, { "-lr1", "LR1121" } };
    std::string radios;
    for (int n = 0; n < W.num; n++) { int b = any(4); board_of[n] = boards[b].board; radios += std::string((n) ? ", " : " ") + boards[b].radios; }
    static const char* const kinds[] = { "transp.", "mavlink", "mavlinkX", "mspX" };
    static const char* const bauds[] = { "57600", "115200", "230400", "460800" };
    user_kind = any((W.num > 2) ? 3 : 4);
    int baud = any(4);
    user_baud = atoi(bauds[baud]);
    printf("       %s at %s, radios:%s\n", kinds[user_kind], bauds[baud], radios.c_str());
    char count[2] = { (char)('0' + W.num - 1), 0 };
    const tSettings rx_settings = { { "Rx Ser Link Mode", kinds[user_kind] }, { "Rx Ser Baudrate", bauds[baud] } };
    const char* relay = (any(2)) ? "auto" : "off";
    const char* seed = getenv("SIM_SEED");
    if (((seed) ? atoi(seed) : SEED) % 4 == 3) flash_all(count, { { "Mode", "Fast" }, { "Relay", relay } }, rx_settings);
    else bind_all({ { "Bind Phrase", "simula" }, { "RF Band", "2.4" }, { "Rx Count", count }, { "Mode", "Fast" }, { "Relay", relay } }, rx_settings);

    for (int i = 0; i < 30 && !failures; i++) {
        int n = 1 + any(W.num - 1);
        switch (any(14)) {
        case 0: case 1: case 2: user_settings(); break;
        case 3: user_bind(n); break;
        case 4: { // a power switch
            int who = any(W.num);
            user_says("radio " + std::to_string(who) + ((here(who)) ? " off" : " on"));
            if (!who) { user_cli = false; user_storing = false; }
            user_moves(who);
            if (here(who)) power_off(who); else power_on(who);
            run_ms(20);
            break; }
        case 5: { // behind another one, or away
            bool near = false;
            for (int m = 1; m < W.num; m++) if (m != n && here(m) && W.path_db[0][m] < 100) near = true;
            bool hide = near && here(0) && get(0, "net");
            user_says("receiver " + std::to_string(n) + ((hide) ? " hidden" : " near"));
            user_moves(n);
            path(0, n, (hide) ? 200 : 70);
            break; }
        case 6: // nobody hears the ground radio for a while
            user_says("away");
            user_moves(0);
            for (int m = 1; m < W.num; m++) path(0, m, 200);
            run_ms(any(6000));
            for (int m = 1; m < W.num; m++) user_near(m);
            break;
        case 7: set_loss_of_two(0.1 * any(4)); user_says("frames get lost"); break;
        case 8: {
            if (!here(0) || !user_open()) break;
            const char* c = commands[any(10)];
            user_says(c);
            type(0, (std::string(c) + "\r").c_str(), 500 + any(3000));
            put(0, "\r"); // ends what goes on and on
            run_ms(200);
            break; }
        case 9: run_ms(any(5000)); break;
        case 10: { // somebody else's radio, from that moment until the next look
            int mhz = 2400 + any(70);
            user_says("disturbed");
            W.jammer.push_back({ any(W.num + 1) - 1, (double)mhz, (double)mhz + 5 + any(18), (float)(-90 + any(30)), (20 + any(50)) * MS, (2 + any(8)) * MS });
            break; }
        case 11: n = any(W.num); if (here(n)) { user_says("a radio chip restarts"); get(n, "radio_restarts", any(2)); } break;
        case 12: n = any(W.num); if (here(n)) { user_says("one stands still"); get(n, "stands_still", 20 + any(1500)); run_ms(20); } break;
        case 13: if (!any(3)) user_one_way(); break;
        }
        if (any(2)) run_ms(any(1500)); else if (any(2)) user_look();
    }
    if (!failures) user_look();
}


static const struct { const char* name; void (*run)(void); } scenarios[] = {
    { "defaults", s_defaults }, { "bind", s_bind }, { "power0", s_power<0> }, { "power1", s_power<1> }, { "power2", s_power<2> }, { "power3", s_power<3> }, { "power4", s_power<4> }, { "bind_bad", s_bind_bad }, { "bind_eu1", s_bind_eu<1> }, { "bind_eu2", s_bind_eu<2> }, { "bind_eu3", s_bind_eu<3> }, { "bind_eu4", s_bind_eu<4> }, { "bind_given_up", s_bind_given_up },
    { "turbo_plus", s_mode<0> }, { "turbo", s_mode<1> }, { "fast", s_mode<3> }, { "medium", s_mode<5> }, { "long", s_mode<6> }, { "long_7x", s_mode<7> },
    { "lr1121", s_lr1121<0> }, { "lr1121_bonded", s_lr1121<1> }, { "dual_band", s_dual_band }, { "dual_band_single", s_dual_band_single }, { "back_soon", s_back_soon<0> }, { "back_soon_bonded", s_back_soon<1> }, { "back_told", s_back_told }, { "loss", s_loss }, { "range", s_range }, { "old_data", s_old_data }, { "restart", s_restart }, { "restart2", s_restart2 }, { "radio_hangs", s_radio_hangs<0, 0> }, { "radio_restarts", s_radio_hangs<1, 0> }, { "one_reset_hangs", s_radio_hangs<0, 1> }, { "one_reset_restarts", s_radio_hangs<1, 1> }, { "lr1121_hangs", s_radio_hangs<0, 2> }, { "lr1121_restarts", s_radio_hangs<1, 2> }, { "one_direction1", s_one_direction<1> }, { "one_direction2", s_one_direction<2> }, { "stands_still", s_stands_still }, { "stands_still_keyed1", s_stands_still_keyed<1, 0> }, { "stands_still_keyed3", s_stands_still_keyed<3, 0> }, { "stands_still_relay", s_stands_still_keyed<2, 1> }, { "sends_late", s_sends_late<0> }, { "sends_late_lr1121", s_sends_late<1> }, { "clocks", s_clocks }, { "serial", s_serial }, { "slow_port0", s_slow_port<0> }, { "slow_port1", s_slow_port<1> }, { "slow_port_of2", s_slow_port_of2 }, { "fast_port4", s_fast_port<460800> }, { "fast_port9", s_fast_port<921600> }, { "compressed", s_compressed<0> }, { "compressed_bonded", s_compressed<1> }, { "compressed_of2", s_compressed_of<2> }, { "compressed_of4", s_compressed_of<4> },
    { "rounded0", s_rounded<0> }, { "rounded1", s_rounded<1> }, { "loopback0", s_loopback<0, 1> }, { "loopback1", s_loopback<1, 1> }, { "loopback2", s_loopback<2, 1> }, { "loopback3", s_loopback<3, 1> }, { "loopback_of2_0", s_loopback<0, 2> }, { "loopback_of2_1", s_loopback<1, 2> }, { "messages1", s_messages<1> }, { "messages2", s_messages<2> }, { "messages3", s_messages<3> }, { "messages_of2_1", s_messages_of2<1> }, { "messages_of2_2", s_messages_of2<2> },
    { "privacy1", s_privacy<1> }, { "privacy2", s_privacy<2> }, { "privacy3", s_privacy<3> }, { "privacy4", s_privacy<4> },
    { "auto", s_auto<AUTO_2P4> }, { "auto_band2", s_auto<AUTO_BAND_2> }, { "auto_dual_band", s_auto<AUTO_DUAL_BAND> }, { "auto_fade", s_auto_fade<0> }, { "auto_fade_keyed", s_auto_fade<1> }, { "auto_lanes0", s_auto_lanes<0> }, { "auto_lanes10", s_auto_lanes<10> }, { "auto_rough", s_auto_rough<0> }, { "auto_rough_lanes", s_auto_rough<1> }, { "auto_return", s_auto_return<0> }, { "auto_return_eu", s_auto_return<1> }, { "auto_back", s_auto_back }, { "auto_steps2", s_auto_steps<2> }, { "auto_steps10", s_auto_steps<10> }, { "bonded_turbo", s_bonded_turbo }, { "bonded_turbo_plus", s_bonded_turbo_plus }, { "wifi", s_wifi }, { "elrs", s_elrs }, { "crowd", s_crowd }, { "disturbed", s_disturbed<0, 0> }, { "disturbed2", s_disturbed2 }, { "disturbed_rx", s_disturbed<0, 1> }, { "disturbed_bonded", s_disturbed<1, 1> }, { "disturbed_redundant", s_disturbed<2, 0> }, { "europe", s_europe }, { "custom", s_custom }, { "custom_band", s_custom_band }, { "lane_beside", s_lane_beside<0> }, { "lane_beside_keyed", s_lane_beside<1> }, { "no_key", s_no_key }, { "settings", s_settings }, { "settings_slow", s_settings_slow }, { "settings_far1", s_settings_far<0> }, { "settings_far2", s_settings_far<1> }, { "settings_far3", s_settings_far<2> }, { "settings_gap1", s_settings_gap<1, 0> }, { "settings_gap2", s_settings_gap<0, 0> }, { "settings_gap3", s_settings_gap<1, 1> }, { "settings_gap4", s_settings_gap<0, 1> }, { "settings_silent", s_settings_silent }, { "settings_relay", s_settings_relay }, { "settings_count", s_settings_count }, { "settings_unanswered", s_settings_unanswered }, { "settings_then_bind", s_settings_then_bind }, { "settings_then_bind_fewer", s_settings_then_bind_fewer }, { "settings_then_line", s_settings_then_line }, { "settings_dead", s_settings_dead<0> }, { "settings_busy", s_settings_dead<1> }, { "change_region", s_change_region }, { "scan", s_scan }, { "history", s_history }, { "update", s_update }, { "update_bad", s_update_bad }, { "update_pair", s_update_pair },
    { "user1", s_user<1> }, { "user2", s_user<2> }, { "user3", s_user<3> }, { "user4", s_user<4> }, { "user5", s_user<5> }, { "user6", s_user<6> }, { "user7", s_user<7> }, { "user8", s_user<8> },
    { "net_bind", s_net_bind }, { "net_messages1", s_net_messages<1> }, { "net_messages2", s_net_messages<2> }, { "receivers2", s_receivers<2> }, { "receivers3", s_receivers<3> }, { "receivers4", s_receivers<4> }, { "receivers_set", s_receivers_set }, { "receivers_mixed", s_receivers_mixed }, { "never_bound", s_never_bound }, { "receivers_fewer1", s_receivers_fewer<1> }, { "receivers_fewer2", s_receivers_fewer<2> }, { "net_two_ways", s_net_two_ways }, { "net_two", s_net_two }, { "net_moves", s_net_moves }, { "net_late", s_net_late }, { "net_starts_hidden", s_net_starts_hidden<0> }, { "net_starts_lbt", s_net_starts_hidden<1> }, { "net_cut", s_net_cut }, { "net_eu", s_net_eu }, { "net_silent", s_net_silent }, { "net_radios", s_net_radios<0> }, { "net_redundant", s_net_radios<1> }, { "net_area_off", s_net_area<0> }, { "net_area", s_net_area<1> }, { "net", s_net<0> }, { "net_keyed", s_net<1> },
    { "display", s_display }, { "commands", s_commands }, { "receivers_far", s_receivers_far }, { "silent", s_silent }, { "silent_back", s_silent_back }, { "recorded", s_recorded }, { "replays1", s_replays<11> }, { "replays2", s_replays<17> }, { "replays3", s_replays<4> }, { "forged", s_forged }, { "old_keys", s_old_keys }, { "old_one_way", s_old_one_way }, { "old_session", s_old_session }, { "short_commands", s_short_commands }, { "held_back", s_held_back }, { "stranger", s_stranger }, { "back1", s_back<1> }, { "back2", s_back<2> }, { "bonded", s_bonded }, { "redundant", s_redundant },
};


static void crashed(int sig)
{
    void* at[40];
    printf("  FAILED: signal %d\n", sig);
    fflush(stdout);
    backtrace_symbols_fd(at, backtrace(at, 40), 1);
    _exit(3);
}


// also on boards with one radio; the others can be run so by hand
static const char* const with_one_radio[] = {
    "turbo_plus", "fast", "medium", "long_7x", "lr1121", "bind_bad", "bind_eu1", "bind_given_up", "loss", "range",
    "old_data", "restart", "radio_restarts", "one_direction1", "stands_still", "stands_still_keyed1", "sends_late",
    "sends_late_lr1121", "clocks", "serial", "slow_port_of2", "compressed", "compressed_of4", "rounded1", "loopback1",
    "loopback_of2_1", "messages1", "messages_of2_1", "privacy1", "privacy4", "auto_band2", "auto_fade", "auto_rough",
    "auto_return", "wifi", "elrs", "crowd", "disturbed", "europe", "custom", "custom_band", "no_key", "settings",
    "settings_count", "never_bound", "settings_far3", "settings_gap1", "settings_silent", "settings_then_bind", "settings_then_line", "settings_busy",
    "change_region", "scan", "history", "update", "update_bad", "update_pair", "receivers2", "receivers4",
    "receivers_set", "receivers_far", "net_bind", "net_messages1", "net_two_ways", "net_moves", "net_starts_hidden",
    "net_starts_lbt", "net_silent", "net_area", "net_keyed", "commands", "silent_back", "recorded", "replays2",
    "forged", "old_keys", "short_commands", "held_back", "stranger", "back1",
};


int main(int argc, char** argv)
{
    static char stack[65536]; // the radios' own may be what is broken
    stack_t alt = {};
    alt.ss_sp = stack;
    alt.ss_size = sizeof(stack);
    sigaltstack(&alt, nullptr);
    struct sigaction act = {};
    act.sa_handler = crashed;
    act.sa_flags = SA_ONSTACK;
    for (int sig : { SIGSEGV, SIGFPE, SIGBUS, SIGABRT }) sigaction(sig, &act, nullptr);

    if (argc < 3) {
        for (auto& s : scenarios) printf("%s\n", s.name);
        for (auto name : with_one_radio) printf("%s@1\n", name);
        return 0;
    }
    lib_dir = argv[1];
    std::string wanted = argv[2];
    one_radio = (wanted.size() > 2 && wanted.compare(wanted.size() - 2, 2, "@1") == 0);
    if (one_radio) wanted.resize(wanted.size() - 2);
    for (auto& s : scenarios) {
        if (s.name != wanted) continue;
        s.run();
        for (int n = 0; n < W.num; n++) if (W.node[n].on && get(n, "stream_asked")) printf("       radio %d: the compressed stream broke %d times\n", n, get(n, "stream_asked"));
        printf("%s: %s, %.0f s simulated, %d frames sent, %d spoiled\n", argv[2], (failures) ? "FAILED" : "ok", W.now / 1e9, W.sent, W.spoiled);
        fflush(stdout);
        _exit(failures != 0); // the radios' own objects are not taken apart
    }
    printf("no scenario %s\n", argv[2]);
    return 1;
}
