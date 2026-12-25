//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What the display shows of the autopilot at the other end, any autopilot: read from the MAVLink or MSP it sends down the link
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
        is_msp = false;
    }

    void StreamBroken(void) { seq_known = false; } // the link is down: what follows is no gap

    void handle_msg(tMavlinkParser* const m)
    {
        if (m->result.compid != MAV_COMP_ID_AUTOPILOT1) return;

        if (m->result.msgid == FASTMAVLINK_MSG_ID_HEARTBEAT) {
            fmav_heartbeat_t hb;
            m->Decode(&hb);
            if (hb.autopilot == MAV_AUTOPILOT_INVALID) return;
            if (is_msp || sysid != m->result.sysid) {
                if (!is_msp && sysid && HeartbeatAge_ms() < 10000) return;
                Init(); // the first autopilot heard, or another one in the place of one that is gone
                sysid = m->result.sysid;
            }
            autopilot = hb.autopilot;
            type = hb.type;
            armed = (hb.base_mode & MAV_MODE_FLAG_SAFETY_ARMED);
            heartbeat_ms = millis32();
        }
        if (!sysid || m->result.sysid != sysid) return;

        // a number left out is a message lost
        if (seq_known) stats.mav_messages.Cnt(m->Seq() == (uint8_t)(seq_last + 1));
        seq_known = true;
        seq_last = m->Seq();

        switch (m->result.msgid) {
        case FASTMAVLINK_MSG_ID_SYS_STATUS: {
            fmav_sys_status_t s;
            m->Decode(&s);
            voltage_mv = s.voltage_battery;
            current_ca = s.current_battery;
            remaining = s.battery_remaining;
            }break;
        case FASTMAVLINK_MSG_ID_GPS_RAW_INT: {
            fmav_gps_raw_int_t g;
            m->Decode(&g);
            fix_type = g.fix_type;
            sats = g.satellites_visible;
            }break;
        case FASTMAVLINK_MSG_ID_VFR_HUD: {
            fmav_vfr_hud_t h;
            m->Decode(&h);
            alt_m = h.alt;
            groundspeed_ms = h.groundspeed;
            has_hud = true;
            }break;
        }
    }

    // INAV's answers, whoever asked
    void handle_msp(tMspParser* const m)
    {
        if (m->Type() != MSP_TYPE_RESPONSE) return;
        const uint8_t* p = m->Payload();
        uint16_t len = m->PayloadLen();
        if (m->Function() == MSP2_INAV_STATUS && len >= 13) { // cycle time(2) i2c errors(2) sensors(2) load(2) profiles arming flags(4)
            if (!is_msp) Init();
            is_msp = true;
            sysid = 1;
            armed = p[9] & 0x04;
            heartbeat_ms = millis32();
        }
        if (!is_msp) return;

        switch (m->Function()) {
        case MSP2_INAV_ANALOG: // battery flags, voltage(2) current(2) in 0.01, power(4) mAh(4) mWh(4) capacity left(4) percent
            if (len < 22) break;
            voltage_mv = 10 * (p[1] | (uint16_t)p[2] << 8);
            current_ca = p[3] | (uint16_t)p[4] << 8;
            remaining = p[21];
            break;
        case MSP_RAW_GPS: // fix sats lat(4) lon(4) alt(2) speed(2) in cm/s
            if (len < 14) break;
            fix_type = (p[0] == 2) ? GPS_FIX_TYPE_3D_FIX : (p[0] == 1) ? GPS_FIX_TYPE_2D_FIX : GPS_FIX_TYPE_NO_FIX;
            sats = p[1];
            groundspeed_ms = 0.01f * (p[12] | (uint16_t)p[13] << 8);
            break;
        case MSP_ALTITUDE: { // cm
            if (len < 4) break;
            int32_t cm;
            memcpy(&cm, p, 4);
            alt_m = 0.01f * cm;
            has_hud = true;
            break; }
        }
    }

    bool Seen(void) const { return sysid != 0; }
    uint32_t HeartbeatAge_ms(void) const { return millis32() - heartbeat_ms; }

    uint8_t sysid; // 0: no autopilot heard yet
    bool is_msp; // then the next two are not known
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
