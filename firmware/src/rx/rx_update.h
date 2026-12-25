//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// A new firmware for this receiver, over the link
//*******************************************************
// The tool's frames, common/update_frames.h, come as commands of the link. The image goes into the application slot that
// does not run, so whatever happens on the way the receiver has a whole firmware. All of the slot is erased at once: that
// stops the processor, and the link with it, for a second or two; writing takes a millisecond a time, and is done while
// the answer goes out.
// Before the new firmware is started it has to be one for this board and of this major version, and whole.
// After that this one and the one before take turns, UPDATE_LINK_MS each, until one of them hears the ground radio, and
// that one stays: without a link nobody could repair it, and the ground radio may be about to get the new firmware too,
// which the one before cannot hear when the frames have changed. A power cut on the way changes nothing.
// ESP32 family only: an ESP8266 has no second slot, and no way back.
#ifndef RX_UPDATE_H
#define RX_UPDATE_H
#pragma once


#include "../common/update_frames.h"


#define UPDATE_LINK_MS          60000
#define UPDATE_PIECES_MS        3000 // the pieces of a frame come that close together, also with losses in XLong
#define UPDATE_RESTART_MS       500 // after the ground radio knows
#define UPDATE_RESTART_TMO_MS   5000 // or without: the check of the image can cost the link

extern const char tlrs_marker[];


#ifdef ESP32

#include <nvs.h>
#include <esp_image_format.h>

class tRxUpdate
{
  public:
    void Start(void); // once, after the event log's
    void Do(bool radio_sends);

    void Put(const uint8_t* const data, uint8_t data_len);
    bool StatusDue(void) const { return status_due; }
    tUpdateStatus TakeStatus(void);
    void Arrived(uint8_t said); // the ground radio has a status, of that state

  private:
    void parse(void);
    void begin(uint32_t _size, const uint8_t* const _id);
    void write(uint32_t place, const uint8_t* const data, uint8_t data_len);
    void end(uint32_t _size);
    void go(void);
    void look_for_marker(const uint8_t* const data, uint8_t data_len);
    void over(uint8_t _state, uint8_t _error) { state = _state; error = _error; told = false; }
    void fail(uint8_t _error) { over(UPDATE_STATE_FAILED, _error); }
    void take_turns(void);
    uint64_t pair_load(void);
    void pair_store(uint64_t pair);

    bool status_due;

    uint8_t state;
    uint8_t error;
    const esp_partition_t* slot;
    uint32_t size;
    uint32_t next;
    uint8_t id[UPDATE_ID_LEN];
    uint8_t marker_len; // of the marker, what the image must have too: role, board and major version
    uint8_t marker_at; // how much of it came
    bool marker_seen;
    uint32_t tdone_ms;
    uint32_t ttold_ms;
    bool told; // that it is done, or failed

    uint8_t buf[2 * (sizeof(tUpdateFrame) + UPDATE_DATA_MAX + 2)];
    uint16_t len;
    uint32_t tpiece_ms; // when the frame that is not whole began

    uint64_t pair; // the firmware before and the new one, name_of() each, until one has heard the ground radio; 0: none
    uint32_t tturn_ms;
};


// of a firmware: the first bytes of its ELF's SHA256
uint32_t name_of(const esp_app_desc_t* const d)
{
    uint32_t name;
    memcpy(&name, d->app_elf_sha256, sizeof(name));
    return name;
}


void tRxUpdate::Start(void)
{
    status_due = false;
    state = UPDATE_STATE_READY;
    error = UPDATE_BAD_NONE;
    slot = esp_ota_get_next_update_partition(nullptr);
    if (!slot) state = UPDATE_STATE_NOT_HERE;
    size = next = 0;
    len = 0;

    uint8_t colons = 0;
    for (marker_len = 0; tlrs_marker[marker_len]; ) {
        char c = tlrs_marker[marker_len++];
        if (c == ':') colons++;
        if (c == '.' && colons == 3) break; // "TetherLRS:Rx:<board>:v2."
    }

    tturn_ms = millis32();
    pair = pair_load();
    if (!pair) return;
    uint32_t name = name_of(esp_ota_get_app_description());
    if (name != (uint32_t)pair && name != (uint32_t)(pair >> 32)) { pair_store(0); return; } // one came by cable meanwhile
    safe_start_hold = safe_start_is_new();
}


uint64_t tRxUpdate::pair_load(void)
{
    uint64_t v = 0;
    nvs_handle_t nvs;
    if (nvs_open("tlrs", NVS_READONLY, &nvs) != ESP_OK) return 0;
    if (nvs_get_u64(nvs, "update", &v) != ESP_OK) v = 0;
    nvs_close(nvs);
    return v;
}


void tRxUpdate::pair_store(uint64_t _pair)
{
    pair = _pair;
    nvs_handle_t nvs;
    if (nvs_open("tlrs", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_u64(nvs, "update", pair) == ESP_OK) nvs_commit(nvs);
    nvs_close(nvs);
}


tUpdateStatus tRxUpdate::TakeStatus(void)
{
    status_due = false;
    tUpdateStatus s = {};
    s.state = state;
    s.error = error;
    s.id = id[UPDATE_ID_LEN - 1];
    s.next = next;
    memcpy(s.running, esp_ota_get_app_description()->app_elf_sha256, sizeof(s.running));
    update_status_close(&s);
    return s;
}


void tRxUpdate::Arrived(uint8_t said)
{
    if (said < UPDATE_STATE_DONE || said != state || told) return;
    told = true;
    ttold_ms = millis32();
}


void tRxUpdate::Put(const uint8_t* const data, uint8_t data_len)
{
    if (len + data_len > (uint16_t)sizeof(buf)) len = 0; // cannot be, unless the frames are broken: they come again
    if (!len) tpiece_ms = millis32();
    memcpy(buf + len, data, data_len);
    len += data_len;
}


// each loop; radio_sends: nothing comes from the radio for some milliseconds, which is when the flash may be written
void tRxUpdate::Do(bool radio_sends)
{
    if (pair && state != UPDATE_STATE_DONE) take_turns();
    uint32_t tnow_ms = millis32();
    if (state == UPDATE_STATE_DONE && ((told && tnow_ms - ttold_ms >= UPDATE_RESTART_MS) || tnow_ms - tdone_ms >= UPDATE_RESTART_TMO_MS)) {
        esp_restart();
    }
    if (len && radio_sends) parse();
    if (!connected() || millis32() - tpiece_ms > UPDATE_PIECES_MS) len = 0; // the rest of it does not come any more
}


void tRxUpdate::parse(void)
{
    uint16_t pos = 0;
    while (len - pos >= (uint16_t)sizeof(tUpdateFrame)) {
        tUpdateFrame f;
        memcpy(&f, buf + pos, sizeof(f));
        uint16_t crc_pos = pos + sizeof(f) + f.len;
        if (f.start != UPDATE_START || f.what > UPDATE_GO || f.len > UPDATE_DATA_MAX) { pos++; continue; }
        if (crc_pos + 2 > len) break; // more of it is to come
        uint16_t crc = fmav_crc_calculate(buf + pos, sizeof(f) + f.len);
        if (memcmp(buf + crc_pos, &crc, 2)) { pos++; continue; }

        const uint8_t* data = buf + pos + sizeof(f);
        status_due = true;
        switch (f.what) {
        case UPDATE_ASK: if (state == UPDATE_STATE_FAILED && told) { over(UPDATE_STATE_READY, UPDATE_BAD_NONE); next = 0; } break;
        case UPDATE_BEGIN: if (f.len == UPDATE_ID_LEN) begin(f.value, data); break;
        case UPDATE_DATA: write(f.value, data, f.len); break;
        case UPDATE_END: end(f.value); break;
        case UPDATE_GO: go(); break;
        }
        pos = crc_pos + 2;
    }
    len -= pos;
    if (pos) tpiece_ms = millis32();
    memmove(buf, buf + pos, len);
}


void tRxUpdate::begin(uint32_t _size, const uint8_t* const _id)
{
    if (state == UPDATE_STATE_NOT_HERE || state == UPDATE_STATE_DONE) return;
    if ((state == UPDATE_STATE_WRITING || state == UPDATE_STATE_CHECKED) && size == _size && !memcmp(id, _id, UPDATE_ID_LEN)) return; // it goes on

    size = _size;
    next = 0;
    memcpy(id, _id, UPDATE_ID_LEN);
    marker_at = 0;
    marker_seen = false;
    error = UPDATE_BAD_NONE;
    if (!size || size > slot->size) { fail(UPDATE_BAD_SIZE); return; }

    for (uint32_t at = 0; at < size; at += 0x10000) { // a block at a time takes the least
        watchdog_refresh();
        uint32_t n = (slot->size - at < 0x10000) ? slot->size - at : 0x10000;
        if (esp_partition_erase_range(slot, at, n) != ESP_OK) { fail(UPDATE_BAD_FLASH); return; }
    }
    state = UPDATE_STATE_WRITING;
}


void tRxUpdate::write(uint32_t place, const uint8_t* const data, uint8_t data_len)
{
    if (state != UPDATE_STATE_WRITING || place != next || data_len > size - next) return; // the status tells what is wanted
    if (esp_partition_write(slot, next, data, data_len) != ESP_OK) { fail(UPDATE_BAD_FLASH); return; }
    look_for_marker(data, data_len);
    next += data_len;
}


void tRxUpdate::look_for_marker(const uint8_t* const data, uint8_t data_len)
{
    for (uint8_t i = 0; i < data_len && !marker_seen; i++) {
        if (data[i] != tlrs_marker[marker_at]) marker_at = 0; // its first letter comes only once in "TetherLRS"
        if (data[i] == tlrs_marker[marker_at]) marker_at++;
        marker_seen = (marker_at == marker_len);
    }
}


void tRxUpdate::end(uint32_t _size)
{
    if (state != UPDATE_STATE_WRITING || _size != size || next != size) return;
    if (!marker_seen) { fail(UPDATE_BAD_OTHER); return; }
    watchdog_refresh();
    const esp_partition_pos_t place = { slot->address, slot->size };
    esp_image_metadata_t info;
    if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &place, &info) != ESP_OK) { fail(UPDATE_BAD_DAMAGED); return; } // its SHA256
    over(UPDATE_STATE_CHECKED, UPDATE_BAD_NONE);
}


void tRxUpdate::go(void)
{
    if (state != UPDATE_STATE_CHECKED) return;
    esp_app_desc_t d;
    watchdog_refresh();
    if (esp_ota_get_partition_description(slot, &d) != ESP_OK) { fail(UPDATE_BAD_DAMAGED); return; }
    pair_store(((uint64_t)name_of(&d) << 32) | name_of(esp_ota_get_app_description()));
    if (esp_ota_set_boot_partition(slot) != ESP_OK) { pair_store(0); fail(UPDATE_BAD_DAMAGED); return; }
    over(UPDATE_STATE_DONE, UPDATE_BAD_NONE);
    tdone_ms = millis32();
}


void tRxUpdate::take_turns(void)
{
    if (bind.IsInBind()) { tturn_ms = millis32(); return; }
    bool is_new = safe_start_is_new();
    if (connected()) {
        pair_store(0);
        safe_start_good();
        event_log.Add(EVENT_UPDATE, (is_new) ? EVENT_UPDATE_GOOD : EVENT_UPDATE_WENT_BACK);
        return;
    }
    if (millis32() - tturn_ms < UPDATE_LINK_MS) return;
    if (is_new) esp_ota_mark_app_invalid_rollback_and_reboot(); // returns only where there is no other one

    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    esp_app_desc_t d;
    watchdog_refresh();
    if (!is_new && other && esp_ota_get_partition_description(other, &d) == ESP_OK && name_of(&d) == (uint32_t)(pair >> 32) &&
        esp_ota_set_boot_partition(other) == ESP_OK) {
        esp_restart();
    }
    pair_store(0);
}


#else

class tRxUpdate
{
  public:
    void Start(void) { status_due = false; }
    void Do(bool) {}
    void Put(const uint8_t* const, uint8_t) { status_due = true; }
    bool StatusDue(void) const { return status_due; }
    tUpdateStatus TakeStatus(void) { tUpdateStatus s = {}; status_due = false; update_status_close(&s); return s; } // not here
    void Arrived(uint8_t) {}

  private:
    bool status_due;
};

#endif


#endif // RX_UPDATE_H
