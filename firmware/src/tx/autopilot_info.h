//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What the display shows of the autopilot at the other end, any autopilot: read from the MAVLink it sends down the link
//********************************************************
#ifndef AUTOPILOT_INFO_H
#define AUTOPILOT_INFO_H
#pragma once


class tTxAutopilotInfo
{
  public:
    void Init(void)
    {
        sysid = 0;
        seq_known = false;
        autopilot = MAV_AUTOPILOT_INVALID;
        type = 0;
        armed = false;
        heartbeat_ms = 0;
        voltage_mv = UINT16_MAX;
        current_ca = -1;
        remaining = -1;
        fix_type = UINT8_MAX;
        sats = UINT8_MAX;
        has_hud = false;
    }

    void StreamBroken(void) { seq_known = false; } // the link is down: what follows is no gap

    void handle_msg(fmav_message_t* const msg)
    {
        if (msg->compid != MAV_COMP_ID_AUTOPILOT1) return;

        if (msg->msgid == FASTMAVLINK_MSG_ID_HEARTBEAT) {
            fmav_heartbeat_t hb;
            fmav_msg_heartbeat_decode(&hb, msg);
            if (hb.autopilot == MAV_AUTOPILOT_INVALID) return;
            if (sysid != msg->sysid) {
                if (sysid && HeartbeatAge_ms() < 10000) return;
                Init(); // the first autopilot heard, or another one in the place of one that is gone
                sysid = msg->sysid;
            }
            autopilot = hb.autopilot;
            type = hb.type;
            armed = (hb.base_mode & MAV_MODE_FLAG_SAFETY_ARMED);
            heartbeat_ms = millis32();
        }
        if (!sysid || msg->sysid != sysid) return;

        // a number left out is a message lost
        if (seq_known) stats.mav_messages.Cnt(msg->seq == (uint8_t)(seq_last + 1));
        seq_known = true;
        seq_last = msg->seq;

        switch (msg->msgid) {
        case FASTMAVLINK_MSG_ID_SYS_STATUS: {
            fmav_sys_status_t s;
            fmav_msg_sys_status_decode(&s, msg);
            voltage_mv = s.voltage_battery;
            current_ca = s.current_battery;
            remaining = s.battery_remaining;
            }break;
        case FASTMAVLINK_MSG_ID_GPS_RAW_INT: {
            fmav_gps_raw_int_t g;
            fmav_msg_gps_raw_int_decode(&g, msg);
            fix_type = g.fix_type;
            sats = g.satellites_visible;
            }break;
        case FASTMAVLINK_MSG_ID_VFR_HUD: {
            fmav_vfr_hud_t h;
            fmav_msg_vfr_hud_decode(&h, msg);
            alt_m = h.alt;
            groundspeed_ms = h.groundspeed;
            has_hud = true;
            }break;
        }
    }

    bool Seen(void) { return sysid != 0; }
    uint32_t HeartbeatAge_ms(void) { return millis32() - heartbeat_ms; }

    uint8_t sysid; // 0: no autopilot heard yet
    uint8_t autopilot; // MAV_AUTOPILOT, INAV reports GENERIC unless set to ArduPilot
    uint8_t type; // MAV_TYPE
    bool armed;
    uint32_t heartbeat_ms;

    uint16_t voltage_mv; // UINT16_MAX: not sent
    int16_t current_ca; // -1: not sent
    int8_t remaining; // -1: not sent
    uint8_t fix_type; // GPS_FIX_TYPE, UINT8_MAX: no GPS_RAW_INT
    uint8_t sats;
    bool has_hud;
    float alt_m;
    float groundspeed_ms;

  private:
    bool seq_known;
    uint8_t seq_last;
};

tTxAutopilotInfo autopilot_info;


#endif // AUTOPILOT_INFO_H
