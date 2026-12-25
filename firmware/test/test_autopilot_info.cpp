//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of what the display shows of the autopilot (src/tx/autopilot_info.h): any autopilot, the messages lost, and
// another one in the place of the first. And of INAV with MSP.
// Run with test/run_tests.sh.
#include <cstdint>
#include <cstdio>
#include <vector>
#define DEVICE_IS_TRANSMITTER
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

static uint32_t now_ms = 1000;
volatile uint32_t millis32(void) { return now_ms; }
bool connected(void) { return true; }
#include "../src/common/link_stats.h"
tSetup Setup;
tStats stats;
#include "../src/common/link_messages.h"
#include "../src/tx/autopilot_info.h"

static void heartbeat(uint8_t sysid, uint8_t compid, uint8_t autopilot, fmav_status_t* st)
{
    static tMavlinkParser m;
    uint8_t buf[300];
    fmav_heartbeat_t hb = {};
    hb.autopilot = autopilot;
    hb.base_mode = MAV_MODE_FLAG_SAFETY_ARMED;
    uint16_t len = fmav_msg_heartbeat_encode_to_frame_buf(buf, sysid, compid, &hb, st);
    m.Init();
    for (uint16_t i = 0; i < len; i++) if (m.Put(buf[i])) autopilot_info.handle_msg(&m);
}

static void inav(uint16_t function, std::vector<uint8_t> payload)
{
    static tMspParser m;
    uint8_t buf[300];
    uint16_t len = msp_message(buf, MSP_TYPE_RESPONSE, 0, function, payload.data(), payload.size());
    m.Init();
    for (uint16_t i = 0; i < len; i++) if (m.Put(buf[i])) autopilot_info.handle_msp(&m);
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

    // as fc_msp.c sends them
    autopilot_info.Init();
    inav(MSP2_INAV_ANALOG, { 0, 0xE8, 0x03 });
    check("INAV: nothing is taken before its status", !autopilot_info.Seen());
    inav(MSP2_INAV_STATUS, { 0xE8, 3, 0, 0, 1, 0, 10, 0, 0, 0x04, 0, 0, 0, 1, 2, 3, 4 });
    inav(MSP2_INAV_ANALOG, { 0x40, 0x72, 0x06, 0x39, 0x05, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 83, 0, 0 }); // 16.50 V, 13.37 A
    inav(MSP_RAW_GPS, { 2, 17, 0,0,0,0, 0,0,0,0, 0, 0, 0xDC, 0x05, 0, 0, 0, 0 }); // 15 m/s
    inav(MSP_ALTITUDE, { 0x5C, 0x2B, 0, 0, 0, 0 }); // 111 m
    check("INAV: armed, battery, GPS, height and speed from MSP", autopilot_info.Seen() && autopilot_info.is_msp && autopilot_info.armed &&
          autopilot_info.voltage_mv == 16500 && autopilot_info.current_ca == 1337 && autopilot_info.remaining == 83 &&
          autopilot_info.fix_type == GPS_FIX_TYPE_3D_FIX && autopilot_info.sats == 17 && autopilot_info.has_hud &&
          (int)(autopilot_info.alt_m + 0.5f) == 111 && (int)(autopilot_info.groundspeed_ms + 0.5f) == 15);
    inav(MSP2_INAV_STATUS, { 0xE8, 3, 0, 0, 1, 0, 10, 0, 0, 0x08, 0, 0, 0, 1, 2, 3, 4 });
    check("INAV: disarmed", !autopilot_info.armed && autopilot_info.voltage_mv == 16500);
    heartbeat(7, MAV_COMP_ID_AUTOPILOT1, MAV_AUTOPILOT_ARDUPILOTMEGA, &st2);
    check("and with MAVLink again: what MAVLink says", !autopilot_info.is_msp && autopilot_info.sysid == 7 && autopilot_info.voltage_mv == UINT16_MAX);

    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
