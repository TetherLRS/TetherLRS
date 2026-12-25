//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The Tx's display
//*******************************************************
// Pages side by side: how the link does, the settings, the actions. Left and right go from one to the next, up and down
// through what a page has more of, the centre key picks. Without keys the pages of the link take turns.
// A page is always drawn as a whole, in memory: that is a fraction of a ms. What takes the time is to send it, so only the
// rows go which became others, and no one waits for them, see display_bus.h.
#ifndef DISPLAY_H
#define DISPLAY_H
#pragma once


#include "../common/hal/hal.h"


#ifndef USE_DISPLAY

class tTxDisplay
{
  public:
    void Init(void) {}
    void Tick_ms(void) {}
    void Do(void) {}
    void Draw(void) {}
    void Notice(const char* const text) {}
};

#else

#include "../common/hal/display_bus.h"
#include "picture.h"
#include "tasks.h"


extern tTxTasks tasks;
extern uint8_t tx_rx_selected(void);


#define DISPLAY_START_MS      1500 // for how long it says who it is
#define DISPLAY_PERIOD_MS     250 // what a page shows is no older
#define DISPLAY_NOTICE_MS     5000
#define DISPLAY_NOTICE_OUT_MS 60 // the longest it takes to be seen
#define DISPLAY_TURN_MS       4000 // without keys

#define KEY_PERIOD_MS         10
#define KEY_SAME_CNT          4 // it has to be the same that often
#define KEY_HOLD_MS           750 // held for so long it repeats
#define KEY_REPEAT_MS         175

// where the first line below the header stands, 22 for displays with a top of another colour
#ifndef DISPLAY_CONTENT_Y
  #define DISPLAY_CONTENT_Y   20
#endif
#define DISPLAY_LINES         5
#define DISPLAY_LINE_H        10


class tTxDisplay
{
  public:
    void Init(void);
    void Tick_ms(void);
    void Do(void) { if (there) bus.Do(); }
    void Draw(void); // takes up to some 0.5 ms

    // to be seen before something that stops all else, nullptr: it is over. A line break makes two lines of it
    void Notice(const char* const text);

  private:
    typedef enum : uint8_t {
        PAGE_LINK = 0,
        PAGE_COMMON,
        PAGE_TX,
        PAGE_RX,
        PAGE_ACTIONS,
        PAGE_NUM,
    } PAGE_ENUM;

    typedef enum : uint8_t { // of PAGE_LINK
        SUB_LINK = 0,
        SUB_AUTOPILOT,
        SUB_SESSION,
        SUB_RADIO,
        SUB_DATA,
        SUB_ABOUT,
        SUB_NETWORK,
    } SUB_ENUM;

    typedef struct {
        const char* name;
        uint8_t task;
    } tAction;
    static const tAction* action(uint8_t i);

    //-- keys
    bool keys_read(void);
    bool key(uint8_t k) const { return keys_new & (1 << k); }
    void keys_do(void);
    void go_to(int8_t _page);
    void edit_step(int8_t step);
    bool edit_next(void);

    //-- the settings of a page
    bool in_page(uint8_t param_idx) const;
    uint8_t param_num(void) const;
    uint8_t param_at(uint8_t i) const;
    uint8_t items(void) const;

    //-- drawing
    void draw_page(void);
    void draw_link(void);
    void draw_autopilot(void);
    void draw_session(void);
    void draw_radio(void);
    void draw_data(void);
    void draw_about(void);
    void draw_network(void);
    void draw_params(void);
    void draw_actions(void);
    void draw_lines(const char* text, const GFXfont* font);
    void send(void);

    void header(const char* title);
    void line(uint8_t n, const char* text = "", int16_t x = 0) { picture.TextAt(x, DISPLAY_CONTENT_Y + n * DISPLAY_LINE_H, text); }
    void put_dbm(const char* end, int8_t dbm);
    void put_tenths(int32_t tenths);
    void put_bytes(uint32_t n);
    void put_time(uint32_t sec);
    void put_param(uint8_t param_idx);
    static void value_str(char* s, int32_t n, bool known);

    tPicture picture;
    tDisplayBus bus;
    bool there;

    uint8_t page;
    uint8_t sub; // the line picked in a page with lines
    uint8_t first; // the first one to be seen
    bool editing;
    uint8_t edit_pos; // in the bind phrase
    bool edit_rx; // what was changed concerns the receiver

    const char* notice;
    uint16_t notice_ms; // 0: until the radio starts anew
    uint16_t start_ms;
    uint16_t turn_ms;

    bool due; // a key changed something
    uint16_t period_ms;
    uint8_t row_again;

    uint8_t keys, keys_raw, keys_cnt, keys_tick;
    uint8_t keys_new; // came down just now, or repeat
    uint16_t keys_hold_ms;

    bool was_connected;
    uint32_t connected_ms; // when the link came up
    uint16_t links_lost;
};


void tTxDisplay::Init(void)
{
    there = bus.Init();

    page = PAGE_LINK;
    sub = first = 0;
    editing = edit_rx = false;
    edit_pos = 0;

    notice = nullptr;
    notice_ms = 0;
    start_ms = DISPLAY_START_MS;
    turn_ms = DISPLAY_TURN_MS;

    due = true;
    period_ms = 0;
    row_again = 0;

    keys = keys_raw = fiveway_read(); // held since the start: means something else
    keys_cnt = KEY_SAME_CNT;
    keys_tick = KEY_PERIOD_MS;
    keys_new = 0;
    keys_hold_ms = 0;

    was_connected = false;
    connected_ms = 0;
    links_lost = 0;
}


void tTxDisplay::Tick_ms(void)
{
    if (!there) return;

    if (period_ms) period_ms--;
    if (notice_ms && !--notice_ms) { notice = nullptr; due = true; }

    if (was_connected != connected()) {
        was_connected = connected();
        if (was_connected) connected_ms = millis32(); else links_lost++;
        due = true;
    }

    bool pressed = keys_read();

    if (start_ms) {
        if (!--start_ms) due = true;
        return;
    }
    if (notice || bind.IsInBind()) return;

    if (page == PAGE_RX && !connected_and_rx_setup_available()) sub = first = editing = 0;
    if (pressed) keys_do();

#ifdef DEVICE_HAS_DISPLAY_NO_KEYS
    if (!--turn_ms) {
        turn_ms = DISPLAY_TURN_MS;
        sub = (sub + 1) % items();
        due = true;
    }
#endif
}


void tTxDisplay::Draw(void)
{
    if (!there || !(due || !period_ms) || !bus.Ready()) return;
    due = false;
    period_ms = DISPLAY_PERIOD_MS;

    picture.Clear();
    if (bind.IsInBind()) {
        draw_lines("BINDING", &FreeMono12pt7b);
    } else
    if (notice) {
        draw_lines(notice, &FreeMono12pt7b);
    } else
    if (start_ms) {
        picture.Font(&FreeMono12pt7b);
        picture.Centred(28, "TetherLRS");
        picture.Font(nullptr);
        picture.Centred(48, DEVICE_NAME);
        picture.Centred(60, VERSIONONLYSTR);
    } else {
        draw_page();
    }

    send();
}


void tTxDisplay::Notice(const char* const text)
{
    if (!there) return;
    notice = text;
    notice_ms = 0;
    due = true;
    if (!text) return;

    // what was under way, then this
    uint32_t tstart_ms = millis32();
    while (due && millis32() - tstart_ms < DISPLAY_NOTICE_OUT_MS) { bus.Do(); Draw(); }
    while (!bus.Ready() && millis32() - tstart_ms < DISPLAY_NOTICE_OUT_MS) bus.Do();
}


void tTxDisplay::send(void)
{
#if defined DEVICE_HAS_I2C_DISPLAY_ROT180 || defined DEVICE_HAS_DISPLAY_ROT180
    picture.Turn();
#endif
    uint8_t rows = 1 << row_again; // one that did not change goes too: it may have been spoiled, or the display been away
    row_again = (row_again + 1) % PICTURE_ROWS;
    for (uint8_t row = 0; row < PICTURE_ROWS; row++) {
        if (picture.RowChanged(row)) rows |= (1 << row);
    }
    bus.Send(picture.Bytes(), (bus.Failed()) ? 0xFF : rows);
}


//-------------------------------------------------------
// Keys
//-------------------------------------------------------

// true: a key came down, or is held. It is the same one a few times in a row before it counts: those with a voltage for each
// key show others on the way
bool tTxDisplay::keys_read(void)
{
    if (--keys_tick) return false;
    keys_tick = KEY_PERIOD_MS;
    keys_new = 0;

    uint8_t k = fiveway_read();
    if (k != keys_raw) { keys_raw = k; keys_cnt = 0; }
    if (keys_cnt < KEY_SAME_CNT && ++keys_cnt == KEY_SAME_CNT) {
        keys_new = k & ~keys;
        keys = k;
        keys_hold_ms = KEY_HOLD_MS;
    }

    // up and down run through the lines, while editing left and right run through the values
    uint8_t repeat = keys & ((editing) ? (1 << KEY_LEFT) | (1 << KEY_RIGHT) : (1 << KEY_UP) | (1 << KEY_DOWN));
    if (repeat && keys_hold_ms <= KEY_PERIOD_MS) {
        keys_new = repeat;
        keys_hold_ms = KEY_REPEAT_MS;
    } else {
        keys_hold_ms -= KEY_PERIOD_MS;
    }
    if (!repeat) keys_hold_ms = KEY_HOLD_MS;

    return keys_new;
}


void tTxDisplay::keys_do(void)
{
    due = true;

    if (editing) {
        if (key(KEY_CENTER)) {
            if (edit_next()) return;
            editing = false;
            if (edit_rx) tasks.Set(TASK_RX_PARAM_SET);
            edit_rx = false;
        } else
        if (key(KEY_RIGHT)) edit_step(1); else
        if (key(KEY_LEFT)) edit_step(-1);
        return;
    }

    if (key(KEY_RIGHT)) go_to(page + 1); else
    if (key(KEY_LEFT)) go_to(page - 1); else
    if (key(KEY_DOWN)) {
        if (sub + 1 < items()) sub++;
        if (sub >= first + DISPLAY_LINES) first = sub - DISPLAY_LINES + 1;
    } else
    if (key(KEY_UP)) {
        if (sub) sub--;
        if (sub < first) first = sub;
    } else
    if (key(KEY_CENTER)) {
        switch (page) {
        case PAGE_LINK: // the receiver all is about
            if (Config.RxCount > 1) tasks.Set(TASK_SELECT_RX, (tx_rx_selected() + 1) % Config.RxCount);
            break;
        case PAGE_ACTIONS:
            if (action(sub)->task == TASK_PARAM_STORE) { notice = "STORE"; notice_ms = DISPLAY_NOTICE_MS; }
            tasks.Set(action(sub)->task, (action(sub)->task == TASK_BIND_START) ? BIND_SLOT_KEEP : 0);
            break;
        default:
            if (sub < items() && param_get_allowed_opt_num(param_at(sub)) > 1) { editing = true; edit_pos = 0; }
        }
    }
}


void tTxDisplay::go_to(int8_t _page)
{
    if (_page < 0 || _page >= PAGE_NUM) return;
    page = _page;
    sub = first = 0;
}


bool tTxDisplay::edit_next(void) // false: that was all
{
    return (SetupParameter[param_at(sub)].type == SETUP_PARAM_TYPE_STR6 && ++edit_pos < 6);
}


void tTxDisplay::edit_step(int8_t step)
{
    uint8_t param_idx = param_at(sub);
    const tSetupParameterItem* const p = &SetupParameter[param_idx];
    tParamValue v;

    switch (p->type) {
    case SETUP_PARAM_TYPE_INT8: {
        int16_t n = *(int8_t*)SetupParameterPtr(param_idx) + step;
        if (n < p->min.INT8_value || n > p->max.INT8_value) return;
        v.i8 = n;
        break; }
    case SETUP_PARAM_TYPE_LIST: {
        int16_t n = *(uint8_t*)SetupParameterPtr(param_idx);
        uint16_t mask = param_get_allowed_mask(param_idx);
        do {
            n += step;
            if (n < 0 || n >= param_get_opt_num(param_idx)) return; // no further one
        } while (!(mask & (1 << n)));
        v.u8 = n;
        break; }
    case SETUP_PARAM_TYPE_STR6: {
        char* const c = (char*)SetupParameterPtr(param_idx) + edit_pos;
        const char* at = strchr(bindphrase_chars, *c);
        int16_t n = (at && *c) ? at - bindphrase_chars + step : 0;
        *c = bindphrase_chars[(n + BINDPHRASE_CHARS_LEN) % BINDPHRASE_CHARS_LEN];
        edit_rx = true;
        return; }
    default:
        return;
    }

    if (setup_set_param(param_idx, v)) edit_rx = true;
}


//-------------------------------------------------------
// What a page has
//-------------------------------------------------------

bool tTxDisplay::in_page(uint8_t param_idx) const
{
    switch (page) {
    case PAGE_TX: return setup_param_is_tx(param_idx);
    case PAGE_RX: return setup_param_is_rx(param_idx);
    case PAGE_COMMON: // RF Ortho only where there is one
        return !setup_param_is_tx(param_idx) && !setup_param_is_rx(param_idx) && param_get_allowed_mask(param_idx);
    }
    return false;
}


uint8_t tTxDisplay::param_num(void) const
{
    uint8_t n = 0;
    for (uint8_t idx = 0; idx < SETUP_PARAMETER_NUM; idx++) n += in_page(idx);
    return n;
}


uint8_t tTxDisplay::param_at(uint8_t i) const
{
    for (uint8_t idx = 0; idx < SETUP_PARAMETER_NUM; idx++) {
        if (in_page(idx) && !i--) return idx;
    }
    return 0;
}


const tTxDisplay::tAction* tTxDisplay::action(uint8_t i)
{
    static const tAction actions[] = {
        { "STORE", TASK_PARAM_STORE },
        { "BIND", TASK_BIND_START },
#if !(defined ESP8266 || defined ESP32) // these cannot be put into their bootloader
        { "BOOT", TASK_SYSTEM_BOOT },
#endif
#ifdef USE_ESP_WIFI_BRIDGE
        { "FLASH ESP", TASK_ESPBRIDGE_FLASH },
#endif
    };
    return (i < sizeof(actions) / sizeof(actions[0])) ? &actions[i] : nullptr;
}


uint8_t tTxDisplay::items(void) const
{
    switch (page) {
    case PAGE_LINK:
#if defined USE_ESP_WIFI_BRIDGE_CONFIGURE || defined USE_HC04_MODULE
        return SUB_NETWORK + 1;
#else
        return SUB_ABOUT + 1;
#endif
    case PAGE_ACTIONS: {
        uint8_t n = 0;
        while (action(n)) n++;
        return n; }
    case PAGE_RX:
        if (!connected_and_rx_setup_available() || SetupMetaData.rx_setup_layout != SETUPLAYOUT) return 0;
        break;
    }
    return param_num();
}


//-------------------------------------------------------
// Text
//-------------------------------------------------------

void tTxDisplay::header(const char* title)
{
    picture.At(0, 6);
    picture.Put('0' + Config.ConfigId);
    picture.LineV(8, 0, 10);
    picture.TextAt(12, 6, title);
    picture.LineH(0, 10, PICTURE_WIDTH);
}


void tTxDisplay::value_str(char* s, int32_t n, bool known)
{
    if (known) stoBCDstr(n, s); else strcpy(s, "-");
}


void tTxDisplay::put_dbm(const char* end, int8_t dbm)
{
    picture.Text(end);
    if (dbm >= -9) picture.Number(dbm); else picture.Text("-\x7F"); // less than there is room for
    picture.Text(" dBm");
}


void tTxDisplay::put_tenths(int32_t tenths) // 164: 16.4
{
    if (tenths < 0) { picture.Put('-'); tenths = -tenths; }
    picture.Number(tenths / 10);
    picture.Put('.');
    picture.Number(tenths % 10);
}


void tTxDisplay::put_bytes(uint32_t n)
{
    if (n < 1000) { picture.Number(n); picture.Text(" B"); return; }
    if (n < 1000000) { put_tenths(n / 100); picture.Text(" kB"); return; }
    put_tenths(n / 100000);
    picture.Text(" MB");
}


void tTxDisplay::put_time(uint32_t sec) // h:mm:ss, m:ss below an hour
{
    uint8_t min = sec / 60 % 60;
    if (sec >= 3600) {
        picture.Number(sec / 3600);
        picture.Put(':');
        if (min < 10) picture.Put('0');
    }
    picture.Number(min);
    picture.Put(':');
    if (sec % 60 < 10) picture.Put('0');
    picture.Number(sec % 60);
}


void tTxDisplay::put_param(uint8_t param_idx)
{
    char s[32];
    if (!param_get_allowed_opt_num(param_idx)) { picture.Put('-'); return; }
    param_get_val_formattedstr(s, param_idx, PARAM_FORMAT_DISPLAY);
    picture.Text(s, 7); // there is no room for more
}


void tTxDisplay::draw_lines(const char* text, const GFXfont* font)
{
    char s[24];
    uint8_t num = 1;
    for (const char* c = text; *c; c++) num += (*c == '\n');

    picture.Font(font);
    int16_t y = 37 - 11 * (num - 1);
    while (*text) {
        uint8_t len = 0;
        while (*text && *text != '\n') { if (len < sizeof(s) - 1) s[len++] = *text; text++; }
        s[len] = '\0';
        picture.Centred(y, s);
        y += 22;
        if (*text) text++;
    }
    picture.Font(nullptr);
}


//-------------------------------------------------------
// Pages
//-------------------------------------------------------

void tTxDisplay::draw_page(void)
{
    switch (page) {
    case PAGE_LINK: break;
    case PAGE_ACTIONS: draw_actions(); return;
    default: draw_params(); return;
    }
    switch (sub) {
    case SUB_LINK: draw_link(); return;
    case SUB_AUTOPILOT: draw_autopilot(); return;
    case SUB_SESSION: draw_session(); return;
    case SUB_RADIO: draw_radio(); return;
    case SUB_DATA: draw_data(); return;
    case SUB_ABOUT: draw_about(); return;
    case SUB_NETWORK: draw_network(); return;
    }
}


// what each end hears of the other, and how much is left before the link is lost
void tTxDisplay::draw_link(void)
{
    const int16_t tx_right = 68, rx_right = PICTURE_WIDTH;
    const int16_t head_y = DISPLAY_CONTENT_Y, rssi_y = DISPLAY_CONTENT_Y + 13, lq_y = DISPLAY_CONTENT_Y + 27;
    char s[32];

    header("Link");
    _param_get_listval_fromoptstr(s, PARAM_INDEX_MODE, Config.Mode, PARAM_FORMAT_DISPLAY); // with Mode = Auto the one in use
    picture.Right(PICTURE_WIDTH, 6, s);

    picture.At(tx_right - 9 * 6, head_y);
    put_dbm("Tx ", radios_power_dbm());
    picture.At(rx_right - 9 * 6, head_y);
    if (connected_and_rx_setup_available()) put_dbm("Rx ", SetupMetaData.rx_actual_power_dbm); else picture.Text("Rx");

    int8_t rssi_tx = stats.GetLastRssi();
    int8_t rssi_rx = stats.received_rssi;
    bool tx_heard = connected() && rssi_tx != RSSI_INVALID;
    bool rx_heard = connected() && rssi_rx != RSSI_INVALID;

    picture.TextAt(0, rssi_y, "Rssi");
    picture.TextAt(0, lq_y, "LQ");
    picture.Font(&FreeMono9pt7b);
    value_str(s, rssi_tx, tx_heard);
    picture.Right(tx_right, rssi_y, s);
    value_str(s, rssi_rx, rx_heard);
    picture.Right(rx_right, rssi_y, s);
    value_str(s, stats.GetLQ_serial(), connected());
    picture.Right(tx_right, lq_y, s);
    value_str(s, stats.GetReceivedLQ_link(), connected());
    picture.Right(rx_right, lq_y, s);
    picture.Font(nullptr);

    line(4);
    if (!connected()) {
        picture.Text("No link");
    } else {
        picture.Text("Margin ");
        value_str(s, ((rssi_rx < rssi_tx) ? rssi_rx : rssi_tx) - link_sensitivity_dbm(), tx_heard && rx_heard);
        picture.Text(s);
        picture.Text(" dB");
    }
    if (Config.RxCount > 1) {
        strcpy(s, "Rx 1 of 1");
        s[3] = '1' + tx_rx_selected();
        s[8] = '0' + Config.RxCount;
        picture.Right(PICTURE_WIDTH, DISPLAY_CONTENT_Y + 4 * DISPLAY_LINE_H, s);
    }
}


static const char* autopilot_name(uint8_t autopilot)
{
    switch (autopilot) {
    case MAV_AUTOPILOT_ARDUPILOTMEGA: return "ArduPilot";
    case MAV_AUTOPILOT_PX4: return "PX4";
    case MAV_AUTOPILOT_GENERIC: return "Generic"; // INAV unless set to ArduPilot
    }
    return "Autopilot";
}


static const char* vehicle_name(uint8_t type)
{
    switch (type) {
    case MAV_TYPE_FIXED_WING: return "plane";
    case MAV_TYPE_QUADROTOR: return "quad";
    case MAV_TYPE_HEXAROTOR: return "hexa";
    case MAV_TYPE_OCTOROTOR: return "octo";
    case MAV_TYPE_TRICOPTER: return "tri";
    case MAV_TYPE_COAXIAL: return "copter";
    case MAV_TYPE_HELICOPTER: return "heli";
    case MAV_TYPE_GROUND_ROVER: return "rover";
    case MAV_TYPE_SURFACE_BOAT: return "boat";
    case MAV_TYPE_SUBMARINE: return "sub";
    case MAV_TYPE_VTOL_TAILSITTER_DUOROTOR:
    case MAV_TYPE_VTOL_TAILSITTER_QUADROTOR:
    case MAV_TYPE_VTOL_TILTROTOR:
    case MAV_TYPE_VTOL_FIXEDROTOR: return "VTOL";
    }
    return "";
}


static const char* gps_fix_name(uint8_t fix_type)
{
    switch (fix_type) {
    case GPS_FIX_TYPE_NO_GPS: return "none";
    case GPS_FIX_TYPE_NO_FIX: return "no fix";
    case GPS_FIX_TYPE_2D_FIX: return "2D";
    case GPS_FIX_TYPE_3D_FIX: return "3D";
    case GPS_FIX_TYPE_DGPS: return "DGPS";
    case GPS_FIX_TYPE_RTK_FLOAT: return "RTK float";
    case GPS_FIX_TYPE_RTK_FIXED: return "RTK";
    }
    return "?";
}


// what the autopilot tells through the link: battery, GPS, height, speed, how fresh it is
void tTxDisplay::draw_autopilot(void)
{
    const tTxAutopilotInfo* const a = &autopilot_info;

    header("Autopilot");
    if (Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT) {
        line(0, "Needs Rx Ser Link");
        line(1, "Mode mavlink or mspX");
        return;
    }
    if (!a->Seen()) {
        line(0, connected() ? "No autopilot heard" : "No link");
        return;
    }

    if (a->is_msp) {
        line(0, "INAV");
    } else {
        line(0, autopilot_name(a->autopilot));
        picture.Put(' ');
        picture.Text(vehicle_name(a->type));
    }
    picture.Right(PICTURE_WIDTH, DISPLAY_CONTENT_Y, a->armed ? "ARMED" : "safe");

    line(1, "Bat ");
    if (a->voltage_mv == UINT16_MAX) {
        picture.Put('-');
    } else {
        put_tenths(a->voltage_mv / 100);
        picture.Text("V ");
        if (a->current_ca >= 0) { put_tenths(a->current_ca / 10); picture.Text("A "); }
        if (a->remaining >= 0) { picture.Number(a->remaining); picture.Put('%'); }
    }

    line(2, "GPS ");
    if (a->fix_type == UINT8_MAX) {
        picture.Put('-');
    } else {
        picture.Text(gps_fix_name(a->fix_type));
        if (a->sats != UINT8_MAX) { picture.Put(' '); picture.Number(a->sats); picture.Text(" sats"); }
    }

    if (a->has_hud) {
        line(3, "Alt ");
        picture.Number((int32_t)a->alt_m);
        picture.Text("m Spd ");
        picture.Number((int32_t)(a->groundspeed_ms + 0.5f));
        picture.Text("m/s");
    }

    uint32_t age_ms = a->HeartbeatAge_ms();
    if (age_ms > 3000) {
        line(4, "Last heard ");
        put_time(age_ms / 1000);
        picture.Text(" ago");
    } else
    if (!a->is_msp) { // MSP does not number its messages
        line(4, "Messages ");
        picture.Number(stats.mav_messages.GetLQ());
        picture.Put('%');
    }
}


void tTxDisplay::draw_session(void)
{
    header("Session");
    line(0, "Link ");
    if (connected()) { picture.Text("up "); put_time((millis32() - connected_ms) / 1000); } else picture.Text("down");
    line(1, "Links lost ");
    picture.Number(links_lost);
    line(2, "Sent     ");
    put_bytes(stats.bytes_transmitted.GetTotal());
    line(3, "Received ");
    put_bytes(stats.bytes_received.GetTotal());
    line(4, "On for   ");
    put_time(millis32() / 1000);
}


static const char* antennas_name(uint8_t diversity)
{
    switch (diversity) {
    case DIVERSITY_DEFAULT: return "both";
    case DIVERSITY_ANTENNA1: return "ant 1";
    case DIVERSITY_ANTENNA2: return "ant 2";
    case DIVERSITY_R_ENABLED_T_ANTENNA1: return "tx on 1";
    case DIVERSITY_R_ENABLED_T_ANTENNA2: return "tx on 2";
    }
    return "?";
}


void tTxDisplay::draw_radio(void)
{
    const int16_t tx_x = 38, rx_x = 86;
    char s[32];

    header("Radio");
    line(0, "Mode");
    _param_get_listval_fromoptstr(s, PARAM_INDEX_MODE, Config.Mode, PARAM_FORMAT_DISPLAY);
    line(0, s, tx_x);
    if (Setup.Common[Config.ConfigId].Mode == MODE_AUTO) line(0, "Auto", rx_x);
    line(1, "Sens.");
    line(1, "", tx_x);
    picture.Number(link_sensitivity_dbm());
    picture.Text(" dBm");

    line(2, "Tx", tx_x);
    line(2, "Rx", rx_x);
    line(3, "Power");
    line(3, "", tx_x);
    put_dbm("", radios_power_dbm());
    line(4, "Ant.");
    line(4, antennas_name(Config.Diversity), tx_x);
    if (connected_and_rx_setup_available()) {
        line(3, "", rx_x);
        put_dbm("", SetupMetaData.rx_actual_power_dbm);
        line(4, antennas_name(SetupMetaData.rx_actual_diversity), rx_x);
    }
}


// the data each way, the antennas it goes by, a dot where an end may take either
void tTxDisplay::draw_data(void)
{
    const int16_t up_y = DISPLAY_CONTENT_Y + 2 * DISPLAY_LINE_H, down_y = up_y + DISPLAY_LINE_H;
    bool rx_known = SetupMetaData.rx_available;
    uint8_t tx_div = Config.Diversity;
    uint8_t rx_div = SetupMetaData.rx_actual_diversity;
    bool both = Config.IsDualBand; // an antenna for each band
    char s[16];

    #define TAKES_EITHER(div)  ((div) == DIVERSITY_DEFAULT || (div) == DIVERSITY_R_ENABLED_T_ANTENNA1 || (div) == DIVERSITY_R_ENABLED_T_ANTENNA2)
    #define DATA_DOT(x, y)     { picture.LineV(x, (y) - 4, 3); picture.LineH((x) - 1, (y) - 3, 3); }

    header("Data");
    line(0, "Tx");
    picture.Right(PICTURE_WIDTH, DISPLAY_CONTENT_Y, "Rx");

    picture.LineH(32, up_y - 3, 63);
    picture.TextAt(92, up_y, ">");
    picture.LineH(32, down_y - 3, 63);
    picture.TextAt(28, down_y, "<");

    if (!both && tx_div == DIVERSITY_DEFAULT) DATA_DOT(2, up_y);
    if (rx_known && TAKES_EITHER(rx_div)) DATA_DOT(125, up_y);
    if (TAKES_EITHER(tx_div)) DATA_DOT(2, down_y);
    if (!both && rx_known && rx_div == DIVERSITY_DEFAULT) DATA_DOT(125, down_y);

    #define ANTENNA_NAME(a)    ((a) == ANTENNA_2 ? "a2" : "a1")
    picture.TextAt(8, up_y, (both) ? "a12" : ANTENNA_NAME(stats.last_transmit_antenna));
    picture.TextAt(8, down_y, ANTENNA_NAME(stats.last_antenna));
    if (connected()) {
        picture.TextAt(104, up_y, ANTENNA_NAME(stats.received_antenna));
        picture.TextAt(104, down_y, (both) ? "a12" : ANTENNA_NAME(stats.received_transmit_antenna));
    }

    utoBCDstr(stats.bytes_transmitted.GetBytesPerSec(), s);
    strcat(s, " B/s");
    picture.Centred(up_y - DISPLAY_LINE_H, s);
    utoBCDstr(stats.bytes_received.GetBytesPerSec(), s);
    strcat(s, " B/s");
    picture.Centred(down_y + DISPLAY_LINE_H, s);

    // a key between the two when it is encrypted, with one bit more the stronger it is
    uint8_t privacy = Setup.Common[Config.ConfigId].Privacy;
    if (privacy != PRIVACY_NONE) {
        const int16_t x = 56, y = down_y - 8;
        picture.Box(x, y - 2, 5, 5);
        picture.LineH(x + 4, y, 12);
        for (uint8_t i = PRIVACY_SIGNED; i <= privacy; i++) picture.LineV(x + 6 + 3 * (i - PRIVACY_SIGNED), y, 3);
    }
}


void tTxDisplay::draw_about(void)
{
    header("About");
    line(0, DEVICE_NAME);
    line(1, VERSIONONLYSTR);

    char s[48];
#if !(defined USE_ESP_WIFI_BRIDGE_CONFIGURE || defined USE_HC04_MODULE) // these have a page for it
    txinfo.WirelessShort(s);
    line(1, s, 60);
#endif
    if (connected_and_rx_setup_available()) {
        line(3, SetupMetaData.rx_device_name);
        version_to_str(s, SetupMetaData.rx_firmware_version);
        line(4, s);
    }
}


void tTxDisplay::draw_network(void)
{
    const uint8_t len_max = PICTURE_WIDTH / 6;
    const char* s = txinfo.Wireless();

    header("Network");
    if (!s[0]) { // also when its serial port is not the one in use
        line(0, "No wireless bridge,");
        line(1, "or it is not in use");
        return;
    }
    line(0);
    picture.Text(s, len_max);
    if (strlen(s) > len_max) line(1, s + len_max);
}


void tTxDisplay::draw_params(void)
{
    header((page == PAGE_COMMON) ? "Common" : (page == PAGE_TX) ? "Tx" : "Rx");

    if (page == PAGE_COMMON && Config.FrequencyBand == SETUP_FREQUENCY_BAND_2P4_GHZ) {
        static const char* const skips[] = { "", "skips WiFi 1", "skips WiFi 6", "skips WiFi 11", "skips WiFi 13" };
        picture.Right(PICTURE_WIDTH, 6, skips[except_from_bindphrase(Setup.Common[Config.ConfigId].BindPhrase)]);
    }

    uint8_t num = items();
    if (!num) { // PAGE_RX
        if (!connected_and_rx_setup_available()) { line(0, "Not connected"); return; }
        line(0, "The receiver has");
        line(1, "another version,");
        line(2, "its settings cannot");
        line(3, "be changed here");
        return;
    }

    for (uint8_t i = first; i < num && i < first + DISPLAY_LINES; i++) {
        uint8_t param_idx = param_at(i);
        bool picked = (i == sub);

        line(i - first);
        picture.Inverted(picked);
        picture.Text(SetupParameter[param_idx].name + ((page == PAGE_COMMON) ? 0 : 3), 13); // without the 'Tx '
        picture.Inverted(picked && editing && SetupParameter[param_idx].type != SETUP_PARAM_TYPE_STR6);
        line(i - first, "", 84);
        put_param(param_idx);
        picture.Inverted(false);
        if (picked && editing && SetupParameter[param_idx].type == SETUP_PARAM_TYPE_STR6) {
            picture.Box(84 - 3 + 6 * edit_pos, DISPLAY_CONTENT_Y + (i - first) * DISPLAY_LINE_H - 9, 11, 13);
        }
    }

    if (num > DISPLAY_LINES) { // where in the list this is
        const int16_t y = DISPLAY_CONTENT_Y - 7, h = PICTURE_HEIGHT - y;
        picture.LineV(PICTURE_WIDTH - 1, y + h * first / num, h * DISPLAY_LINES / num);
    }
}


void tTxDisplay::draw_actions(void)
{
    header("Actions");
    for (uint8_t i = 0; action(i); i++) { // the first two are those one needs
        picture.Font((i < 2) ? &FreeMono9pt7b : nullptr);
        picture.At((i < 2) ? 5 : 74, DISPLAY_CONTENT_Y + 5 + ((i < 2) ? 18 * i : 18 * (i - 2) - 3));
        picture.Inverted(i == sub);
        picture.Text(action(i)->name);
        picture.Inverted(false);
    }
    picture.Font(nullptr);
}


#endif // USE_DISPLAY

#endif // DISPLAY_H
