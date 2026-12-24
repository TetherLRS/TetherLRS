//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Flight record
//*******************************************************
// How the link was in each second of the last flights, kept in the part of the flash that ESP32 and ESP8266 ground radios
// do not use. The CLI's commands flights and flight N print it. A flight begins with a link and ends FLIGHT_END_S after it
// is lost; it has no date, as the radio knows none. Nothing in it tells the bind phrase, a key, the data or a place.
//
// The flash is a ring of sectors, each with a head and records of 16 bytes; a flight begins with a new sector. To write a
// record takes a fraction of a millisecond. To erase a sector stops the processor for 50 and more, which could cost
// frames: it is done before the link comes and after a flight, for the next one. When a flight is so long that no erased
// sector is left, the rest of it is not kept.
#ifndef TX_FLIGHT_LOG_H
#define TX_FLIGHT_LOG_H
#pragma once


#include <stdint.h>
#include <string.h>
#include "../common/event_log.h"


#define FLIGHT_SECTOR_LEN   4096
#define FLIGHT_REC_NUM      256 // records in a sector, the head is the first
#define FLIGHT_SECTORS_MAX  1024
#define FLIGHT_SECTORS_FEW  100 // an ESP8285 has 63: a record every other second then, or they would be 4 hours
#define FLIGHT_MIN_S        10 // a shorter link is no flight
#define FLIGHT_END_S        60
#define FLIGHT_QUEUE_NUM    16
#define FLIGHT_ERASE_MS     250 // no more often than that, the link may be coming
#define FLIGHT_SILENCE_MS   1500 // and not when a receiver answers
#define FLIGHT_MAGIC        0x4654 // "TF"


typedef enum {
    FLIGHT_REC_SECOND = 1,
    FLIGHT_REC_EVENT,
    FLIGHT_REC_HEAD,
    FLIGHT_REC_BLANK = 0xFF,
} FLIGHT_REC_ENUM;


PACKED(
typedef struct
{
    uint16_t time_s; // of the flight
    uint8_t rssi; // -dBm, of what this radio hears; 0: not known
    uint8_t rssi_rx; // of what the receiver hears
    uint8_t lq;
    uint8_t lq_rx;
    int8_t snr;
    int8_t power_dbm;
    uint8_t mode_band; // mode, band << 4
    uint8_t up; // in 32 bytes/s
    uint8_t down;
    uint8_t fresh; // % of the frames sent that were not sent again
    uint8_t gap; // the longest time no frame came, in 10 ms
    uint8_t receivers; // a bit for each that is connected, 0: no link
}) tFlightSecond; // 14 bytes

PACKED(
typedef struct
{
    uint16_t magic;
    uint32_t count; // of the sectors ever written: the highest is the newest
    uint16_t flight;
    uint16_t part;
    uint32_t version; // of the firmware that wrote it
}) tFlightHead; // 14 bytes

PACKED(
typedef struct
{
    uint8_t what;
    uint8_t check; // the power may go while it is written
    union {
        tFlightSecond second;
        tEvent event; // its time is the flight's
        tFlightHead head;
        uint8_t data[14];
    };
}) tFlightRec;

static_assert(sizeof(tFlightRec) * FLIGHT_REC_NUM == FLIGHT_SECTOR_LEN, "tFlightRec");


uint8_t flight_check(const tFlightRec* const r)
{
    uint8_t c = r->what;
    for (uint8_t i = 0; i < sizeof(r->data); i++) c = (uint8_t)((c << 1) | (c >> 7)) ^ r->data[i];
    return c;
}

bool flight_rec_ok(const tFlightRec* const r) { return r->what != FLIGHT_REC_BLANK && r->check == flight_check(r); }


//-------------------------------------------------------
// The flash
//-------------------------------------------------------

#if defined ESP32

const esp_partition_t* flight_partition;

uint16_t flight_flash_init(void) // returns the sectors there are
{
    flight_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
    return (flight_partition) ? flight_partition->size / FLIGHT_SECTOR_LEN : 0;
}

bool flight_flash_read(uint32_t at, void* const data, uint16_t len) { return esp_partition_read(flight_partition, at, data, len) == ESP_OK; }
bool flight_flash_write(uint32_t at, const void* const data, uint16_t len) { return esp_partition_write(flight_partition, at, data, len) == ESP_OK; }
bool flight_flash_erase(uint16_t sector) { return esp_partition_erase_range(flight_partition, (uint32_t)sector * FLIGHT_SECTOR_LEN, FLIGHT_SECTOR_LEN) == ESP_OK; }

#elif defined ESP8266

#ifndef FLIGHT_FLASH_START // a host test sets its own
extern "C" uint32_t _FS_start;
extern "C" uint32_t _FS_end;
#define FLIGHT_FLASH_START  ((uint32_t)&_FS_start - 0x40200000)
#define FLIGHT_FLASH_END    ((uint32_t)&_FS_end - 0x40200000 - FLIGHT_SECTOR_LEN) // the last one is setup_storage.h's
#endif

uint16_t flight_flash_init(void) { return (FLIGHT_FLASH_END > FLIGHT_FLASH_START) ? (FLIGHT_FLASH_END - FLIGHT_FLASH_START) / FLIGHT_SECTOR_LEN : 0; }

bool flight_flash_read(uint32_t at, void* const data, uint16_t len) { return ESP.flashRead(FLIGHT_FLASH_START + at, (uint8_t*)data, len); }

bool flight_flash_write(uint32_t at, const void* const data, uint16_t len)
{
    noInterrupts(); // a handler that lives in flash must not run while the flash is busy
    bool ok = ESP.flashWrite(FLIGHT_FLASH_START + at, (const uint8_t*)data, len);
    interrupts();
    return ok;
}

bool flight_flash_erase(uint16_t sector)
{
    noInterrupts();
    bool ok = ESP.flashEraseSector(FLIGHT_FLASH_START / FLIGHT_SECTOR_LEN + sector);
    interrupts();
    return ok;
}

#else // STM32: no flash to spare

uint16_t flight_flash_init(void) { return 0; }
bool flight_flash_read(uint32_t, void* const, uint16_t) { return false; }
bool flight_flash_write(uint32_t, const void* const, uint16_t) { return false; }
bool flight_flash_erase(uint16_t) { return false; }

#endif


//-------------------------------------------------------
// The record
//-------------------------------------------------------

class tFlightLog
{
  public:
    void Start(void); // once, after the event log's
    void Cycle(bool heard, uint8_t frame_ms) // each cycle of the link
    {
        gap_ms = (heard) ? 0 : (gap_ms < 60000) ? gap_ms + frame_ms : gap_ms;
        if (gap_ms > gap_max_ms) gap_max_ms = gap_ms;
    }
    void Second(tFlightSecond* const s); // time and gap are filled in here
    void Do(bool may_erase); // in spare time: a millisecond at most, longer without a link

    // to read it: the sectors from the oldest on, those that hold nothing too
    uint16_t SectorNum(void) const { return num; }
    uint16_t SectorOldest(void) const { return next; }
    uint16_t SectorNext(uint16_t sector) const { return (sector + 1 < num) ? sector + 1 : 0; }
    bool Head(uint16_t sector, tFlightHead* const head)
    {
        tFlightRec r;
        if (!flight_flash_read((uint32_t)sector * FLIGHT_SECTOR_LEN, &r, sizeof(r))) return false;
        *head = r.head;
        return r.what == FLIGHT_REC_HEAD && flight_rec_ok(&r) && r.head.magic == FLIGHT_MAGIC;
    }
    bool Read(uint16_t sector, uint16_t rec, tFlightRec* const r, uint8_t n) { return flight_flash_read((uint32_t)sector * FLIGHT_SECTOR_LEN + rec * sizeof(tFlightRec), r, n * sizeof(tFlightRec)); }
    uint16_t Now(void) const { return (running && written) ? flight : 0; } // the flight that goes on, 0: none
    uint16_t Last(void) const { return (running && !written) ? flight - 1 : flight; }

  private:
    void begin(void);
    void take_events(void);
    void put(uint8_t what, const void* const data, uint8_t len);
    void write_do(void);
    void ahead_do(bool may_erase);

    uint16_t num; // sectors, 0: this board has no record
    uint16_t next; // the sector to be written next
    uint16_t blank; // so many from there are known to be erased
    uint16_t checked; // of the one after them, bytes
    uint32_t count;
    uint32_t terase_ms;

    bool running;
    bool written; // it is long enough to be one
    uint16_t flight; // the last one's number, from 1 on
    uint16_t part;
    uint16_t pos; // the next record in the sector
    uint32_t time_start; // 0.1 s since the start, as the event log's
    uint16_t up_s;
    uint16_t lost_s;
    uint8_t event_next; // in the event log's store
    bool started; // there was one since the start

    uint16_t gap_ms;
    uint16_t gap_max_ms;
    bool held; // few sectors: the second before waits for this one
    tFlightSecond hold;

    tFlightRec queue[FLIGHT_QUEUE_NUM];
    uint8_t queue_num;
};


void tFlightLog::Start(void)
{
    memset((void*)this, 0, sizeof(*this));
    num = flight_flash_init();
    if (num < 4) num = 0;
    if (num > FLIGHT_SECTORS_MAX) num = FLIGHT_SECTORS_MAX;
    gap_ms = FLIGHT_SILENCE_MS;

    for (uint16_t s = 0; s < num; s++) {
        tFlightHead h;
        if (!Head(s, &h) || h.count < count) continue;
        count = h.count;
        flight = h.flight;
        next = SectorNext(s);
    }
}


void tFlightLog::begin(void)
{
    running = true;
    written = false;
    if (++flight == 0) flight = 1;
    part = 0;
    pos = FLIGHT_REC_NUM;
    up_s = lost_s = 0;
    held = false;
    queue_num = 0;
    gap_max_ms = 0; // the time without a link before it
    time_start = millis32() / 100;

    // with it go the link that came up, and with the first one all since the start: what ended the one before
    uint8_t n = 0;
    while (n < event_store.num) {
        n++;
        if (event_log.Get(event_store.num - n)->what == ((started) ? EVENT_LINK_UP : EVENT_START)) break;
    }
    event_next = (event_store.next + EVENT_LOG_NUM - n) % EVENT_LOG_NUM;
}


void tFlightLog::put(uint8_t what, const void* const data, uint8_t len)
{
    if (queue_num >= FLIGHT_QUEUE_NUM) return; // no erased sector left
    tFlightRec* r = &queue[queue_num++];
    memset(r, 0, sizeof(tFlightRec));
    r->what = what;
    memcpy(r->data, data, len);
    r->check = flight_check(r);
}


void tFlightLog::take_events(void)
{
    while (event_next != event_store.next && queue_num < FLIGHT_QUEUE_NUM - 1) { // those that find no room come later
        tEvent e = event_store.event[event_next];
        uint32_t time = e.time_lo | ((uint32_t)e.time_hi << 16);
        time = (time > time_start) ? time - time_start : 0;
        e.time_lo = time;
        e.time_hi = time >> 16;
        put(FLIGHT_REC_EVENT, &e, sizeof(e));
        event_next = (event_next + 1) % EVENT_LOG_NUM;
    }
}


void tFlightLog::Second(tFlightSecond* const s)
{
    if (!num || (!running && !s->receivers)) return;
    if (!running) begin();

    s->gap = (gap_max_ms < 2550) ? gap_max_ms / 10 : 255;
    gap_max_ms = gap_ms;

    if (s->receivers) {
        if (up_s < UINT16_MAX) up_s++;
        lost_s = 0;
    } else {
        if (++lost_s > FLIGHT_END_S) {
            running = false;
            if (!written) flight--;
            if (!written || (pos >= FLIGHT_REC_NUM && !blank)) queue_num = 0; // these have no place
            return;
        }
        if (up_s < FLIGHT_MIN_S) return;
    }

    if (num < FLIGHT_SECTORS_FEW) { // the worse of two seconds
        held = !held;
        if (held) { hold = *s; return; }
        if (hold.rssi > s->rssi) s->rssi = hold.rssi;
        if (hold.rssi_rx > s->rssi_rx) s->rssi_rx = hold.rssi_rx;
        if (hold.lq < s->lq) s->lq = hold.lq;
        if (hold.lq_rx < s->lq_rx) s->lq_rx = hold.lq_rx;
        if (hold.gap > s->gap) s->gap = hold.gap;
        s->receivers &= hold.receivers;
    }

    uint32_t time_s = (millis32() / 100 - time_start) / 10;
    s->time_s = (time_s < UINT16_MAX) ? time_s : UINT16_MAX;
    take_events();
    put(FLIGHT_REC_SECOND, s, sizeof(tFlightSecond));
}


void tFlightLog::Do(bool may_erase)
{
    if (!num) return;
    if (queue_num && (written || up_s >= FLIGHT_MIN_S)) write_do(); else ahead_do(may_erase);
}


void tFlightLog::write_do(void)
{
    if (pos >= FLIGHT_REC_NUM) {
        if (!blank) { ahead_do(false); return; }
        tFlightRec r;
        r.what = FLIGHT_REC_HEAD;
        r.head.magic = FLIGHT_MAGIC;
        r.head.count = ++count;
        r.head.flight = flight;
        r.head.part = part++;
        r.head.version = VERSION;
        r.check = flight_check(&r);
        flight_flash_write((uint32_t)next * FLIGHT_SECTOR_LEN, &r, sizeof(r));
        next = SectorNext(next);
        blank--;
        pos = 1;
        written = started = true;
        return;
    }

    uint16_t sector = (next) ? next - 1 : num - 1;
    flight_flash_write((uint32_t)sector * FLIGHT_SECTOR_LEN + pos * sizeof(tFlightRec), &queue[0], sizeof(tFlightRec));
    pos++;
    queue_num--;
    memmove(&queue[0], &queue[1], queue_num * sizeof(tFlightRec));
}


// half of the sectors are kept erased for the next flight, the others hold the last ones
void tFlightLog::ahead_do(bool may_erase)
{
    if (blank >= num / 2) return;
    uint16_t sector = (next + blank) % num;

    uint32_t buf[64];
    for (uint8_t n = 0; n < 4; n++) {
        flight_flash_read((uint32_t)sector * FLIGHT_SECTOR_LEN + checked, buf, sizeof(buf));
        for (uint8_t i = 0; i < 64; i++) {
            if (buf[i] == UINT32_MAX) continue;
            checked = 0;
            uint32_t tnow_ms = millis32();
            if (!may_erase || running || gap_ms < FLIGHT_SILENCE_MS || tnow_ms - terase_ms < FLIGHT_ERASE_MS) return;
            flight_flash_erase(sector);
            terase_ms = tnow_ms;
            return; // and looks at it again
        }
        checked += sizeof(buf);
        if (checked < FLIGHT_SECTOR_LEN) continue;
        checked = 0;
        blank++;
        return;
    }
}


tFlightLog flight_log;


//-------------------------------------------------------
// As text, for the CLI
//-------------------------------------------------------

#define FLIGHT_SETTLE_NUM   2

// a flight in a line
class tFlightSum
{
  public:
    uint16_t flight; // 0: none

    void Start(uint16_t _flight) { memset((void*)this, 0, sizeof(*this)); flight = _flight; lq = 100; settle = FLIGHT_SETTLE_NUM; }

    void Add(const tFlightSecond* const s)
    {
        if (!s->receivers) { lost = true; return; }
        time_s = s->time_s;
        // how the link was in the last seconds before it went counts only when it came back: a flight ends with it lost
        if (lost) { while (last_num) take(&last[--last_num]); losses++; lost = false; settle = FLIGHT_SETTLE_NUM; }
        if (settle) { settle--; return; } // they tell of the time before the link too
        if (last_num == 2) { take(&last[0]); last[0] = last[1]; last_num = 1; }
        last[last_num++] = *s;
    }

    void Text(char* s)
    {
        s = event_put(s, "  ");
        s = event_putnum(s, flight);
        s = event_put(s, ": ");
        s = event_putnum(s, time_s);
        s = event_put(s, " s, at worst LQ ");
        s = event_putnum(s, lq);
        s = event_put(s, " %, RSSI -");
        s = event_putnum(s, rssi);
        s = event_put(s, " dBm, ");
        s = event_putnum(s, gap * 10);
        s = event_put(s, " ms without a frame, link lost ");
        s = event_putnum(s, losses);
        event_put(s, (losses == 1) ? " time" : " times");
    }

  private:
    void take(const tFlightSecond* const s)
    {
        if (s->lq < lq) lq = s->lq;
        if (s->lq_rx < lq) lq = s->lq_rx;
        if (s->rssi > rssi) rssi = s->rssi;
        if (s->rssi_rx > rssi) rssi = s->rssi_rx;
        if (s->gap > gap) gap = s->gap;
    }

    uint16_t time_s;
    uint16_t losses;
    uint8_t lq; // the worse of both ways
    uint8_t rssi;
    uint8_t gap;
    bool lost;
    tFlightSecond last[2];
    uint8_t last_num;
    uint8_t settle;
};


#define FLIGHT_COLUMNS  "s,rssi_ground,rssi_aircraft,lq_ground,lq_aircraft,snr_ground,power_dbm,mode,band,bytes_up,bytes_down,fresh,gap_ms,receivers"

char* flight_putfield(char* s, int32_t v)
{
    if (v < 0) { s = event_put(s, "-"); v = -v; }
    s = event_putnum(s, v);
    return event_put(s, ",");
}


// what is not known without a link stays empty
void flight_second_text(char* s, const tFlightSecond* const f)
{
    char name[8] = {}; // the names may fill what they are given
    bool up = f->receivers;
    s = flight_putfield(s, f->time_s);
    if (up && f->rssi) s = flight_putfield(s, -(int16_t)f->rssi); else s = event_put(s, ",");
    if (up && f->rssi_rx) s = flight_putfield(s, -(int16_t)f->rssi_rx); else s = event_put(s, ",");
    s = flight_putfield(s, (up) ? f->lq : 0);
    s = flight_putfield(s, (up) ? f->lq_rx : 0);
    if (up) s = flight_putfield(s, f->snr); else s = event_put(s, ",");
    s = flight_putfield(s, f->power_dbm);
    mode_str_to_strbuf(name, f->mode_band & 0x0F, 7);
    s = event_put(event_put(s, name), ",");
    memset(name, 0, sizeof(name));
    frequency_band_str_to_strbuf(name, f->mode_band >> 4, 7);
    s = event_put(event_put(s, name), ",");
    s = flight_putfield(s, f->up * 32);
    s = flight_putfield(s, f->down * 32);
    s = flight_putfield(s, f->fresh);
    s = flight_putfield(s, f->gap * 10);
    uint8_t n = 0;
    for (uint8_t r = f->receivers; r; r >>= 1) n += r & 1;
    event_putnum(s, n);
}


#endif // TX_FLIGHT_LOG_H
