//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the small conversions both ends and the tool rely on (src/common/common_types.cpp, libs/utils.cpp).
// Run with test/run_tests.sh.
#include <cstdio>
#include <cstring>
#include <string>
#define _Static_assert   static_assert // stdstm32.h is C
#include "../src/common/common_types.cpp"
#include "../src/common/libs/utils.cpp"
#include "../src/modules/stm32ll-lib/src/stdstm32.c"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static std::string version(uint32_t v) { char s[32]; version_to_str(s, v); return s; }

static std::string powers(std::initializer_list<int16_t> list)
{
    struct { char s[POWER_OPTSTR_LEN + 1]; char after; } t;
    t.after = 'x';
    power_optstr_from_power_list(t.s, list.begin(), list.size());
    return (t.after == 'x') ? t.s : "wrote too far";
}

int main()
{
    //-- signals
    bool ok = true;
    for (int r = -128; r <= 127; r++) {
        int8_t back = rssi_i8_from_u7(rssi_u7_from_i8(r));
        if (back != ((r == RSSI_INVALID) ? RSSI_INVALID : (r > -1) ? -1 : (r < -127) ? -127 : r)) ok = false;
    }
    check("rssi: 7 bits and back", ok);
    ok = true;
    for (uint8_t bits = 4; bits <= 7; bits++) {
        for (int lq = 0; lq <= 100; lq++) {
            int back = lq_from_bits(lq_to_bits(lq, bits), bits);
            if (abs(back - lq) > 100 / ((1 << bits) - 1) || (back == 0) != (lq == 0) || (lq == 100 && back != 100)) ok = false;
        }
    }
    check("lq: 4 to 7 bits and back, 0 and 100 stay, no other becomes 0", ok);
    check("rssi for ArduPilot", rssi_i8_to_ap(RSSI_INVALID) == 255 && rssi_i8_to_ap(-120) == 0 && rssi_i8_to_ap(-127) == 0 &&
          rssi_i8_to_ap(-85) == 127 && rssi_i8_to_ap(-51) == 250 && rssi_i8_to_ap(-50) == 254 && rssi_i8_to_ap(-10) == 254);
    check("rssi for RADIO_STATUS", rssi_i8_to_mavradio(RSSI_INVALID, true) == 255 && rssi_i8_to_mavradio(-60, false) == 254 &&
          rssi_i8_to_mavradio(-60, true) == 60 && rssi_i8_to_mavradio(3, true) == 0);
    check("rssi for MSP", msp_rssi_positive(RSSI_INVALID) == 0 && msp_rssi_positive(-60) == 60 && msp_rssi_percent(RSSI_INVALID, -110) == 255 &&
          msp_rssi_percent(-110, -110) == 0 && msp_rssi_percent(-80, -110) == 50 && msp_rssi_percent(-49, -110) == 100);

    //-- checksum, against the definition
    ok = true;
    for (int seed = 0; seed < 256; seed++) {
        uint8_t data[7];
        for (int i = 0; i < 7; i++) data[i] = seed * 31 + i * 77;
        uint8_t crc = seed;
        for (uint8_t b : data) {
            crc ^= b;
            for (int i = 0; i < 8; i++) crc = (crc & 0x80) ? (crc << 1) ^ 0xD5 : crc << 1;
        }
        if (crc8_dvb_s2_update(seed, data, 7) != crc) ok = false;
    }
    check("the checksum of MSP v2", ok && crc8_dvb_s2_update(0, "123456789", 9) == 0xBC);

    //-- power
    ok = true;
    for (int dbm = 0; dbm <= 33; dbm++) {
        double mw = 1;
        for (int i = 0; i < dbm; i++) mw *= 1.258925;
        if (cvt_power(dbm) < 0.75 * mw || cvt_power(dbm) > 1.27 * mw || (dbm && cvt_power(dbm) < cvt_power(dbm - 1))) ok = false;
    }
    check("power in mW", ok && cvt_power(-1) == 0 && cvt_power(20) == 100 && cvt_power(33) == 2000 && cvt_power(100) == 2000);
    check("power options", powers({ 10, 25, 100, 1000 }) == "10 mW,25 mW,100 mW,1000 mW" && powers({ 10, INT16_MAX, 20 }) == "10 mW" && powers({ INT16_MAX }) == "" && powers({}) == "");
    check("power options under 1 mW", powers({ -18, -10, -9, 0, 5 }) == "0.02 mW,0.1 mW,0.13 mW,1 mW,5 mW" && powers({ -30 }) == "0.01 mW");
    check("eight long ones fit", powers({ 2000, 2000, 2000, 2000, 2000, 2000, 2000, 2000 }) == "2000 mW,2000 mW,2000 mW,2000 mW,2000 mW,2000 mW,2000 mW,2000 mW" &&
          powers({ 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000 }).size() <= POWER_OPTSTR_LEN);

    //-- names
    ok = true;
    for (int m = 0; m < MODE_AUTO; m++) { char s[8] = {}; mode_str_to_strbuf(s, m, 7); if (!s[0] || s[0] == '?' || strlen(s) > 6) ok = false; }
    for (int b = 0; b < SETUP_FREQUENCY_BAND_NUM; b++) { char s[8] = {}; frequency_band_str_to_strbuf(s, b, 7); if (!s[0] || s[0] == '?' || strlen(s) > 4) ok = false; }
    check("each mode and band has a name that fits its messages", ok);
    char f[7] = { 'x', 'x', 'x', 'x', 'x', 'x', 'x' };
    mode_str_to_strbuf(f, MODE_MEDIUM, 6);
    check("a field is filled to its end and no further", !memcmp(f, "Mediumx", 7));
    char t[8];
    strstrbufcpy(t, "abcdefgh", 6);
    check("and read without one", !strcmp(t, "abcdef"));

    //-- bind phrase
    ok = true;
    for (uint64_t v = 0; v < 4096000000ull; v += 7654321) {
        char s[8] = {};
        bindphrase_from_u32(s, v);
        if (u32_from_bindphrase(s) != v || except_from_bindphrase(s) >= EXCEPT_NUM) ok = false;
        for (int i = 0; i < 6; i++) if (!is_valid_bindphrase_char(s[i])) ok = false;
    }
    check("bind phrase: a number and back", ok);
    check("bind phrase: the numbers of 1.0", u32_from_bindphrase("aaaaaa") == 0 && u32_from_bindphrase("baaaaa") == 1 && u32_from_bindphrase("abaaaa") == 40 &&
          u32_from_bindphrase("mlrs.0") == 12u + 40u * (11 + 40u * (17 + 40u * (18 + 40u * (39 + 40u * 26)))));
    check("bind phrase: its WiFi channel", except_from_bindphrase("aaaaa0") == 0 && except_from_bindphrase("aaaaa6") == 1 && except_from_bindphrase("aaaaaa") == 0 &&
          except_from_bindphrase("aaaaac") == 2 && except_from_bindphrase("aaaaa.") == 4);
    ok = true;
    char c = 'a';
    for (int i = 0; i < 40; i++) { char n = bindphrase_char_step(c, 1); if (bindphrase_char_step(n, -1) != c) ok = false; c = n; }
    check("bind phrase: 40 steps are a round", ok && c == 'a' && bindphrase_char_step('a', -1) == '.' && bindphrase_char_step('X', 1) == 'a' && bindphrase_char_step('\0', 1) == 'a');
    char p[8] = "aB c.9";
    sanitize_bindphrase(p, "mlrs.0");
    ok = !strcmp(p, "a__c.9");
    memset(p, 0xFF, 8);
    sanitize_bindphrase(p, "mlrs.0");
    check("bind phrase: what cannot be in it, and an empty flash", ok && !strcmp(p, "mlrs.0"));

    //-- version
    check("version as text", version(20000) == "v2.0.0" && version(10001) == "v1.0.1" && version(11210) == "v1.12.10" && version(20051) == "v2.0-RC1" && version(20062) == "v2.0-RC12");
    ok = true;
    for (uint32_t v : { 0u, 10001u, 20000u, 20051u, 93263u }) if (version_from_u16(version_to_u16(v)) != v) ok = false;
    check("version in 16 bits", ok && version_to_u16(20103) == 0x2043);
    check("version from text", version_from_str("v1.4.02-dev") == 10402 && version_from_str("2.0") == 20000 && version_from_str("x") == 0 && version_from_str("v10.12.3.4") == 101203);

    //-- as typed
    uint32_t n;
    check("names as one types them", same_text("Tx Power", "tx_power") && same_text(" a__b ", "AB") && !same_text("ab", "abc") && same_text("", "_ "));
    check("numbers as one types them", text_to_number(&n, " 0123 ") && n == 123 && !text_to_number(&n, "2.4") && !text_to_number(&n, "") && !text_to_number(&n, "1234567890") && !text_to_number(&n, "1 2"));

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
