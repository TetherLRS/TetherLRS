//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the parameters as one sees them (src/common/params.h): names, options, and what is refused. The command
// line around them is in the simulation's scenario "commands". Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#define DEVICE_IS_TRANSMITTER
#define USE_ESP_WIFI_BRIDGE_CONFIGURE
#define _Static_assert   static_assert // stdstm32.h is C
#include "../src/common/common_types.cpp"
#include "../src/common/libs/utils.cpp"
#include "../src/modules/stm32ll-lib/src/stdstm32.c"
#include "../src/common/common_conf.h"

tSetup Setup;
tSetupMetaData SetupMetaData;
tGlobalConfig Config;
uint8_t crypto_key_tag(const uint8_t* const bind_key, const uint8_t* const) { return bind_key[0]; }
#include "../src/common/params.h"
static bool shared = true;
bool key_shared(void) { return shared; }
bool setup_storing(void) { return false; }
static uint16_t rx_bands = UINT16_MAX, rx_modes = UINT16_MAX, rx_regions = UINT16_MAX; // nobody there
void receivers_can(uint16_t* const bands, uint16_t* const modes, uint16_t* const regions) { *bands &= rx_bands; *modes &= rx_modes; *regions &= rx_regions; }
uint8_t mode_auto_base(uint16_t) { return MODE_LONG; }

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static tParams params;

static std::string text(uint8_t idx, uint8_t option, PARAM_TEXT_ENUM as)
{
    char s[PARAM_OPTION_LEN];
    params.Option(s, idx, option, as);
    return s;
}

static std::string value(const char* name)
{
    uint8_t idx;
    char s[PARAM_OPTION_LEN];
    if (!params.Find(&idx, name)) return "?";
    params.Text(s, idx);
    return s;
}

static PARAM_SET_ENUM set(const char* name, const char* to)
{
    uint8_t idx;
    return (params.Find(&idx, name)) ? params.SetText(idx, to) : PARAM_REFUSED;
}


int main(void)
{
    strcpy(SetupMetaData.Tx_Power_optstr, "10 mW,100 mW,1000 mW");
    strcpy(SetupMetaData.Rx_Power_optstr, "10 mW,50 mW");
    strcpy(Setup.Common[0].BindPhrase, "phrase");
    strcpy(Setup.Common[1].BindPhrase, "other.");
    SetupMetaData.FrequencyBand_allowed_mask = 1 << SETUP_FREQUENCY_BAND_915_MHZ_FCC | 1 << SETUP_FREQUENCY_BAND_868_MHZ;
    SetupMetaData.Mode_allowed_mask = 1 << MODE_FAST_FSK | 1 << MODE_MEDIUM | 1 << MODE_LONG | 1 << MODE_AUTO;
    SetupMetaData.Band2_allowed_mask = 1 | 1 << (SETUP_FREQUENCY_BAND_2P4_GHZ + 1);
    Setup.Common[0].FrequencyBand = SETUP_FREQUENCY_BAND_915_MHZ_FCC;
    Setup.Common[0].Mode = MODE_LONG;

    //-- the list
    bool names = true, longs = true, shorts = true, numbers = true, find = true;
    for (uint8_t idx = 0; idx < PARAMS_NUM; idx++) {
        const tParam* const p = &param_table[idx];
        std::string name = p->name;
        if (name.size() > 16 || strlen(p->mav_name) > 16) names = false;
        if (name != "Rx Count" && ((name.substr(0, 3) == "Tx ") != params.IsTx(idx) || (name.substr(0, 3) == "Rx ") != params.IsRx(idx))) names = false;
        for (uint8_t i = 0; i < idx; i++) if (same_text(param_table[i].name, p->name) || !strcmp(param_table[i].mav_name, p->mav_name)) names = false;
        uint8_t found;
        if (!params.Find(&found, p->mav_name)) { /* some are shorter */ } else if (found != idx) find = false;
        if (!params.Find(&found, p->name) || found != idx) find = false;
        if (p->kind != PARAM_LIST) continue;
        uint8_t num = 0, num_cli = 0, num_short = 0;
        while (!text(idx, num, PARAM_TEXT_PLAIN).empty()) num++;
        while (!text(idx, num_cli, PARAM_TEXT_CLI).empty()) num_cli++;
        while (!text(idx, num_short, PARAM_TEXT_SHORT).empty()) num_short++;
        if (num != num_cli || num != num_short || num < 2 || num > 16) numbers = false;
        for (uint8_t i = 0; i < num; i++) {
            if (text(idx, i, PARAM_TEXT_CLI).size() >= PARAM_OPTION_LEN - 1) longs = false;
            if (p->options != SetupMetaData.Tx_Power_optstr && text(idx, i, PARAM_TEXT_SHORT).size() > 7 && !strstr("antenna1 antenna2 115200", text(idx, i, PARAM_TEXT_SHORT).c_str())) {
                printf("  %s: %s\n", p->name, text(idx, i, PARAM_TEXT_SHORT).c_str());
                shorts = false;
            }
        }
    }
    check("names of 16 characters, each once, with Tx or Rx in front as their value is", names);
    check("each is found by its name", find);
    check("as many options in every form, 16 at most", numbers);
    check("none is cut in the command line", longs);
    check("nor on the display", shorts);
    check("the index of a field is known when it is built", PARAM_OF(Common[0].BindPhrase) == 0 && PARAM_OF(Common[0].Mode) == 1);

    //-- names
    check("a name with blanks, '_', capitals", value("Tx Power") == "10 mW" && value("tx_power") == "10 mW" && value("TXPOWER") == "10 mW");
    check("nothing else", value("Tx Powe") == "?" && value("Tx Power2") == "?" && value("") == "?" && value(" ") == "?");

    //-- options
    check("an option by its name", set("Tx Power", "100 mw") == PARAM_CHANGED && Setup.Tx[0].Power == 1 && set("Tx Power", "100mW") == PARAM_AS_IT_WAS);
    check("by its number", set("Tx Power", "2") == PARAM_CHANGED && Setup.Tx[0].Power == 2 && set("Tx Power", " 0 ") == PARAM_CHANGED && !Setup.Tx[0].Power);
    check("not by one it has not", set("Tx Power", "3") == PARAM_REFUSED && set("Tx Power", "-1") == PARAM_REFUSED && set("Tx Power", "100") == PARAM_REFUSED &&
          set("Tx Power", "") == PARAM_REFUSED && set("Tx Power", "1 mW") == PARAM_REFUSED && set("Tx Power", "16") == PARAM_REFUSED &&
          set("Tx Power", "4294967296") == PARAM_REFUSED && set("Tx Power", "0x1") == PARAM_REFUSED && !Setup.Tx[0].Power);
    check("Rx Count: 3 is a name, and 0 is one's number", set("Rx Count", "3") == PARAM_CHANGED && Setup.Common[0].RxCount == 2 &&
          set("Rx Count", "0") == PARAM_CHANGED && Setup.Common[0].RxCount == 0);
    check("of two with one name the one this band has", set("Mode", "fast") == PARAM_CHANGED && Setup.Common[0].Mode == MODE_FAST_FSK);
    check("a band by its short name too", set("RF Band", "868") == PARAM_CHANGED && Setup.Common[0].FrequencyBand == SETUP_FREQUENCY_BAND_868_MHZ &&
          set("RF Band", "915 MHz US") == PARAM_CHANGED && set("RF Band", "2.4") == PARAM_REFUSED && set("RF Band", "2.4 GHz") == PARAM_REFUSED);
    check("no option the board does not allow", set("Mode", "Turbo") == PARAM_REFUSED && set("Mode", "1") == PARAM_REFUSED && Setup.Common[0].Mode == MODE_FAST_FSK);

    //-- the bind phrase
    check("a phrase of six characters", set("Bind Phrase", "ab_#.9") == PARAM_CHANGED && !strcmp(Setup.Common[0].BindPhrase, "ab_#.9") && set("Bind Phrase", "ab_#.9") == PARAM_AS_IT_WAS);
    check("no other", set("Bind Phrase", "abcde") == PARAM_REFUSED && set("Bind Phrase", "abcdefg") == PARAM_REFUSED && set("Bind Phrase", "ABCDEF") == PARAM_REFUSED &&
          set("Bind Phrase", "ab cd1") == PARAM_REFUSED && !strcmp(Setup.Common[0].BindPhrase, "ab_#.9"));
    check("and it has no options", params.Set(PARAM_OF(Common[0].BindPhrase), 0) == PARAM_REFUSED && value("Bind Phrase") == "ab_#.9");

    //-- how many choices
    SetupMetaData.Tx_Buzzer_allowed_mask = 0;
    SetupMetaData.Tx_Diversity_allowed_mask = 1 << 1;
    check("none, one, some", !params.Choices(PARAM_OF(Tx[0].Buzzer)) && params.Choices(PARAM_OF(Tx[0].Diversity)) == 1 && params.Choices(PARAM_OF(Common[0].Mode)) == 4 &&
          params.Choices(PARAM_OF(Tx[0].Power)) == 3 && params.Choices(PARAM_OF(Common[0].RxCount)) == 4);

    //-- with a receiver
    rx_bands = 1 << SETUP_FREQUENCY_BAND_915_MHZ_FCC;
    rx_modes = 1 << MODE_LONG | 1 << MODE_AUTO | 1 << MODE_TURBO;
    check("with a receiver only what it can take too", set("RF Band", "868") == PARAM_REFUSED && set("Mode", "Medium") == PARAM_REFUSED && set("Mode", "Long") == PARAM_CHANGED &&
          set("Mode", "Turbo") == PARAM_REFUSED && set("RF Band 2", "2.4") == PARAM_REFUSED && set("RF Band 2", "off") == PARAM_AS_IT_WAS);
    rx_bands |= 1 << SETUP_FREQUENCY_BAND_2P4_GHZ;
    check("a second band both have", set("RF Band 2", "2.4") == PARAM_CHANGED && Setup.Common[0].Band2 == SETUP_FREQUENCY_BAND_2P4_GHZ + 1);
    SetupMetaData.Region_allowed_mask = 1 << REGION_FREE | 1 << REGION_EU;
    rx_regions = 1 << REGION_FREE;
    check("a region it does not have", set("Region", "EU") == PARAM_REFUSED && set("Region", "free") == PARAM_AS_IT_WAS);
    rx_bands = rx_modes = rx_regions = UINT16_MAX;

    //-- the key
    SetupMetaData.Privacy_allowed_mask = 0x1F;
    const uint8_t privacy = PARAM_OF(Common[0].Privacy);
    shared = false;
    check("a receiver without this radio's key: no Privacy", set("Privacy", "strong") == PARAM_REFUSED && set("Privacy", "off") == PARAM_AS_IT_WAS && !params.KeyWanting(privacy));
    shared = true;
    check("nobody there: yes, but it wants a key", set("Privacy", "strong") == PARAM_CHANGED && params.KeyWanting(privacy) && !params.KeyWanting(privacy + 1));
    Setup.bind_key[0][0] = 7;
    check("  and has one", !params.KeyWanting(privacy) && set("Privacy", "max") == PARAM_CHANGED && set("Privacy", "off") == PARAM_CHANGED);

    //-- several receivers
    set("Mode", "Auto");
    check("several receivers: Auto gives way to a mode", set("Rx Count", "2") == PARAM_CHANGED && Setup.Common[0].Mode == MODE_LONG && set("Mode", "Auto") == PARAM_REFUSED);
    check("one again: it can be set", set("Rx Count", "1") == PARAM_CHANGED && Setup.Common[0].Mode == MODE_LONG && set("Mode", "Auto") == PARAM_CHANGED);

    //-- another set, a copy
    Config.ConfigId = 1;
    check("the set in use", value("Bind Phrase") == "other." && set("Tx Downlink", "off") == PARAM_CHANGED && Setup.Tx[1].Downlink == 1 && !Setup.Tx[0].Downlink &&
          set("Rx Power", "50 mW") == PARAM_CHANGED && Setup.Rx.Power == 1);
    Config.ConfigId = 0;
    static tSetup copy;
    params.setup = &copy;
    check("a copy of the setup", set("Rx Slot", "3") == PARAM_CHANGED && copy.Rx.Slot == 3 && !Setup.Rx.Slot);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
