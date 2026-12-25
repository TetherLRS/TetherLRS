//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test for common/stream_round.h: which bytes of telemetry change, by how much, and that every other one stays
//   see run_tests.sh
//*******************************************************

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <string>
#include "stream_round.h"
#include "telemetry.h"


static int failures = 0;

static void check(bool ok, const char* what)
{
    printf("  %s %s\n", (ok) ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static uint32_t rnd(uint32_t n) { return telemetry_rnd(n); }


static tBytes rounded(const tBytes& in, bool on = true)
{
    tStreamRound r;
    r.Init();
    tBytes out;
    uint8_t buf[4];
    for (uint8_t c : in) { uint8_t n = r.Put(c, on, buf); out.insert(out.end(), buf, buf + n); }
    return out;
}

static tBytes floats(std::initializer_list<float> list, int before)
{
    tBytes p(before, 0x5A);
    for (float f : list) { uint8_t b[4]; memcpy(b, &f, 4); p.insert(p.end(), b, b + 4); }
    return p;
}

static float float_at(const tBytes& s, size_t at) { float f; memcpy(&f, &s[at], 4); return f; }

static tBytes attitude(float roll) { tBytes s; mavlink_frame(s, true, 1, 1, 30, floats({ roll, 0.1f, -3.1f, 0.01f, 1e-9f, 2.0f }, 4), 39); return s; }

static tBytes operator+(const tBytes& a, const tBytes& b) { tBytes s = a; s.insert(s.end(), b.begin(), b.end()); return s; }

static bool crc_right(const tBytes& m, uint8_t extra)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 1; i + 2 < m.size(); i++) crc = crc16(crc, m[i]);
    crc = crc16(crc, extra);
    return m[m.size() - 2] == (uint8_t)crc && m[m.size() - 1] == crc >> 8;
}


// the table beside the MAVLink library: each message's floats, all but those that say where the vehicle is
static bool table_right(void)
{
    const std::map<std::string, int> sizes = { { "uint64_t", 8 }, { "int64_t", 8 }, { "uint32_t", 4 }, { "int32_t", 4 }, { "float", 4 },
        { "uint16_t", 2 }, { "int16_t", 2 }, { "uint8_t", 1 }, { "int8_t", 1 }, { "char", 1 } };
    const std::regex field("^    (\\w+) (\\w+)(\\[(\\d+)\\])?;"), id_line("_ID_\\w+ +(\\d+)"), extra_line("_CRCEXTRA +(\\d+)");
    const std::regex stays("[xyz]|temperature|.*pressure.*|(.*_)?alt(itude)?");
    size_t found = 0;
    bool ok = true;
    for (const char* dialect : { "common", "ardupilotmega" }) {
        for (auto& e : std::filesystem::directory_iterator(std::string("../src/common/mavlink/out/") + dialect)) {
            std::ifstream f(e.path());
            uint64_t words = 0;
            int at = 0, id = -1, extra = -1;
            std::smatch m;
            for (std::string line; extra < 0 && std::getline(f, line); ) {
                if (std::regex_search(line, m, field) && sizes.count(m[1])) {
                    for (int n = (m[4].matched) ? std::stoi(m[4]) : 1; n--; at += sizes.at(m[1])) {
                        if (m[1] == "float" && !(at % 4) && !std::regex_match(m[2].str(), stays)) words |= 1ULL << (at / 4);
                    }
                }
                if (std::regex_search(line, m, id_line)) id = std::stoi(m[1]);
                if (std::regex_search(line, m, extra_line)) extra = std::stoi(m[1]);
            }
            for (auto& r : stream_round_msgs) {
                if (r.id != id) continue;
                found++;
                if (r.extra == extra && r.words == words) continue;
                printf("       message %d: %d %llx, should be %d %llx\n", id, r.extra, (unsigned long long)r.words, extra, (unsigned long long)words);
                ok = false;
            }
        }
    }
    return ok && found == sizeof(stream_round_msgs) / sizeof(stream_round_msgs[0]);
}


int main()
{
    check(table_right(), "the table has the floats of its messages, but not where the vehicle is");

    const tBytes first = attitude(1.0f); // behind one that is right the others are trusted
    const size_t n = first.size();

    bool ok = true;
    float worst = 0;
    for (int i = 0; i < 200000; i++) {
        float v = std::ldexp((float)rnd(1 << 24) / (1 << 24) + 1.0f, (int)rnd(200) - 100) * ((rnd(2)) ? 1 : -1);
        tBytes m = attitude(v), out = rounded(first + m);
        out.erase(out.begin(), out.begin() + n);
        ok = ok && out.size() == m.size() && crc_right(out, 39) && !memcmp(out.data(), m.data(), 14);
        if (!ok) break;
        worst = std::fmax(worst, std::fabs(float_at(out, 14) - v) / std::fabs(v));
        ok = !(out[14]) && !(out[15] & 0x07);
        if (i > 20000 && i % 16) i += 15;
    }
    check(ok && worst < 0.000125f && worst > 0.0001f, "a float keeps 12 bits, and the checksum fits");

    const uint32_t bits[] = { 0x7FC00001, 0x7F800000, 0xFF800000, 0xFFFFFFFF, 0, 0x80000000, 0x00000001, 0x7F7FFFFF };
    ok = true;
    for (uint32_t b : bits) {
        float v;
        memcpy(&v, &b, 4);
        tBytes m = attitude(v), out = rounded(first + m);
        float r = float_at(out, n + 14);
        if (std::isnan(v) || std::isinf(v) || v == 0) ok = ok && !memcmp(&out[n + 14], &b, 4);
        else ok = ok && !std::isnan(r) && !std::isinf(r);
        ok = ok && crc_right(tBytes(out.begin() + n, out.end()), 39);
    }
    check(ok, "0, infinity and NaN stay what they are");

    tBytes hud;
    mavlink_frame(hud, true, 2, 1, 74, floats({ 17.123456f, 16.654321f, 123.456789f, 1.2345678f }, 0) + tBytes{ 1, 0, 50, 0 }, 20);
    tBytes out = rounded(first + hud);
    check(crc_right(tBytes(out.begin() + n, out.end()), 20) && !memcmp(&out[n + 18], &hud[18], 4) && memcmp(&out[n + 10], &hud[10], 4) &&
          memcmp(&out[n + 22], &hud[22], 4), "VFR_HUD: the speeds are rounded, the altitude is not");

    tBytes v1;
    mavlink_frame(v1, false, 2, 1, 30, floats({ 1.2345678f, 0.1f, -3.1f, 0.01f, 1e-9f, 2.0f }, 4), 39);
    out = rounded(first + v1);
    check(crc_right(tBytes(out.begin() + n, out.end()), 39) && memcmp(&out[n], &v1[0], v1.size()), "MAVLink 1 as well");

    // a message shorter than it could be: its last float has its end, or is cut in between
    ok = true;
    for (int cut = 0; cut < 24; cut++) {
        tBytes p = floats({ 1.2345678f, 0.1f, -3.1f, 0.01f, 0.123456f, 2.3456f }, 4), m;
        for (int i = 0; i < cut; i++) p[p.size() - 1 - i] = 0;
        mavlink_frame(m, true, 2, 1, 30, p, 39);
        out = rounded(first + m);
        ok = ok && out.size() == n + m.size() && crc_right(tBytes(out.begin() + n, out.end()), 39);
        size_t left = (m.size() - 12) % 4;
        if (left) ok = ok && !memcmp(&out[n + m.size() - 2 - left], &m[m.size() - 2 - left], left);
    }
    check(ok, "messages without the zeros at their end");

    tBytes s = attitude(1.2345678f);
    for (size_t i : { s.size() - 2, s.size() - 1, (size_t)20 }) {
        tBytes bad = s;
        bad[i] ^= 0x10;
        out = rounded(first + bad + s);
        ok = ok && out.size() == n + 2 * s.size() && !crc_right(tBytes(out.begin() + n, out.begin() + n + s.size()), 39);
        ok = ok && !memcmp(&out[n + s.size()], s.data(), s.size()); // none is touched behind it
    }
    check(ok, "a wrong checksum stays wrong");

    tBytes sig = s;
    sig[2] = 1;
    uint16_t crc = 0xFFFF;
    for (size_t i = 1; i + 2 < sig.size(); i++) crc = crc16(crc, sig[i]);
    crc = crc16(crc, 39);
    sig[sig.size() - 2] = crc;
    sig[sig.size() - 1] = crc >> 8;
    for (int i = 0; i < 13; i++) sig.push_back(rnd(256));
    check(rounded(first + sig + sig) == rounded(first) + sig + sig, "a signed message is not touched");
    out = rounded(first + sig + s);
    check(out.size() == n + sig.size() + s.size() && memcmp(&out[n + sig.size()], s.data(), s.size()), "the one behind it is rounded again");
    out = rounded(first + tBytes{ 'x' } + s);
    check(rounded(s) == s && !memcmp(&out[n + 1], s.data(), s.size()), "nor the first one, nor any behind bytes that are no message");
    check(rounded(first + s + s, false) == first + s + s, "nor when it is off");

    // whole streams: as many bytes, all messages but those as they were, all checksums right
    for (int kind = 0; kind < 5; kind++) {
        tBytes in = telemetry(kind, 300000);
        out = rounded(in);
        std::vector<tBytes> a = messages(in), b = messages(out);
        ok = out.size() == in.size() && a.size() == b.size();
        int changed = 0;
        for (size_t i = 0; ok && i < a.size(); i++) {
            bool v2 = a[i][0] == 0xFD;
            int id = (v2) ? a[i][7] | a[i][8] << 8 : (a[i][0] == 0xFE) ? a[i][5] : -1;
            if (a[i] == b[i]) continue;
            changed++;
            ok = (id == 30 && crc_right(b[i], 39)) || (id == 74 && crc_right(b[i], 20));
        }
        char t[100];
        snprintf(t, sizeof(t), "telemetry %d: %d of %d messages are rounded, no other byte changes", kind, changed, (int)a.size());
        check(ok && (changed > 0) == (kind < 2 || kind == 4), t);
    }

    // what is no telemetry, or begins like some: as long as it was, and nothing waits when a message is over
    ok = true;
    for (int i = 0; i < 300; i++) {
        tBytes in;
        while (in.size() < 3000) {
            tBytes m = telemetry(rnd(2), 1);
            size_t len = (rnd(3)) ? rnd(m.size()) : m.size();
            in.insert(in.end(), m.begin(), m.begin() + len);
            if (rnd(2)) in.push_back(rnd(256));
        }
        in.insert(in.end(), 400, 0);
        ok = ok && rounded(in).size() == in.size();
    }
    check(ok, "broken messages: no byte is lost");

    printf("%s\n", (failures) ? "FAILED" : "passed");
    return (failures) ? 1 : 0;
}
