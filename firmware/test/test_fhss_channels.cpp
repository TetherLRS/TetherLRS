//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the sub-GHz channel lists (src/common/fhss.h): no two channels of a list closer than the signal is wide,
// or hopping between them avoids nothing. Run with test/run_tests.sh.
#define DEVICE_HAS_SX126x
#define FREQUENCY_BAND_868_MHZ
#define FREQUENCY_BAND_915_MHZ_FCC
#define FREQUENCY_BAND_866_MHZ_IN
#define FREQUENCY_BAND_433_MHZ
#define FREQUENCY_BAND_70_CM_HAM
#include <cstdio>
#include "fhss.h"
#include "fhss.cpp"

static int fails = 0;

template <size_t N> static void check(const char* name, const uint32_t (&list)[N], double wide_khz)
{
    const double reg_khz = SX12XX_FREQ_MHZ_TO_REG(1000.0) / 1e6;
    double least = 1e9;
    for (size_t i = 0; i < N; i++) {
        for (size_t j = i + 1; j < N; j++) {
            double khz = ((list[i] > list[j]) ? list[i] - list[j] : list[j] - list[i]) / reg_khz;
            if (khz < least) least = khz;
        }
    }
    bool ok = (least > wide_khz - 1.0); // the register's rounding
    printf("%-12s %2u channels, the closest two %4.0f kHz apart, %3.0f needed %s\n", name, (unsigned)N, least, wide_khz, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

int main(void)
{
    check("433 MHz", fhss_freq_list_433, 500);
    check("70 cm ham", fhss_freq_list_70_cm_ham, 500);
    check("866 MHz IN", fhss_freq_list_866_in, 500);
    check("868 MHz", fhss_freq_list_868, 500);
    check("868 EU LoRa", fhss_freq_list_868_eu_lora, 500);
    check("868 EU FSK", fhss_freq_list_868_eu_fsk, 250);
    check("915 MHz FCC", fhss_freq_list_915_fcc, 500);

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
