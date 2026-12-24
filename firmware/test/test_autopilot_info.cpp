//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of what the display shows of the autopilot (src/tx/autopilot_info.h): any autopilot, the messages lost, and
// another one in the place of the first.
// Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#define DEVICE_IS_TRANSMITTER
#define _Static_assert   static_assert // stdstm32.h is C
#include "../src/common/common_types.cpp"
#include "../src/common/libs/utils.cpp"
#include "../src/modules/stm32ll-lib/src/stdstm32.c"
#include "../src/common/mavlink/fmav.h"

static int fails = 0;
static void check(const char* name, bool ok)
{
    printf("%-78s %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static uint32_t now_ms = 1000;
volatile uint32_t millis32(void) { return now_ms; }
bool connected(void) { return true; }
#include "../src/common/link_stats.h"
tStats stats;
#include "../src/tx/autopilot_info.h"

static void heartbeat(uint8_t sysid, uint8_t compid, uint8_t autopilot, fmav_status_t* st)
{
    fmav_message_t msg;
    fmav_heartbeat_t hb = {};
    hb.autopilot = autopilot;
    hb.base_mode = MAV_MODE_FLAG_SAFETY_ARMED;
    fmav_msg_heartbeat_encode(&msg, sysid, compid, &hb, st);
    autopilot_info.handle_msg(&msg);
}

int main(void)
{
    const uint8_t autopilots[] = { MAV_AUTOPILOT_GENERIC, MAV_AUTOPILOT_ARDUPILOTMEGA, MAV_AUTOPILOT_PX4 };
    for (uint8_t autopilot : autopilots) {
        char s[80];
        fmav_status_t st = {};
        stats.Init(50, 20);
        autopilot_info.Init();
        for (int i = 0; i < 100; i++) {
            if (i % 10 == 9) st.tx_seq++; // one of ten lost
            heartbeat(1, MAV_COMP_ID_AUTOPILOT1, autopilot, &st);
        }
        stats.Update1Hz();
        snprintf(s, sizeof(s), "autopilot %u: seen, armed, MAV LQ %u %% with one message of ten lost", autopilot, stats.mav_messages.GetLQ());
        check(s, autopilot_info.Seen() && autopilot_info.armed && autopilot_info.autopilot == autopilot && stats.mav_messages.GetLQ() == 89);
    }

    fmav_status_t st1 = {}, st2 = {};
    stats.Init(50, 20);
    autopilot_info.Init();
    for (int i = 0; i < 10; i++) heartbeat(1, MAV_COMP_ID_AUTOPILOT1, MAV_AUTOPILOT_GENERIC, &st1);
    autopilot_info.StreamBroken();
    st1.tx_seq += 100;
    for (int i = 0; i < 10; i++) heartbeat(1, MAV_COMP_ID_AUTOPILOT1, MAV_AUTOPILOT_GENERIC, &st1);
    stats.Update1Hz();
    check("a link lost in between is no lost message", stats.mav_messages.GetLQ() == 100);

    now_ms += 3000;
    heartbeat(2, MAV_COMP_ID_AUTOPILOT1, MAV_AUTOPILOT_PX4, &st2);
    check("another autopilot while the first is there: the first", autopilot_info.sysid == 1);
    now_ms += 10000;
    heartbeat(2, MAV_COMP_ID_AUTOPILOT1, MAV_AUTOPILOT_PX4, &st2);
    check("and once the first is gone: the other", autopilot_info.sysid == 2 && autopilot_info.autopilot == MAV_AUTOPILOT_PX4);
    heartbeat(3, MAV_COMP_ID_GIMBAL, MAV_AUTOPILOT_INVALID, &st2);
    check("a gimbal is no autopilot", autopilot_info.sysid == 2);

    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
