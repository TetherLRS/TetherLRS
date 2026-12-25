//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Event log
//*******************************************************
// What happened to this radio lately, for whoever has to find out why a link went: the last EVENT_LOG_NUM events and a
// few counters. The events are kept through a restart, not without power, so what came before a hang can be read after
// it. The CLI's log command prints them, and log rx the receiver's, which come over the air.
// Nothing in it tells the bind phrase or a key: it is made to be shown to others.
#ifndef EVENT_LOG_H
#define EVENT_LOG_H
#pragma once


#include <stdint.h>
#include <string.h>
#include "common_types.h"
#include "safe_start.h"


#define EVENT_LOG_NUM           30
#define EVENT_LOG_MAGIC         0x544C4F31
#define EVENT_REPEAT_MS         60000 // what can happen all the time is one event a minute, with how often it was


typedef enum {
    EVENT_NONE = 0,
    EVENT_START, // value: EVENT_START_ENUM
    EVENT_STORED, // new settings: the radio starts over with them
    EVENT_LINK_UP, // value: mode, band << 4, slot << 8
    EVENT_LINK_LOST, // value: -dBm of the last frame heard, slot << 8
    EVENT_LINK_CHANGED, // Mode = auto, value as LINK_UP without the slot
    EVENT_BIND,
    EVENT_SERIAL_FULL, // value: ms the serial port's queue was full, what came then is lost
    EVENT_RADIO_ERROR, // value: how many
    EVENT_SERIAL_SPEED, // Tx Ser Baudrate = auto found another, value: in 100 baud
    EVENT_SCAN, // the CLI's channel scan: the link stood still for it
    EVENT_RADIO_HUNG, // value: how often
    EVENT_CHANNELS, // value: so many disturbed channels were given up for others
    EVENT_UPDATE, // a firmware that came over the link, value: EVENT_UPDATE_ENUM
    EVENT_SERIAL_NO_DMA, // an STM32 whose serial port goes on with interrupts, see stm32-uart.h
} EVENT_ENUM;

typedef enum {
    EVENT_UPDATE_GOOD = 0, // it has the link
    EVENT_UPDATE_WENT_BACK, // it had none, or did not run
} EVENT_UPDATE_ENUM;

typedef enum {
    EVENT_START_POWER = 0,
    EVENT_START_RESET,
    EVENT_START_HANG,
    EVENT_START_SUPPLY,
    EVENT_START_NEW, // a restart, but nothing was kept: another program ran before, as a firmware update's
} EVENT_START_ENUM;


PACKED(
typedef struct
{
    uint16_t time_lo; // 0.1 s since the start
    uint8_t time_hi;
    uint8_t what;
    uint16_t value;
}) tEvent; // 6 bytes, as they go over the air


typedef struct
{
    uint32_t magic;
    uint16_t starts; // since the power came
    uint8_t next;
    uint8_t num;
    tEvent event[EVENT_LOG_NUM];
} tEventLogStore;


PACKED(
typedef struct
{
    uint32_t time; // 0.1 s since the start
    uint16_t starts;
    uint8_t start_reason;
    uint8_t num; // events there are
    uint16_t links_lost;
    uint16_t radio_errors;
    uint32_t serial_full_ms;
    uint32_t frames_broken; // of this link, but damaged
    uint32_t frames_locked; // whole, but of another key
    uint32_t frames_other; // of other radios
}) tEventCounts; // since the start, 28 bytes, as they go over the air


// the receiver's log over the air, a page a time: 0 is the counts, the others the events, the oldest first
#define EVENT_LOG_PAGE_NUM      9

PACKED(
typedef struct
{
    uint8_t cmd;
    uint8_t page;
    uint8_t num; // events in it
    union {
        tEventCounts counts;
        tEvent event[EVENT_LOG_PAGE_NUM];
    };
}) tRxCmdFrameRxLog; // 57 bytes


#if defined ESP32
RTC_NOINIT_ATTR tEventLogStore event_store;
#elif defined ESP8266
tEventLogStore event_store;
#define EVENT_LOG_RTC_OFS       66 // in words, behind safe_start.h's
#else
__attribute__((noinit)) tEventLogStore event_store;
#endif


class tEventLog
{
  public:
    void Start(void) // once, after safe_start_init()
    {
#ifdef ESP8266
        ESP.rtcUserMemoryRead(EVENT_LOG_RTC_OFS, (uint32_t*)&event_store, sizeof(event_store));
#endif
        memset(&counts, 0, sizeof(counts));
        serial_full_new = radio_errors_new = radio_hung_new = channels_new = 0;
        serial_full_wait_ms = radio_errors_wait_ms = radio_hung_wait_ms = 0;
        counts.start_reason = (safe_start_supply()) ? EVENT_START_SUPPLY : (safe_start_bad) ? EVENT_START_HANG : EVENT_START_RESET;
        if (event_store.magic != EVENT_LOG_MAGIC || event_store.next >= EVENT_LOG_NUM || event_store.num > EVENT_LOG_NUM) {
            memset(&event_store, 0, sizeof(event_store));
            event_store.magic = EVENT_LOG_MAGIC;
            // a restart of this firmware would have kept it
            if (counts.start_reason == EVENT_START_RESET) counts.start_reason = EVENT_START_POWER;
            if (counts.start_reason == EVENT_START_HANG) counts.start_reason = EVENT_START_NEW;
        }
        event_store.starts++;
        Add(EVENT_START, counts.start_reason);
    }

    void Add(uint8_t what, uint16_t value = 0)
    {
        uint32_t time = millis32() / 100;
        tEvent* e = &event_store.event[event_store.next];
        e->time_lo = time;
        e->time_hi = time >> 16;
        e->what = what;
        e->value = value;
        event_store.next = (event_store.next + 1) % EVENT_LOG_NUM;
        if (event_store.num < EVENT_LOG_NUM) event_store.num++;
        if (what == EVENT_LINK_LOST) counts.links_lost++;
#ifdef ESP8266
        ESP.rtcUserMemoryWrite(EVENT_LOG_RTC_OFS, (uint32_t*)&event_store, sizeof(event_store));
#endif
    }

    void LinkUp(uint8_t mode, uint8_t band, uint8_t slot = 0)
    {
        uint16_t value = mode | (band << 4) | (slot << 8);
        tEvent* last = Get(event_store.num - 1);
        if (last->what == EVENT_LINK_CHANGED && last->value == value) return; // told already
        Add(EVENT_LINK_UP, value);
    }

    void LinkLost(int8_t rssi, uint8_t slot = 0) { Add(EVENT_LINK_LOST, (uint8_t)(-rssi) | (slot << 8)); }
    void LinkChanged(uint8_t mode, uint8_t band) // it can go to and fro: the last one of a minute stays
    {
        tEvent* last = Get(event_store.num - 1);
        uint32_t since = millis32() / 100 - (last->time_lo | ((uint32_t)last->time_hi << 16));
        if (last->what == EVENT_LINK_CHANGED && since < EVENT_REPEAT_MS / 100) {
            event_store.next = (event_store.next + EVENT_LOG_NUM - 1) % EVENT_LOG_NUM;
            event_store.num--;
        }
        Add(EVENT_LINK_CHANGED, mode | (band << 4));
    }

    void FrameBroken(void) { counts.frames_broken++; }
    void FrameLocked(void) { counts.frames_locked++; }
    void FrameOther(void) { counts.frames_other++; }
    void RadioError(void) { counts.radio_errors++; radio_errors_new++; }
    void ChannelsChanged(uint8_t n) { channels_new += n; }
    void RadioHung(void) { counts.radio_errors++; radio_hung_new++; }

    void Tick_ms(bool serial_full)
    {
        if (serial_full) { counts.serial_full_ms++; if (serial_full_new < UINT16_MAX) serial_full_new++; }
        repeated(EVENT_SERIAL_FULL, &serial_full_new, &serial_full_wait_ms);
        repeated(EVENT_RADIO_ERROR, &radio_errors_new, &radio_errors_wait_ms);
        repeated(EVENT_RADIO_HUNG, &radio_hung_new, &radio_hung_wait_ms);
        repeated(EVENT_CHANNELS, &channels_new, &channels_wait_ms);
    }

    tEventCounts* Counts(void)
    {
        counts.time = millis32() / 100;
        counts.starts = event_store.starts;
        counts.num = event_store.num;
        return &counts;
    }

    tEvent* Get(uint8_t i) // 0: the oldest one there is
    {
        return &event_store.event[(event_store.next + EVENT_LOG_NUM - event_store.num + i) % EVENT_LOG_NUM];
    }

    uint8_t Page(tRxCmdFrameRxLog* const f, uint8_t page) // returns its length
    {
        f->page = page;
        f->num = 0;
        if (!page) {
            f->counts = *Counts();
            return 3 + sizeof(tEventCounts);
        }
        for (uint8_t i = (page - 1) * EVENT_LOG_PAGE_NUM; i < event_store.num && f->num < EVENT_LOG_PAGE_NUM; i++) {
            f->event[f->num++] = *Get(i);
        }
        return 3 + f->num * sizeof(tEvent);
    }

  private:
    // the first one is told a second after it began, then once a minute while it goes on
    void repeated(uint8_t what, uint16_t* const n, uint16_t* const wait_ms)
    {
        if (!*wait_ms) {
            if (*n) *wait_ms = 1000;
            return;
        }
        if (--*wait_ms || !*n) return;
        Add(what, *n);
        *n = 0;
        *wait_ms = EVENT_REPEAT_MS;
    }

    tEventCounts counts;
    uint16_t serial_full_new, radio_errors_new, radio_hung_new, channels_new; // not in an event yet
    uint16_t serial_full_wait_ms, radio_errors_wait_ms, radio_hung_wait_ms, channels_wait_ms;
};

tEventLog event_log;


//-------------------------------------------------------
// As text, for the CLIs
//-------------------------------------------------------

#define EVENT_TEXT_LEN          100
#define EVENT_COUNTS_LINES      3


char* event_put(char* s, const char* t) { while (*t) *s++ = *t++; *s = '\0'; return s; }

char* event_putnum(char* s, uint32_t n) { return event_put(s, utoBCD_s(n)); }

char* event_puttime(char* s, uint32_t time) // 0.1 s
{
    s = event_putnum(s, time / 10);
    s = event_put(s, ".");
    return event_putnum(s, time % 10);
}


const char* event_start_text(uint8_t reason)
{
    switch (reason) {
    case EVENT_START_POWER: return "power on";
    case EVENT_START_HANG: return "restart after a hang or a crash";
    case EVENT_START_SUPPLY: return "restart, the supply voltage was too low";
    case EVENT_START_NEW: return "first start, as after an update";
    }
    return "restart";
}


void event_counts_text(char* s, uint8_t line, const tEventCounts* const c)
{
    switch (line) {
    case 0:
        s = event_put(s, "  up ");
        s = event_puttime(s, c->time);
        s = event_put(s, " s, start ");
        s = event_putnum(s, c->starts);
        s = event_put(s, " since the power came, ");
        event_put(s, event_start_text(c->start_reason));
        break;
    case 1:
        s = event_put(s, "  links lost ");
        s = event_putnum(s, c->links_lost);
        s = event_put(s, ", radio errors ");
        s = event_putnum(s, c->radio_errors);
        s = event_put(s, ", serial queue full ");
        s = event_putnum(s, c->serial_full_ms);
        event_put(s, " ms");
        break;
    default:
        s = event_put(s, "  frames damaged ");
        s = event_putnum(s, c->frames_broken);
        s = event_put(s, ", with another key ");
        s = event_putnum(s, c->frames_locked);
        s = event_put(s, ", of other radios ");
        event_putnum(s, c->frames_other);
    }
}


void event_text(char* s, const tEvent* const e)
{
    s = event_put(s, "  ");
    s = event_puttime(s, e->time_lo | ((uint32_t)e->time_hi << 16));
    s = event_put(s, " s: ");
    uint8_t slot = e->value >> 8;

    switch (e->what) {
    case EVENT_START: event_put(s, event_start_text(e->value)); break;
    case EVENT_STORED: event_put(s, "settings stored, started over with them"); break;
    case EVENT_BIND: event_put(s, "bind"); break;
    case EVENT_SCAN: event_put(s, "channel scan, the link stopped for it"); break;
    case EVENT_SERIAL_NO_DMA: event_put(s, "the serial port goes on without DMA, please report it with the name of the board"); break;
    case EVENT_UPDATE:
        s = event_put(s, "update over the link: ");
        event_put(s, (e->value == EVENT_UPDATE_GOOD) ? "the new firmware is in use" : "the new firmware had no link, back to the one before");
        break;
    case EVENT_LINK_UP:
    case EVENT_LINK_CHANGED: {
        char name[8] = {}; // the names may fill what they are given
        s = event_put(s, (e->what == EVENT_LINK_UP) ? "link up, " : "speed changed to ");
        mode_str_to_strbuf(name, e->value & 0x0F, 7);
        s = event_put(s, name);
        s = event_put(s, ", ");
        memset(name, 0, sizeof(name));
        frequency_band_str_to_strbuf(name, (e->value >> 4) & 0x0F, 7);
        s = event_put(s, name);
        break; }
    case EVENT_LINK_LOST:
        s = event_put(s, "link lost");
        if ((e->value & 0xFF) <= 128) {
            s = event_put(s, ", last heard at -");
            s = event_putnum(s, e->value & 0xFF);
            s = event_put(s, " dBm");
        }
        break;
    case EVENT_SERIAL_FULL:
        s = event_put(s, "more serial data than the link carries, queue full for ");
        s = event_putnum(s, e->value);
        event_put(s, " ms");
        break;
    case EVENT_RADIO_ERROR:
        s = event_put(s, "radio errors: ");
        event_putnum(s, e->value);
        break;
    case EVENT_RADIO_HUNG:
        s = event_put(s, "the radio chip hung or restarted and was set up again: ");
        event_putnum(s, e->value);
        break;
    case EVENT_CHANNELS:
        s = event_put(s, "disturbed channels given up for others: ");
        event_putnum(s, e->value);
        break;
    case EVENT_SERIAL_SPEED:
        s = event_put(s, "serial port at ");
        s = event_putnum(s, e->value);
        event_put(s, "00 baud");
        break;
    default:
        s = event_put(s, "event ");
        event_putnum(s, e->what);
    }

    if ((e->what == EVENT_LINK_UP || e->what == EVENT_LINK_LOST) && slot) {
        s = event_put(s, ", receiver ");
        event_putnum(s, slot);
    }
}


#endif // EVENT_LOG_H
