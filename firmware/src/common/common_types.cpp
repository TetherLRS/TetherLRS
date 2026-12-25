//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Common Types: signals, power, names, the bind phrase and versions, as numbers and as text
//*******************************************************

#include <string.h>
#include "common_types.h"
#include "../modules/stm32ll-lib/src/stdstm32.h"


//-- rssi & snr

uint8_t rssi_u7_from_i8(int8_t rssi_i8) // -1 ... -127
{
    if (rssi_i8 == RSSI_INVALID) return RSSI_U7_INVALID;
    if (rssi_i8 > RSSI_MAX) return RSSI_U7_MAX;
    if (rssi_i8 < RSSI_MIN) return RSSI_U7_MIN;
    return -rssi_i8;
}


int8_t rssi_i8_from_u7(uint8_t rssi_u7) { return (rssi_u7 == RSSI_U7_INVALID) ? (int8_t)RSSI_INVALID : -rssi_u7; }


// 0 ... 100 in fewer bits: 0 and 100 stay what they say, no link and the best, and a poor link does not become none
uint8_t lq_to_bits(uint8_t lq, uint8_t bits)
{
    uint16_t most = (1 << bits) - 1;
    uint8_t v = (lq * most + 50) / 100;
    return (lq && !v) ? 1 : v;
}


uint8_t lq_from_bits(uint8_t v, uint8_t bits)
{
    uint16_t most = (1 << bits) - 1;
    return (v * 100 + most / 2) / most;
}


// where a signal is between two others, 0 ... full
static uint8_t rssi_part(int8_t rssi, int16_t from, int16_t to, uint8_t full)
{
    if (rssi >= to) return full;
    if (rssi <= from) return 0;
    return ((rssi - from) * full + (to - from) / 2) / (to - from);
}


// -120 ... -50 dBm -> 0 ... 254, as ArduPilot has it for CRSF: it scales 0 ... 254 to 0.0 ... 1.0, 255 gets 0.0
uint8_t rssi_i8_to_ap(int8_t rssi_i8)
{
    return (rssi_i8 == RSSI_INVALID) ? UINT8_MAX : rssi_part(rssi_i8, -120, -50, 254);
}


// 0 ... 253 -> 0 .. -253 dBm, 254 = no link connection, 255 = unknown
uint8_t rssi_i8_to_mavradio(int8_t rssi_i8, bool connected)
{
    if (rssi_i8 == RSSI_INVALID) return UINT8_MAX;
    if (!connected) return 254;
    return (rssi_i8 < 0) ? -rssi_i8 : 0;
}


// the autopilots expect it without its sign
uint8_t msp_rssi_positive(int8_t rssi_i8) { return (rssi_i8 == RSSI_INVALID) ? 0 : -rssi_i8; }


uint8_t msp_rssi_percent(int8_t rssi_i8, int16_t receiver_sensitivity_dbm)
{
    return (rssi_i8 == RSSI_INVALID) ? 255 : rssi_part(rssi_i8, receiver_sensitivity_dbm, -50, 100);
}


// CRC-8/DVB-S2, MSP v2's: poly 0xD5, starts with 0; half a byte at a time
uint8_t crc8_dvb_s2_update(uint8_t crc, const void* buf, uint16_t len)
{
    static const uint8_t table[16] = {
        0x00, 0xD5, 0x7F, 0xAA, 0xFE, 0x2B, 0x81, 0x54, 0x29, 0xFC, 0x56, 0x83, 0xD7, 0x02, 0xA8, 0x7D,
    };
    const uint8_t* b = (const uint8_t*)buf;
    while (len--) {
        crc ^= *b++;
        crc = (crc << 4) ^ table[crc >> 4];
        crc = (crc << 4) ^ table[crc >> 4];
    }
    return crc;
}


//-- power

uint16_t cvt_power(int8_t power_dbm) // in mW, as it is usually written
{
    static const uint16_t mw[] = {
        1, 1, 2, 2, 2, 3, 4, 5, 6, 8, // from 0 dBm on
        10, 12, 16, 20, 25, 32, 40, 50, 63, 80,
        100, 125, 158, 200, 250, 316, 400, 500, 630, 800,
        1000, 1250, 1500, 2000,
    };
    if (power_dbm < 0) return 0;
    return mw[(power_dbm < 33) ? power_dbm : 33];
}


// "10 mW,100 mW"; INT16_MAX is none. A power under 1 mW comes as its dBm, shown as "0.02 mW"
void power_optstr_from_power_list(char* const optstr, const int16_t* const power_list, uint8_t num)
{
    char* s = optstr;
    *s = '\0';
    for (uint8_t i = 0; i < num && power_list[i] != INT16_MAX; i++) {
        if (s + POWER_OPTION_LEN > optstr + POWER_OPTSTR_LEN) return;
        if (i) *s++ = ',';
        int16_t mw = power_list[i];
        if (mw <= 0) {
            uint32_t x = 100000; // 1 mW
            for (; mw < 0; mw++) x = (x * 794 + 500) / 1000; // -1 dB each
            uint16_t centi = (x + 500) / 1000;
            if (!centi) centi = 1;
            if (centi < 100) {
                strcpy(s, "0.0");
                s[2] += centi / 10;
                s += 3;
                if (centi % 10) *s++ = '0' + centi % 10;
            } else {
                *s++ = '1';
            }
        } else {
            utoBCDstr(mw, s);
            s += strlen(s);
        }
        strcpy(s, " mW");
        s += 3;
    }
}


void power_optstr_from_rfpower_list(char* const optstr, const rfpower_t* const rfpower_list, uint8_t num)
{
    int16_t power_list[8];
    if (num > ARRAY_LEN(power_list)) num = ARRAY_LEN(power_list);
    for (uint8_t i = 0; i < num; i++) power_list[i] = rfpower_list[i].mW;
    power_optstr_from_power_list(optstr, power_list, num);
}


//-- modes and so on
// 6 characters at most, 4 for a band: MAVLink and MSP messages have no room for more

void frequency_band_str_to_strbuf(char* const s, uint8_t frequency_band, uint8_t len)
{
    const char* name = "?";
    switch (frequency_band) {
        case SETUP_FREQUENCY_BAND_2P4_GHZ: name = "2.4G"; break;
        case SETUP_FREQUENCY_BAND_915_MHZ_FCC: name = "915M"; break;
        case SETUP_FREQUENCY_BAND_868_MHZ: name = "868M"; break;
        case SETUP_FREQUENCY_BAND_433_MHZ: name = "433M"; break;
        case SETUP_FREQUENCY_BAND_70_CM_HAM: name = "430M"; break;
        case SETUP_FREQUENCY_BAND_866_MHZ_IN: name = "866M"; break;
        case SETUP_FREQUENCY_DUAL_BAND_915_MHZ_2P4_GHZ:
        case SETUP_FREQUENCY_DUAL_BAND_868_MHZ_2P4_GHZ: name = "DUAL"; break;
    }
    strbufstrcpy(s, name, len);
}


void mode_str_to_strbuf(char* const s, uint8_t mode, uint8_t len)
{
    const char* name = "?";
    switch (mode) {
        case MODE_TURBO_PLUS: name = "Turbo+"; break;
        case MODE_TURBO: name = "Turbo"; break;
        case MODE_FAST_PLUS: name = "Fast+"; break;
        case MODE_FAST:
        case MODE_FAST_FSK: name = "Fast"; break;
        case MODE_MEDIUM: name = "Medium"; break;
        case MODE_LONG:
        case MODE_LONG_EU: name = "Long"; break;
        case MODE_LONG_7X: name = "Long7x"; break;
        case MODE_LONG_PLUS: name = "Long+"; break;
        case MODE_XLONG_EU:
        case MODE_XLONG: name = "XLong"; break;
    }
    strbufstrcpy(s, name, len);
}


//-- bind phrase
// six characters of forty, which makes a number of 32 bits

static const char bindphrase_chars[] = "abcdefghijklmnopqrstuvwxyz0123456789_#-.";

#define BINDPHRASE_CHARS_NUM  40


static uint8_t bindphrase_idx(char c) // BINDPHRASE_CHARS_NUM: not one of them
{
    uint8_t n = 0;
    while (n < BINDPHRASE_CHARS_NUM && bindphrase_chars[n] != c) n++;
    return n;
}


char bindphrase_char_step(char c, int8_t step) // the next one, or the one before; one that is no such character: the first
{
    uint8_t n = bindphrase_idx(c);
    return bindphrase_chars[(n < BINDPHRASE_CHARS_NUM) ? (n + BINDPHRASE_CHARS_NUM + step) % BINDPHRASE_CHARS_NUM : 0];
}


bool is_valid_bindphrase_char(char c) { return bindphrase_idx(c) < BINDPHRASE_CHARS_NUM; }


// one that was never set, a flash that is empty, becomes the default
void sanitize_bindphrase(char* const bindphrase, const char* const bindphrase_default)
{
    uint8_t empty = 0;
    for (uint8_t i = 0; i < 6; i++) {
        if ((uint8_t)bindphrase[i] == 0xFF) empty++;
        if (!is_valid_bindphrase_char(bindphrase[i])) bindphrase[i] = '_';
    }
    if (empty == 6 && bindphrase_default) memcpy(bindphrase, bindphrase_default, 6);
    bindphrase[6] = '\0';
}


uint32_t u32_from_bindphrase(const char* const bindphrase)
{
    uint32_t v = 0;
    for (uint8_t i = 6; i > 0; i--) v = BINDPHRASE_CHARS_NUM * v + bindphrase_idx(bindphrase[i - 1]) % BINDPHRASE_CHARS_NUM;
    return v;
}


void bindphrase_from_u32(char* const bindphrase, uint32_t v)
{
    for (uint8_t i = 0; i < 6; i++) {
        bindphrase[i] = bindphrase_chars[v % BINDPHRASE_CHARS_NUM];
        v /= BINDPHRASE_CHARS_NUM;
    }
}


// the last character says which WiFi channel is left out: EXCEPT_ENUM, by turns
uint8_t except_from_bindphrase(const char* const bindphrase)
{
    char c = bindphrase[5];
    return ((c >= '0' && c <= '9') ? c - '0' : bindphrase_idx(c) % BINDPHRASE_CHARS_NUM) % EXCEPT_NUM;
}


//-- version
// 2.0.1 is 20001. The link has 16 bits for it, 4.6.6

uint16_t version_to_u16(uint32_t version)
{
    return ((version / 10000) << 12) + (((version / 100) % 100) << 6) + version % 100;
}


uint32_t version_from_u16(uint16_t v)
{
    return (v >> 12) * 10000 + ((v >> 6) & 0x3F) * 100 + (v & 0x3F);
}


// "v2.0.1"; a patch above 50 is a release candidate, "v2.0-RC1", see common_conf.h
void version_to_str(char* const s, uint32_t version)
{
    uint8_t patch = version % 100;
    strcpy(s, "v");
    utoBCDstr(version / 10000, s + 1);
    strcat(s, ".");
    utoBCDstr((version / 100) % 100, s + strlen(s));
    strcat(s, (patch > 50) ? "-RC" : ".");
    utoBCDstr((patch > 50) ? patch - 50 : patch, s + strlen(s));
}


// the first three numbers in it
uint32_t version_from_str(const char* s)
{
    uint32_t n[3] = {};
    for (uint8_t i = 0; *s && i < 3; s++) {
        if (*s < '0' || *s > '9') continue;
        n[i] = 10 * n[i] + (*s - '0');
        if (s[1] < '0' || s[1] > '9') i++;
    }
    return n[0] * 10000 + n[1] * 100 + n[2];
}
