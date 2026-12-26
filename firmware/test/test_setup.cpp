//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the settings (src/common/setup.h, config.h, hardware.h), once for each radio chip: whatever is in the
// store, or comes from another device in a bind, ends up as options this hardware has, and as a link which can run.
// Run with test/run_tests.sh.
// build: -DDEVICE_HAS_SX128x -DFREQUENCY_BAND_2P4_GHZ
// build: -DDEVICE_HAS_SX128x -DDEVICE_HAS_DIVERSITY -DUSE_SX2 -DFREQUENCY_BAND_2P4_GHZ
// build: -DDEVICE_HAS_SX126x -DFREQUENCY_BAND_868_MHZ -DFREQUENCY_BAND_915_MHZ_FCC -DFREQUENCY_BAND_433_MHZ -DFREQUENCY_BAND_70_CM_HAM -DFREQUENCY_BAND_866_MHZ_IN
// build: -DDEVICE_HAS_SX126x -DDEVICE_HAS_DIVERSITY_SINGLE_SPI -DUSE_SX2 -DFREQUENCY_BAND_868_MHZ -DFREQUENCY_BAND_915_MHZ_FCC
// build: -DDEVICE_HAS_SX127x -DFREQUENCY_BAND_868_MHZ -DFREQUENCY_BAND_915_MHZ_FCC
// build: -DDEVICE_HAS_LR11xx -DDEVICE_HAS_DIVERSITY -DUSE_SX2 -DFREQUENCY_BAND_868_MHZ -DFREQUENCY_BAND_915_MHZ_FCC -DFREQUENCY_BAND_2P4_GHZ
// build: -DDEVICE_HAS_LR20xx -DFREQUENCY_BAND_433_MHZ -DFREQUENCY_BAND_70_CM_HAM -DFREQUENCY_BAND_2P4_GHZ
// build: -DDEVICE_HAS_DUAL_SX126x_SX128x -DUSE_SX2 -DFREQUENCY_BAND_868_MHZ -DFREQUENCY_BAND_915_MHZ_FCC -DFREQUENCY_BAND_2P4_GHZ
// build: -DDEVICE_HAS_DUAL_SX126x_SX126x -DUSE_SX2 -DFREQUENCY_BAND_868_MHZ -DFREQUENCY_BAND_915_MHZ_FCC -DFREQUENCY_BAND_433_MHZ
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// a board, and what setup.h and config.h take from the firmware
#define HAL_H
#define SETUP_STORAGE_H
#define SAFE_START_H
#define DEVICE_IS_TRANSMITTER
#define ESP32
#define USE_SERIAL
#define USE_COM
#define DEVICE_HAS_USB_CDC
#define DEVICE_HAS_DRONECAN
#define VERSION_STR
#define DEVICE_NAME       "TEST"
#define _Static_assert    static_assert // stdstm32.h is C
#include "common_types.cpp"
#include "libs/utils.cpp"
#include "../src/modules/stm32ll-lib/src/stdstm32.c"
const rfpower_t rfpower_list[] = { { -18, 0 }, { 3, 2 }, { 10, 10 }, { 14, 25 }, { 17, 50 }, { 20, 100 }, { 27, 500 } };
#define RFPOWER_LIST_NUM  (sizeof(rfpower_list) / sizeof(rfpower_t))
#define RFPOWER_DEFAULT   2
#include "common_conf.h"
#include "setup_types.h"
#include "sx-drivers/sx12xx.h"
static uint8_t store[sizeof(tSetup)];
static bool store_readable = true;
bool setup_storage_read(void* data, uint16_t len) { if (store_readable) memcpy(data, store, len); return store_readable; }
bool setup_storage_write(void* data, uint16_t len) { memcpy(store, data, len); return true; }
bool safe_start_active(void) { return false; }
void mcu_uid(uint8_t uid[]) { memset(uid, 1, 12); }
uint16_t fmav_crc_calculate(const uint8_t* buf, uint16_t len) { uint16_t crc = 0xFFFF; while (len--) crc = crc * 31 + *buf++; return crc; }
extern "C" void crypto_blake2b(uint8_t* hash, size_t len, const uint8_t*, size_t) { memset(hash, 1, len); }
extern "C" uint32_t crypto_chacha20_ietf(uint8_t*, const uint8_t*, size_t, const uint8_t*, const uint8_t*, uint32_t) { return 0; }
uint32_t trng_get32(void) { return 1; }
#include "config.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-88s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static uint32_t seed = 1;
static uint8_t rnd(void) { seed = seed * 1103515245 + 12345; return seed >> 16; }

static bool allowed(uint8_t v, uint16_t mask, uint8_t only) { return (mask) ? (mask & (1 << v)) != 0 : v == only; }

static bool options_ok(const tSetup& s)
{
    const tCommonSetup& c = s.Common[Config.ConfigId];
    const tTxSetup& tx = s.Tx[Config.ConfigId];
    const tSetupMetaData& m = SetupMetaData;
    return Config.ConfigId < SETUP_CONFIG_NUM &&
        c.FrequencyBand < SETUP_FREQUENCY_BAND_NUM && (m.FrequencyBand_allowed_mask & (1 << c.FrequencyBand)) &&
        c.Mode < MODE_NUM && (m.Mode_allowed_mask & (1 << c.Mode)) &&
        allowed(c.Ortho, m.Ortho_allowed_mask, ORTHO_NONE) && c.Ortho < ORTHO_NUM &&
        allowed(c.Privacy, m.Privacy_allowed_mask, PRIVACY_NONE) && c.Privacy < PRIVACY_NUM &&
        allowed(c.Region, m.Region_allowed_mask, REGION_FREE) && allowed(c.RadioScheme, m.RadioScheme_allowed_mask, RADIO_SCHEME_AUTO) &&
        allowed(c.Band2, m.Band2_allowed_mask, 0) && c.RxCount < RX_SLOT_NUM && c.DynPower < 2 &&
        allowed(tx.Diversity, m.Tx_Diversity_allowed_mask, 0) && allowed(tx.SerialPort, m.Tx_SerialPort_allowed_mask, 0) &&
        allowed(tx.SerialPort2, m.Tx_SerialPort2_allowed_mask, 0) && allowed(tx.Buzzer, m.Tx_Buzzer_allowed_mask, BUZZER_OFF) &&
        tx.Power < RFPOWER_LIST_NUM && s.Rx.Power < RFPOWER_LIST_NUM && allowed(s.Rx.Diversity, m.Rx_Diversity_allowed_mask, 0) &&
        allowed(s.Rx.SerialPort, m.Rx_SerialPort_allowed_mask, 0) && s.Rx.Slot < RX_SLOT_NUM;
}

static const char* link_wrong(void) // nullptr: it can run
{
    const tCommonSetup& c = Setup.Common[Config.ConfigId];
    uint8_t mode = Config.Mode;
    if (mode >= MODE_AUTO || !(mode_mask_for_band(Config.FrequencyBand, Config.Region, Config.CustomSpanKHz) & (1 << mode))) return "a mode the band has not";
    if (Config.ModeAuto != (c.Mode == MODE_AUTO)) return "auto";
    if (!Config.Fhss.Num || Config.Fhss.Num > FHSS_MAX_NUM || !Config.Fhss2.Num || Config.Fhss2.Num > FHSS_MAX_NUM) return "no hops";
    if (Config.Region == REGION_EU && Config.FrequencyBand != SETUP_FREQUENCY_BAND_2P4_GHZ && Config.Fhss.Plan == FHSS_PLAN_DEFAULT) return "the EU without its plan";
    if (rfpower_list[Config.PowerIdxMax].dbm < Config.Sx.Power_dbm) return "more power than the region has";
    if (Config.Region == REGION_EU && Config.Sx.Power_dbm > ((mode == MODE_XLONG_EU) ? 27 : (Config.FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ) ? 18 : 14)) return "too much power for the EU";
    if (!(Config.TransmitUseAntenna1 || Config.TransmitUseAntenna2) || !(Config.ReceiveUseAntenna1 || Config.ReceiveUseAntenna2)) return "no antenna";
    if (Config.Bonded && (Config.RxCount > 1 || HW_RADIO_COUNT < 2)) return "bonded";
    if (Config.Lanes && (!Config.Bonded || Config.Fhss.Num < 2 || !Config.Fhss2.Offset)) return "lanes";
    // a radio in use is in a band it runs in, set up for the mode
    for (uint8_t a = ANTENNA_1; a <= ANTENNA_2; a++) {
        const tSxGlobalConfig& sx = (a == ANTENNA_1) ? Config.Sx : Config.Sx2;
        bool used = (a == ANTENNA_1) ? (Config.TransmitUseAntenna1 || Config.ReceiveUseAntenna1) : (Config.TransmitUseAntenna2 || Config.ReceiveUseAntenna2);
        if (!used) continue;
        const tModeRadio* r = mode_radio(mode, sx.FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ);
        if (!(HW_RADIO_BANDS & (1 << sx.FrequencyBand)) || !r->bw_khz || sx.Modem != r->modem || sx.Rate != r->rate) return "a radio in a band or a mode it has not";
        tFhssSequence q;
        q.Init((a == ANTENNA_1) ? &Config.Fhss : &Config.Fhss2);
        if (!q.Cnt() || (q.KHz(0) > 1000000) != (sx.FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ)) return "a radio which hops in another band";
    }
    // the cycle holds a frame each way, and an answer more for each further receiver
    uint32_t need_ms = (2 * link_toa_us(Config.FrameLenHalf) + (Config.RxCount - 1) * (link_toa_us(Config.FrameLenHalf) + RX_SLOT_GUARD_US)) / 1000 + 2;
    if (need_ms > Config.frame_rate_ms) return "the frames do not fit";
    if (Config.connect_tmo_systicks < 3 * Config.frame_rate_ms || Config.connect_listen_hop_cnt < Config.Fhss.Num) return "the connect times";
    return nullptr;
}

int main(void)
{
    //-- a new device

    store_readable = false;
    setup_init();
    check("a new device: its options exist and its link runs", options_ok(Setup) && !link_wrong());
    uint16_t choice = mode_mask_for_band(Setup.Common[0].FrequencyBand, REGION_FREE);
    uint8_t mode_new = (choice & (choice - 1)) ? (uint8_t)MODE_AUTO : mode_auto_base(choice);
    check("  Region is free, Mode auto where there is a choice, nothing encrypted, one receiver", Setup.Common[0].Region == REGION_FREE &&
          Setup.Common[0].Mode == mode_new && Setup.Common[0].Privacy == PRIVACY_NONE && Setup.Common[0].RxCount == 0);
    bool phrases = true;
    for (int i = 0; i < SETUP_CONFIG_NUM; i++) for (int k = i + 1; k < SETUP_CONFIG_NUM; k++) if (!strcmp(Setup.Common[i].BindPhrase, Setup.Common[k].BindPhrase)) phrases = false;
    check("  each configuration has a bind phrase of its own", phrases);

    //-- anything in the store: sensible values from another device, and bytes at random

    store_readable = true;
    tSetup fresh = Setup;
    bool options = true, same = true;
    const char* wrong = nullptr;
    int modes_seen = 0, eu = 0, several = 0;
    for (int n = 0; n < 40000; n++) {
        tSetup s = fresh;
        tCommonSetup& c = s.Common[0];
        if (n % 4 == 0) {
            for (size_t i = 0; i < sizeof(tCommonSetup) + 0; i++) ((uint8_t*)s.Common)[i] = rnd();
            for (size_t i = 0; i < sizeof(tTxSetup); i++) ((uint8_t*)s.Tx)[i] = rnd();
            for (size_t i = 0; i < sizeof(tRxSetup); i++) ((uint8_t*)&s.Rx)[i] = rnd();
        } else {
            c.BindPhrase[5] = bindphrase_char_step('a', rnd() % 40);
            c.FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)(rnd() % SETUP_FREQUENCY_BAND_NUM); c.Mode = rnd() % MODE_NUM; c.Region = rnd() % REGION_NUM;
            c.Ortho = (rnd() & 1) ? rnd() % ORTHO_NUM : 0; c.Privacy = rnd() % PRIVACY_NUM; c.RadioScheme = rnd() % RADIO_SCHEME_NUM;
            c.RxCount = (rnd() & 1) ? rnd() % RX_SLOT_NUM : 0; c.PeerRadioCount = 1 + rnd() % 2; c.Band2 = rnd() % (FREQUENCY_BAND_NUM + 1);
            c.CustomFreqKHz = 863000 + 10 * rnd(); c.CustomSpanKHz = 100 * rnd(); c.CustomPowerMaxDbm = rnd() % 34;
            s.Tx[0].Diversity = rnd() % DIVERSITY_NUM; s.Tx[0].Power = rnd() % RFPOWER_LIST_NUM; s.Rx.Diversity = rnd() % DIVERSITY_NUM;
            s.Tx[0].SerialPort = rnd() % TX_SERIAL_PORT_NUM; s.Tx[0].SerialPort2 = rnd() % TX_SERIAL_PORT2_NUM;
        }
        memcpy(store, &s, sizeof(s));
        mode_auto_current = MODE_AUTO;
        band_auto_current = SETUP_FREQUENCY_BAND_NUM;
        setup_init();
        if (!options_ok(Setup)) options = false;
        const char* w = link_wrong();
        if (w && !wrong) { wrong = w; printf("    band %u mode %u region %u scheme %u receivers %u\n", Config.FrequencyBand, Config.Mode, Config.Region, Config.RadioScheme, Config.RxCount); }
        tSetup once = Setup;
        setup_sanitize_config(Config.ConfigId);
        if (memcmp(&once, &Setup, sizeof(tSetup))) same = false;
        modes_seen |= 1 << Config.Mode;
        eu += (Config.Region == REGION_EU);
        several += (Config.RxCount > 1);
    }
    check("40000 stores: only options this hardware has", options);
    if (wrong) printf("    %s\n", wrong);
    check("  and a link which can run", !wrong);
    check("  what was put right once stays as it is", same);
    int modes_all = 0;
    for (uint8_t b = 0; b < SETUP_FREQUENCY_BAND_NUM; b++) if (HW_BANDS & (1 << b)) for (uint8_t r = 0; r < REGION_NUM; r++) if (HW_REGIONS & (1 << r)) modes_all |= mode_mask_for_band(b, r);
    check("  every mode of the hardware came up, several receivers, and the EU where there is one", modes_seen == modes_all && several > 100 && (eu > 100 || !(HW_REGIONS & (1 << REGION_EU))));

    //-- the receiver's port: MSP goes out of any but CAN

    auto port_with = [&](uint8_t link_mode, uint8_t port) {
        tSetup s = fresh;
        s.Rx.SerialLinkMode = link_mode; s.Rx.SerialPort = port;
        memcpy(store, &s, sizeof(s));
        setup_init();
        return Setup.Rx.SerialPort;
    };
    check("mspX on the receiver's USB stays there", port_with(SERIAL_LINK_MODE_MSP_X, RX_SERIAL_PORT_USB) == RX_SERIAL_PORT_USB);
    check("  on CAN it goes to the serial port", port_with(SERIAL_LINK_MODE_MSP_X, RX_SERIAL_PORT_CAN) == RX_SERIAL_PORT_SERIAL);
    check("  where MAVLink stays", port_with(SERIAL_LINK_MODE_MAVLINK, RX_SERIAL_PORT_CAN) == RX_SERIAL_PORT_CAN);

    //-- a region or a band without the mode set, and a plan narrower than its signal

    auto start_with = [&](uint8_t band, uint8_t region, uint8_t mode, uint16_t span_khz) {
        tSetup s = fresh;
        tCommonSetup& c = s.Common[0];
        c.FrequencyBand = (SETUP_FREQUENCY_BAND_ENUM)band; c.Region = region; c.Mode = mode; c.CustomSpanKHz = span_khz;
        memcpy(store, &s, sizeof(s));
        mode_auto_current = MODE_AUTO;
        setup_init();
        return Setup.Common[0].Mode;
    };
    if (HW_BANDS & BAND_BIT(BAND_868_MHZ) && HW_REGIONS & (1 << REGION_EU) && HW_MODES_SUB_GHZ & MODE_BIT(LONG)) {
        check("the EU chosen with Long set: its Long", start_with(SETUP_FREQUENCY_BAND_868_MHZ, REGION_EU, MODE_LONG, 0) == MODE_LONG_EU);
        check("  and left again: Long", start_with(SETUP_FREQUENCY_BAND_868_MHZ, REGION_FREE, MODE_LONG_EU, 0) == MODE_LONG);
        check("  Medium, which it has not: Long too, nothing that reaches less far", start_with(SETUP_FREQUENCY_BAND_868_MHZ, REGION_EU, MODE_MEDIUM, 0) == MODE_LONG_EU);
    }
    if (HW_BANDS & BAND_BIT(BAND_868_MHZ) && HW_REGIONS & (1 << REGION_CUSTOM)) {
        bool fits = true, there = true;
        for (uint8_t mode = 0; mode < MODE_NUM; mode++) {
            static const uint16_t spans[] = { 125, 250, 499, 500, 2000 };
            for (uint16_t span : spans) {
                start_with(SETUP_FREQUENCY_BAND_868_MHZ, REGION_CUSTOM, mode, span);
                uint16_t bw = mode_radio(Config.Mode, false)->bw_khz;
                bool narrower = false;
                for (uint8_t m = 0; m < MODE_AUTO; m++) if (HW_MODES_SUB_GHZ & (1 << m) && mode_radio(m, false)->bw_khz < bw) narrower = true;
                if (bw > span && narrower) fits = false;
                if (!options_ok(Setup) || !bw) there = false;
            }
        }
        check("a custom plan: no signal wider than it, where the radio has a narrower one", fits);
        check("  always a mode the radio has", there);
    }

    //-- Mode = auto without a link: every radio takes the same turns, also one that lacks the EU's XLong

    if (HW_BANDS & BAND_BIT(BAND_868_MHZ) && HW_REGIONS & (1 << REGION_EU) && HW_MODES_SUB_GHZ & MODE_BIT(LONG)) {
        auto turns = [&](uint8_t region, uint32_t meet_ms, uint32_t far_ms, uint32_t fast_ms) {
            start_with(SETUP_FREQUENCY_BAND_868_MHZ, region, MODE_AUTO, 0);
            for (uint32_t t = 0; t < 60000; t += 10) {
                uint32_t in = t % (meet_ms + far_ms + fast_ms);
                if (mode_auto_turn(t) != ((in < meet_ms) ? AUTO_TURN_MEETING : (in < meet_ms + far_ms) ? AUTO_TURN_FARTHEST : AUTO_TURN_FASTEST)) return false;
            }
            return true;
        };
        check("auto's turns in the EU: 3 s, 11.2 s for its XLong, 3 s", turns(REGION_EU, 3000, 11200, 3000));
        check("  elsewhere: 3 s each", turns(REGION_FREE, 3000, 3000, 3000));
    }

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
