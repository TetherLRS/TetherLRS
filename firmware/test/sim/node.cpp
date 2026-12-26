//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: one radio. The firmware's own main file, on an ESP32 with two radio chips made of what is below
//*******************************************************
// -D SIM_TX is the ground radio, else the receiver. The chips are SX1280 (chip_sx1280.h), or LR1121 (chip_lr1121.h) with a
// board that has them. Time passes only where the firmware waits, talks to a chip or
// begins a loop; the interrupts come in there, as they would.

#ifdef SIM_TX
#include "../../src/tx/tx_main.cpp"
#else
#include "../../src/rx/rx_main.cpp"
#endif

#include <esp_timer.h>
#include <nvs.h>
#include <algorithm>
#include "sim.h"


#define LOOP_NS  50000 // of the main loop, beside what it waits for: an ESP8285 begins to send 55 to 110 us after the time


static tSimHost* H;

static bool in_isr;
static int irqs_off;

static double local_ns(int64_t t) { return (t - H->boot) * (1.0 + H->drift); }
static int64_t after_us(uint64_t us) { return H->now + (int64_t)(us * 1000.0 / (1.0 + H->drift)); }


//-------------------------------------------------------
// The radio chips
//-------------------------------------------------------

enum { CHIP_STANDBY, CHIP_FS, CHIP_TX, CHIP_RX };

struct tChip
{
    int mode;
    uint8_t packet_type, sf, tx_len, power;
    bool modulated; // set up since its reset
    bool implicit; // LoRa without a header
    double hz;
    uint16_t bw_khz; // LoRa's
    uint32_t fsk_sync;
    uint32_t irq, irq_mask, dio_mask;
    int64_t busy_until; // INT64_MAX: it hangs, only a reset helps
    bool dead; // not even that
    int64_t until; // the end of what it is doing
    bool tx_cut; // by its timeout
    tSimListen listen;
    tSimHeard heard;
    uint8_t buf[256];
    uint8_t reg[0x1000];
    bool li; // LoRa's long interleaving
    uint8_t pa;
    uint8_t said[260]; // the answer to a command that reads, for the next transaction
    int said_len;

    void (*isr)(void);
    bool isr_pending;

    bool selected;
    int num; // bytes of the transaction
    uint8_t cmd[300];
};

static tChip chip[SIM_RADIO_NUM];
static int air_seen;

#ifndef USE_SX2 // a board with one radio: the second is there, but nothing leads to it
  #define SX2_CS_IO  63
  #define SX2_RESET  63
  #define SX2_BUSY   63
  #define SX2_DIO    63
#endif
static const uint8_t pin_cs[SIM_RADIO_NUM] = { SPI_CS_IO, SX2_CS_IO };
static const uint8_t pin_reset[SIM_RADIO_NUM] = { SX_RESET, SX2_RESET };
static const uint8_t pin_busy[SIM_RADIO_NUM] = { SX_BUSY, SX2_BUSY };
static const uint8_t pin_dio[SIM_RADIO_NUM] = { SX_DIO, SX2_DIO };


static void chip_wakes(tChip* c); // what the kind of chip has after a reset
static void chip_command(int r); // a transaction is over
static uint8_t chip_answer(int r, int i); // the i-th byte of a transaction
extern const uint32_t CHIP_SENT, CHIP_HEARD, CHIP_TIMEOUT; // its interrupts


static bool chip_sends(const tChip* c) { return (c->mode == CHIP_TX && !c->tx_cut && H->now < c->until); }


static void chip_reset(tChip* c)
{
    if (chip_sends(c)) H->air_cut(H, c - chip);
    void (*isr)(void) = c->isr;
    bool dead = c->dead;
    memset((void*)c, 0, sizeof(tChip));
    c->isr = isr;
    c->dead = dead;
    if (dead) c->busy_until = INT64_MAX;
    c->until = INT64_MAX;
    chip_wakes(c);
}


static void chip_raise(tChip* c, uint32_t irq)
{
    bool was = (c->irq & c->dio_mask) != 0;
    c->irq |= irq & c->irq_mask;
    if (!was && (c->irq & c->dio_mask) && c->isr) c->isr_pending = true; // the edge
}


static void chip_look(int r) // for the next frame it will hear
{
    if (chip[r].mode == CHIP_RX) chip[r].until = H->air_next(H, r, &chip[r].listen);
}


static void chip_event(int r) // its time has come
{
    tChip* c = &chip[r];
    if (c->mode == CHIP_TX) {
        c->mode = CHIP_FS;
        c->until = INT64_MAX;
        chip_raise(c, (c->tx_cut) ? CHIP_TIMEOUT : CHIP_SENT);
        return;
    }
    if (H->air_heard(H, r, &c->listen, c->until, &c->heard)) { // an interrupt can have taken the time past it
        c->mode = CHIP_FS;
        c->until = INT64_MAX;
        memcpy(c->buf, c->heard.data, c->heard.len);
        chip_raise(c, CHIP_HEARD);
        return;
    }
    c->listen.since = H->now; // it had locked on that one
    chip_look(r);
}


static bool chip_hung(int r) { return chip[r].busy_until == INT64_MAX; }


#ifdef DEVICE_HAS_LR11xx
#include "chip_lr1121.h"
#else
#include "chip_sx1280.h"
#endif


void spiTransferBytesNL(spi_t*, const uint8_t* out, uint8_t* in, uint32_t len)
{
    sim_advance(700 + 450 * len);
    for (int r = 0; r < SIM_RADIO_NUM; r++) {
        tChip* c = &chip[r];
        if (!c->selected) continue;
        if (chip[r ^ 1].selected) H->fail(H, "both radios are selected");
        if (H->now < c->busy_until && !chip_hung(r)) H->fail(H, "the radio is spoken to while it is busy");
        for (uint32_t i = 0; i < len; i++) {
            if (c->num >= (int)sizeof(c->cmd)) H->fail(H, "a transfer without an end");
            c->cmd[c->num] = (out) ? out[i] : 0;
            uint8_t b = chip_answer(r, c->num++);
            if (in) in[i] = b;
        }
    }
}


//-------------------------------------------------------
// Pins
//-------------------------------------------------------

tFakeGpio GPIO;
tFakeSpi SPI;


void sim_pins(uint64_t mask, bool high)
{
    sim_advance(50);
    for (int r = 0; r < SIM_RADIO_NUM; r++) {
        tChip* c = &chip[r];
        if (mask & (1ULL << pin_cs[r])) {
            if (high && c->selected && c->num && !chip_hung(r)) {
                bool sends = chip_sends(c);
                int64_t until = c->until;
                chip_command(r);
                if (sends && (c->mode != CHIP_TX || c->until != until)) H->air_cut(H, r);
            }
            c->selected = !high;
            c->num = 0;
        }
        if ((mask & (1ULL << pin_reset[r])) && !high) chip_reset(c);
    }
}


void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t pin, uint8_t v) { sim_pins(1ULL << pin, v); }


int digitalRead(uint8_t pin)
{
    sim_advance(100);
    for (int r = 0; r < SIM_RADIO_NUM; r++) if (pin == pin_busy[r]) return (H->now < chip[r].busy_until);
    return HIGH; // the button is not pressed
}


void attachInterrupt(uint8_t pin, void (*isr)(void), int)
{
    for (int r = 0; r < SIM_RADIO_NUM; r++) if (pin == pin_dio[r]) chip[r].isr = isr;
}


void detachInterrupt(uint8_t pin)
{
    for (int r = 0; r < SIM_RADIO_NUM; r++) if (pin == pin_dio[r]) { chip[r].isr = nullptr; chip[r].isr_pending = false; }
}


//-------------------------------------------------------
// Time and interrupts
//-------------------------------------------------------

struct tFakeEspTimer
{
    void (*callback)(void*);
    void* arg;
    int64_t due;
    int64_t period_us; // 0: once
};

static tFakeEspTimer timers[2];
static int timer_num;
static void (*tick_isr)(void);
static int64_t watchdog_at = INT64_MAX;
static int64_t task_at = INT64_MAX; // the display's task is done
static void task_do(void);


static void isr_do(void (*isr)(void))
{
    in_isr = true;
    H->now += 2000;
    isr();
    in_isr = false;
}


static bool isr_next(void) // one interrupt that is due
{
    for (int r = 0; r < SIM_RADIO_NUM; r++) {
        if (chip[r].isr_pending) { chip[r].isr_pending = false; isr_do(chip[r].isr); return true; }
    }
    for (int i = 0; i < timer_num; i++) {
        tFakeEspTimer* t = &timers[i];
        if (t->due > H->now) continue;
        t->due = (t->period_us) ? t->due + (int64_t)(t->period_us * 1000.0 / (1.0 + H->drift)) : INT64_MAX;
        in_isr = true;
        H->now += 2000;
        t->callback(t->arg);
        in_isr = false;
        return true;
    }
    return false;
}


void sim_advance(int64_t ns)
{
    int64_t target = H->now + ns;
    for (;;) {
        if (H->air_num != air_seen) { air_seen = H->air_num; chip_look(0); chip_look(1); }
        if (!in_isr && !irqs_off && isr_next()) continue;

        int64_t stop = std::min(target, H->limit);
        for (int r = 0; r < SIM_RADIO_NUM; r++) stop = std::min(stop, chip[r].until);
        if (!in_isr && !irqs_off) for (int i = 0; i < timer_num; i++) stop = std::min(stop, timers[i].due);
        if (stop > H->now) H->now = stop;

        bool any = false;
        for (int r = 0; r < SIM_RADIO_NUM; r++) if (chip[r].until <= H->now) { chip_event(r); any = true; }
        if (any) continue;
        if (H->now >= task_at && !in_isr) task_do();
        if (H->now > watchdog_at) { H->fail(H, "the watchdog had to restart it"); watchdog_at = INT64_MAX; }
        if (H->now >= H->limit) { H->yield(H); continue; }
        if (H->now >= target) return;
    }
}


void sim_irq_off(void) { irqs_off++; }
void sim_irq_on(void) { if (!--irqs_off) sim_advance(0); }

unsigned long micros(void) { sim_advance(100); return (uint32_t)(int64_t)(local_ns(H->now) / 1000); }
int64_t esp_timer_get_time(void) { sim_advance(100); return local_ns(H->now) / 1000; }
unsigned long millis(void) { return micros() / 1000; }
void delayMicroseconds(uint32_t us) { sim_advance(after_us(us) - H->now); }
void delay(uint32_t ms) { sim_advance(after_us(ms * 1000ULL) - H->now); }

static void tick_callback(void*) { tick_isr(); }

hw_timer_t* timerBegin(uint8_t, uint16_t divider, bool) { if (divider != 80) H->fail(H, "timer divider"); return nullptr; }
void timerAttachInterrupt(hw_timer_t*, void (*isr)(void), bool) { tick_isr = isr; }
void timerAlarmWrite(hw_timer_t*, uint64_t us, bool) { timers[0] = { tick_callback, nullptr, INT64_MAX, (int64_t)us }; }
void timerAlarmEnable(hw_timer_t*) { timers[0].due = after_us(timers[0].period_us); timer_num = 1; }

esp_err_t esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* t)
{
    timers[timer_num] = { args->callback, args->arg, INT64_MAX, 0 };
    *t = &timers[timer_num++];
    return ESP_OK;
}

esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t us)
{
    if (t->due != INT64_MAX) return -1; // as the IDF does, it runs already
    t->due = after_us(us);
    return ESP_OK;
}

esp_err_t esp_timer_stop(esp_timer_handle_t t) { t->due = INT64_MAX; return ESP_OK; }


//-------------------------------------------------------
// Display: an SSD1306 on I2C, and the task on the other core that feeds it
//-------------------------------------------------------
#ifdef SIM_TX

#include <Wire.h>

TwoWire Wire;

static struct {
    bool gone; // it does not answer, and starts anew when it does again
    bool on, pump;
    uint8_t mode, row, col;
    uint8_t ram[8][128];
    int bytes; // of dots, it got
    uint8_t keys;
} screen = { false, false, false, 0x02 };

struct tFakeTask { void (*f)(void*); void* arg; };
static tFakeTask task;
static bool in_task, task_given;
struct tTaskWaits {};

BaseType_t xTaskCreatePinnedToCore(void (*f)(void*), const char*, uint32_t, void* arg, int, TaskHandle_t* t, int)
{
    if (task.f) H->fail(H, "a second task for the display");
    task = { f, arg };
    *t = &task;
    return pdPASS;
}

// what the task does takes the other core's time: it is done, all at once, when it would be over. Till then what it was
// given must stay
void xTaskNotifyGive(TaskHandle_t) { task_at = after_us(3000); }

uint32_t ulTaskNotifyTake(int, uint32_t) { if (task_given) throw tTaskWaits(); task_given = true; return 1; }

static void task_do(void)
{
    task_at = INT64_MAX;
    in_task = true;
    task_given = false;
    try { task.f(task.arg); } catch (tTaskWaits&) {}
    in_task = false;
}


static void screen_command(const uint8_t* c, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t arg = (i + 1 < len) ? c[i + 1] : 0;
        switch (c[i]) {
        case 0x00 ... 0x0F: screen.col = (screen.col & 0x70) | c[i]; break;
        case 0x10 ... 0x17: screen.col = (screen.col & 0x0F) | (c[i] & 0x07) << 4; break;
        case 0x20: screen.mode = arg; i++; break;
        case 0x8D: screen.pump = (arg == 0x14); i++; break;
        case 0xB0 ... 0xB7: screen.row = c[i] & 0x07; break;
        case 0xAE: case 0xAF: screen.on = c[i] & 0x01; break;
        case 0x81: case 0xA8: case 0xD3: case 0xD5: case 0xD9: case 0xDA: case 0xDB: i++; break;
        case 0x2E: case 0x40: case 0xA1: case 0xA4: case 0xA6: case 0xC8: break;
        default: H->fail(H, "display command the simulation does not know");
        }
    }
}


uint8_t TwoWire::endTransmission(bool)
{
    if (!in_task) sim_advance((num + 1) * 9 * 1000000000LL / hz);
    if (adr != 0x3C || screen.gone) return 2;
    if (buf[0] == 0x00) screen_command(buf + 1, num - 1);
    if (buf[0] == 0x40) for (size_t i = 1; i < num; i++) {
        screen.ram[screen.row][screen.col++] = buf[i];
        screen.bytes++;
        if (screen.col < 128) continue;
        screen.col = 0;
        if (screen.mode != 0x02) screen.row = (screen.row + 1) % 8;
    }
    return 0;
}


uint8_t fiveway_read(void) { sim_advance(50000); return screen.keys; }

#else
static void task_do(void) {}
#endif


//-------------------------------------------------------
// Serial port
//-------------------------------------------------------

HardwareSerial Serial(0), Serial1(1), Serial2(2);
HWCDC USBSerial;


void HardwareSerial::begin(uint32_t baud, uint32_t config, int, int)
{
    if (config != SERIAL_8N1) H->fail(H, "serial format the simulation does not know");
    rate = baud;
    started = true;
    fifo_in = fifo_out = 0;
    error = false;
    line_free = H->now;
    tx_free = std::max(tx_free, H->now);
    tSimByte b;
    while (H->uart_in(H, line_i, &b) && b.t < H->now) line_i++; // came while nobody listened
}


void HardwareSerial::updateBaudRate(uint32_t baud) { rx_poll(); rate = baud; line_free = H->now; }


// the line's level, which is high between two bytes; i is a byte not after t
static bool line_level(uint32_t i, int64_t t)
{
    tSimByte b, next;
    while (H->uart_in(H, i + 1, &next) && next.t <= t) i++;
    if (!H->uart_in(H, i, &b) || t < b.t) return true;
    int bit = (t - b.t) * b.baud / 1000000000LL;
    return (bit == 0) ? false : (bit > 8) ? true : (b.c >> (bit - 1)) & 1;
}


// the receiver at its own speed on whatever speed the line has: a start bit is a falling edge, each bit is taken in
// its middle, a low stop bit is a framing error
void HardwareSerial::rx_poll(void)
{
    if (port || !started) return;
    int64_t bit_ns = 1000000000LL / rate;
    tSimByte b;

    while (H->uart_in(H, line_i, &b)) {
        int64_t from_ns = 1000000000LL / b.baud;
        if (b.t + 10 * from_ns <= line_free) { line_i++; continue; }

        int64_t start = -1; // the first falling edge from line_free on, in this byte
        for (int k = 0; k <= 8 && start < 0; k++) {
            int64_t edge = b.t + k * from_ns;
            bool before = (k == 0) ? true : (k == 1) ? false : (b.c >> (k - 2)) & 1;
            bool after = (k == 0) ? false : (b.c >> (k - 1)) & 1;
            if (before && !after && edge >= line_free) start = edge;
        }
        if (start < 0) { line_i++; continue; }

        int64_t stop = start + 9 * bit_ns + bit_ns / 2;
        if (stop > H->now) return; // still coming
        if (line_level(line_i, start + bit_ns / 2)) { line_free = start + bit_ns / 2; continue; } // a spike, no start bit
        line_free = stop;
        uint8_t c = 0;
        for (int k = 0; k < 8; k++) if (line_level(line_i, start + (k + 1) * bit_ns + bit_ns / 2)) c |= 1 << k;
        if (!line_level(line_i, stop)) error = true;
        if (fifo_in - fifo_out < rx_size) fifo[fifo_in++ % sizeof(fifo)] = c;
    }
}


int HardwareSerial::available(void) { sim_advance(300); rx_poll(); return fifo_in - fifo_out; }
int HardwareSerial::read(void) { uint8_t c; return (read(&c, 1)) ? c : -1; }

size_t HardwareSerial::read(uint8_t* buf, size_t len)
{
    size_t n = 0;
    if (available()) while (n < len && fifo_in != fifo_out) buf[n++] = fifo[fifo_out++ % sizeof(fifo)];
    sim_advance(50 * n);
    return n;
}


int HardwareSerial::availableForWrite(void)
{
    sim_advance(300);
    if (tx_free <= H->now) return 128;
    int queued = ((tx_free - H->now) * rate / 1000000000LL + 9) / 10;
    return (queued < 128) ? 128 - queued : 0;
}


size_t HardwareSerial::write(const uint8_t* buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        while (!availableForWrite()) {}
        int64_t t = std::max(tx_free, H->now);
        if (!port) H->uart_out(H, buf[i], t, rate);
        tx_free = t + 10000000000LL / rate;
    }
    return len;
}


//-------------------------------------------------------
// The rest of the ESP32
//-------------------------------------------------------

extern "C" uint8_t __start_rtcnoinit[], __stop_rtcnoinit[];

esp_reset_reason_t esp_reset_reason(void) { return (esp_reset_reason_t)H->reset_reason; }
void esp_restart(void) { H->restart = true; for (;;) H->yield(H); }
uint32_t esp_random(void) { return H->random(H); }
void esp_efuse_mac_get_default(uint8_t* mac) { memcpy(mac, H->mac, 6); }
void esp_task_wdt_add(void*) { esp_task_wdt_reset(); }
void esp_task_wdt_reset(void) { watchdog_at = H->now + 5000000000LL; }

esp_err_t nvs_open(const char*, int mode, nvs_handle_t* h) { *h = 1; return (mode == NVS_READWRITE || H->nvs_len) ? ESP_OK : -1; }

esp_err_t nvs_get_blob(nvs_handle_t, const char*, void* data, size_t* len)
{
    if ((int)*len < H->nvs_len) return -1;
    *len = H->nvs_len;
    memcpy(data, H->nvs, H->nvs_len);
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void* data, size_t len)
{
    if (len > sizeof(H->nvs)) { H->fail(H, "setup too long"); return -1; }
    memcpy(H->nvs, data, len);
    H->nvs_len = len;
    delay(20);
    return ESP_OK;
}


esp_err_t nvs_get_u64(nvs_handle_t, const char*, uint64_t* v) { if (!H->nvs_update) return -1; *v = H->nvs_update; return ESP_OK; }
esp_err_t nvs_set_u64(nvs_handle_t, const char*, uint64_t v) { H->nvs_update = v; delay(1); return ESP_OK; }


//-------------------------------------------------------
// Flash with two firmwares. An image is whole when its last 4 bytes are the sum of the others
//-------------------------------------------------------

#include "fake/esp_image_format.h"

static const esp_partition_t slots[2] = { { 0, SIM_SLOT_SIZE }, { 1, SIM_SLOT_SIZE } };
static const esp_partition_t spare = { 2, SIM_SPARE_SIZE }; // of the file system nobody uses

static void flash_busy(int64_t us) { sim_irq_off(); H->now += us * 1000; sim_irq_on(); } // the processor stands still

const esp_partition_t* esp_ota_get_running_partition(void) { return &slots[H->slot_running]; }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return &slots[1 - H->slot_running]; }

const esp_app_desc_t* esp_ota_get_app_description(void)
{
    static esp_app_desc_t d;
    memcpy(d.app_elf_sha256, H->slot[H->slot_running] + SIM_ID_AT, 32);
    return &d;
}

esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* d)
{
    memcpy(d->app_elf_sha256, H->slot[p->address] + SIM_ID_AT, 32);
    return ESP_OK;
}

esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) { *s = (esp_ota_img_states_t)H->slot_state[p->address]; return ESP_OK; }

const esp_partition_t* esp_partition_find_first(esp_partition_type_t, esp_partition_subtype_t, const char*) { return &spare; }

esp_err_t esp_partition_read(const esp_partition_t* p, size_t at, void* data, size_t len)
{
    if (at + len > p->size) return -1;
    memcpy(data, ((p == &spare) ? H->spare : H->slot[p->address]) + at, len);
    H->now += 20000 + len * 50;
    return ESP_OK;
}

esp_err_t esp_partition_erase_range(const esp_partition_t* p, size_t at, size_t len)
{
    if (at % 4096 || len % 4096 || at + len > p->size) return -1;
    if (p == &spare) {
        memset(H->spare + at, 0xFF, len);
        H->spare_erased += len / 4096;
        for (; len; len -= 4096) flash_busy(60000);
        return ESP_OK;
    }
    if ((int)p->address == H->slot_running) H->fail(H, "it erases the firmware it runs");
    memset(H->slot[p->address] + at, 0xFF, len);
    for (; len; len -= std::min<size_t>(len, 65536)) flash_busy(900000); // slow, so that a small image takes as long as a real one

    return ESP_OK;
}

esp_err_t esp_partition_write(const esp_partition_t* p, size_t at, const void* data, size_t len)
{
    if (at + len > p->size) return -1;
    if (p == &spare) {
        for (size_t i = 0; i < len; i++) {
            if (H->spare[at + i] != 0xFF) H->fail(H, "it writes where it did not erase");
            H->spare[at + i] = ((const uint8_t*)data)[i];
        }
        flash_busy(300);
        return ESP_OK;
    }
    for (size_t i = 0; i < len; i++) H->slot[p->address][at + i] &= ((const uint8_t*)data)[i]; // as flash does
    flash_busy(1000);
    return ESP_OK;
}

esp_err_t esp_image_verify(esp_image_load_mode_t, const esp_partition_pos_t* part, esp_image_metadata_t*)
{
    const uint8_t* d = H->slot[part->offset];
    int len = SIM_SLOT_SIZE; // up to where nothing was written: an image does not end like that
    while (len > 0 && d[len - 1] == 0xFF) len--;
    len -= 4;
    uint32_t sum = 0, want;
    if (len < 0) return -1;
    for (int i = 0; i < len; i++) sum = sum * 31 + d[i];
    memcpy(&want, d + len, 4);
    flash_busy(100000);
    return (sum == want) ? ESP_OK : -1;
}

esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p)
{
    const esp_partition_pos_t place = { p->address, p->size };
    if (esp_image_verify(ESP_IMAGE_VERIFY, &place, nullptr) != ESP_OK) return -1;
    H->slot_boot = p->address;
    H->slot_state[p->address] = ESP_OTA_IMG_NEW;
    return ESP_OK;
}

esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { flash_busy(50000); H->slot_state[H->slot_running] = ESP_OTA_IMG_VALID; return ESP_OK; }

esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void)
{
    H->slot_state[H->slot_running] = ESP_OTA_IMG_INVALID;
    H->slot_boot = 1 - H->slot_running;
    esp_restart();
    return ESP_OK;
}


//-------------------------------------------------------
// For the world
//-------------------------------------------------------

static void node_start(tSimHost* h)
{
    H = h;
    size_t rtc_len = __stop_rtcnoinit - __start_rtcnoinit;
    if (rtc_len > sizeof(h->rtc)) h->fail(h, "RTC memory");
    if (h->rtc_valid) memcpy(__start_rtcnoinit, h->rtc, rtc_len);
    else for (size_t i = 0; i < rtc_len; i++) __start_rtcnoinit[i] = h->random(h); // whatever the power up left there
    chip_reset(&chip[0]);
    chip_reset(&chip[1]);
    setup();
}


#ifndef SIM_TX
static bool tells_nothing; // the ground radio asks for its setup, and never gets it
#endif

static void node_loop(void)
{
    sim_advance(LOOP_NS);
#ifndef SIM_TX
    if (tells_nothing) link_task = LINK_TASK_NONE;
#endif
    loop();
}

static void node_rtc_save(void) { memcpy(H->rtc, __start_rtcnoinit, __stop_rtcnoinit - __start_rtcnoinit); }

static void node_store(void) { doParamsStore = true; }


static bool node_set(const char* name, const char* value)
{
    if (!strcmp(name, "most power")) { Setup.Tx[0].Power = Setup.Rx.Power = RFPOWER_LIST_NUM - 1; return true; }
    if (!strcmp(name, "power level")) { Setup.Tx[0].Power = Setup.Rx.Power = std::min<int>(atoi(value), RFPOWER_LIST_NUM - 1); return true; }
    tParams p;
    uint8_t idx;
    char s[PARAM_OPTION_LEN];
    if (!p.Find(&idx, name)) return false;
    if (param_table[idx].kind == PARAM_PHRASE) { memcpy(p.Value(idx), value, 6); return true; }
    for (uint8_t i = 0; p.Option(s, idx, i, PARAM_TEXT_PLAIN); i++) {
        if (!strcmp(s, value)) { *p.Value(idx) = i; return true; } // also what this board does not allow
    }
    return false;
}


static int node_get(const char* what, int i)
{
    if (!strcmp(what, "connected")) return connected();
    if (!strcmp(what, "net")) return Config.Net;
    if (!strcmp(what, "param")) { // the i-th of the settings of both ends, -1: there are no more
        tParams p;
        for (uint8_t k = 0; k < PARAMS_NUM; k++) if (param_table[k].kind != PARAM_PHRASE && !p.IsTx(k) && !p.IsRx(k) && !i--) return *p.Value(k);
        return -1;
    }
    if (!strcmp(what, "lq_serial")) return stats.GetLQ_serial();
    if (!strcmp(what, "next_khz")) { tFhss f = fhss; f.HopToNext(); return f.CurrKHz(i); } // no radio outside knows it, an attacker of the tests does
    if (!strcmp(what, "time_ms")) return fhss.Time_ms(); // on the link's clock
    if (!strcmp(what, "channels")) return fhss.Cnt(ANTENNA_1);
    if (!strcmp(what, "channel_khz")) return fhss.KHz(ANTENNA_1, i);
    if (!strcmp(what, "bind")) return bind.IsInBind();
    if (!strcmp(what, "phrase")) { int sum = 0; for (char c : Setup.Common[Config.ConfigId].BindPhrase) sum = 31 * sum + c; return sum; }
    if (!strcmp(what, "sync_word")) return Config.FrameSyncWord;
    if (!strcmp(what, "mode")) return Config.Mode;
    if (!strcmp(what, "stored")) { // what it has now would be there after its power went
        static tSetup s;
        tSetupMetaData meta = SetupMetaData;
        s = Setup;
        setup_reload();
        bool same = !memcmp(s.Common, Setup.Common, sizeof(s.Common)) && !memcmp(s.Tx, Setup.Tx, sizeof(s.Tx));
        Setup = s;
        SetupMetaData = meta;
        return same;
    }
    if (!strcmp(what, "can_mode")) return (SetupMetaData.Mode_allowed_mask >> i) & 1;
    if (!strcmp(what, "band")) return Config.FrequencyBand;
    if (!strcmp(what, "band2")) return Config.Band2;
    if (!strcmp(what, "move")) return link_move.planned;
    if (!strcmp(what, "scheme")) return Config.RadioScheme;
#ifndef SIM_TX
    if (!strcmp(what, "data_up")) return rx_link_data_up(); // what the autopilot's flow control goes by
    if (!strcmp(what, "data_max")) return rx_link_data_max();
#endif
    if (!strcmp(what, "serial_in")) return (uartb_rxwrite - uartb_rxread) & (UARTB_RXBUFSIZE - 1);
    if (!strcmp(what, "cycle_ms")) return Config.frame_rate_ms;
    if (!strcmp(what, "lq")) return stats.valid_frames_received.GetLQ();
    if (!strcmp(what, "rssi")) return stats.GetLastRssi();
    if (!strcmp(what, "power")) return radios_power_dbm();
    if (!strcmp(what, "starts")) return event_store.starts;
    if (!strcmp(what, "stream_asked")) return stream.asked_num;
    if (!strcmp(what, "stream_spoil")) { uint8_t b[24]; for (auto& c : b) c = H->random(H); stream.Put(0, b, sizeof(b)); return 1; }
    if (!strcmp(what, "slot_running")) return H->slot_running;
    if (!strcmp(what, "sends_next")) return link_state == LINK_STATE_TRANSMIT_SEND; // all is made, it waits for the frame's time
    if (!strcmp(what, "stands_still")) { H->now += i * 1000000LL; return 1; } // for so many ms
    if (!strcmp(what, "comes_again")) { // the next channel, after so many cycles more
        auto f = fhss;
        f.SetCycle(fhss.Cycle() + 1);
        for (int k = 1; k < 1000; k++) if (f.Fits(ANTENNA_1, f.Cycle() + k)) return k;
        return 0;
    }
    if (!strcmp(what, "taken")) { // the cycle's frame, and its time is not over
#ifdef DEVICE_IS_RECEIVER
        return cycle_taken && lq_serial_counted;
#endif
        return 1;
    }
    if (!strcmp(what, "clock_ahead")) { fhss.SetCycle(fhss.Cycle() + i); return 1; } // the link's, by so many cycles
    if (!strcmp(what, "radio_well")) { chip[i].dead = false; return 1; } // at its next reset
#ifndef SIM_TX
    if (!strcmp(what, "tells_nothing")) return tells_nothing = i;
#endif
    if (!strcmp(what, "radio_restarts")) { chip_reset(&chip[i]); return 1; } // by itself, the firmware does not know
    if (!strcmp(what, "radio_hangs") || !strcmp(what, "radio_dead")) { // from here on
        if (chip_sends(&chip[i])) H->air_cut(H, i);
        chip[i].mode = CHIP_STANDBY;
        chip[i].until = chip[i].busy_until = INT64_MAX;
        chip[i].dead = !strcmp(what, "radio_dead");
        return 1;
    }
#ifdef SIM_TX
    if (!strcmp(what, "pstore")) { tasks.Set(TASK_PARAM_STORE); return 1; } // as the display does
    if (!strcmp(what, "reload")) { tasks.Set(TASK_PARAM_RELOAD); return 1; }
    if (!strcmp(what, "keys")) { screen.keys = i; return 1; }
    if (!strcmp(what, "screen")) return screen.ram[i / 128][i % 128];
    if (!strcmp(what, "screen_on")) return screen.on && screen.pump && screen.mode == 0x02;
    if (!strcmp(what, "screen_bytes")) return screen.bytes;
    if (!strcmp(what, "screen_gone")) {
        screen.gone = i;
        screen.on = screen.pump = false;
        for (auto& row : screen.ram) for (auto& c : row) c = H->random(H);
        return 1;
    }
    if (!strcmp(what, "baud")) return Serials.baud;
    if (!strcmp(what, "slot")) return slot_connected(i);
    if (!strcmp(what, "net_hidden")) return net.Hidden(i);
    if (!strcmp(what, "net_via")) return net.Via(i);
    if (!strcmp(what, "net_direct")) return net.Direct(i);
    if (!strcmp(what, "swapped")) { int n = 0; for (int k = 0; k < fhss.Cnt(ANTENNA_1); k++) n += channel_watch.Swapped(0, k); return n; }
    if (!strcmp(what, "turn_min")) return cycle_times.turn_min_us;
    if (!strcmp(what, "turn_max")) return cycle_times.turn_max_us;
    if (!strcmp(what, "slot_lq")) return rxslot[i].lq.GetLQ();
    if (!strcmp(what, "setup_of")) return rxslot[i].setup_known;
    if (!strcmp(what, "setup")) return connected_and_rx_setup_available();
    if (!strcmp(what, "lanes")) return tx_bond_lanes();
    if (!strcmp(what, "start_bind")) { bind.Start(i); return 1; }
    if (!strcmp(what, "storing")) return setup_storing();
    if (!strcmp(what, "set_mode")) { // as who changes it by hand
        uint8_t res = params.Set(PARAM_OF(Common[0].Mode), i);
        if (res == PARAM_CHANGED) tasks.Set(TASK_RX_PARAM_SET);
        return res != PARAM_REFUSED;
    }
    if (!strcmp(what, "state")) return rxslot[i].connect_state;
    if (!strcmp(what, "task")) return link_task | (link_task_slot << 4);
#else
    if (!strcmp(what, "start_bind")) { bind.Start(); return 1; }
    if (!strcmp(what, "net_level")) return net.level[i];
    if (!strcmp(what, "net_repeated")) return net.repeated;
#endif
    if (!strcmp(what, "listens_first")) return transmit_listens_first(ANTENNA_1);
#ifndef SIM_TX
    if (!strcmp(what, "state")) return connect_state;
    if (!strcmp(what, "task")) return link_task;
#endif
    H->fail(H, what);
    return -1;
}


static void node_text(const char* what, char* s, int len)
{
    s[0] = '\0';
#ifdef SIM_TX
    if (!strcmp(what, "mode")) snprintf(s, len, "%d", Config.Mode);
#endif
}


extern "C" __attribute__((visibility("default"))) const tSimNode* sim_node(void)
{
    static const tSimNode node = { node_start, node_loop, node_rtc_save, node_set, node_store, node_get, node_text };
    return &node;
}
