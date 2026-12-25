//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: one radio. The firmware's own main file, on an ESP32 with two SX1280 made of what is below
//*******************************************************
// -D SIM_TX is the ground radio, else the receiver. Time passes only where the firmware waits, talks to a chip or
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


#define LOOP_NS  5000 // of the main loop, beside what it waits for


static tSimHost* H;

static bool in_isr;
static int irqs_off;

static double local_ns(int64_t t) { return (t - H->boot) * (1.0 + H->drift); }
static int64_t after_us(uint64_t us) { return H->now + (int64_t)(us * 1000.0 / (1.0 + H->drift)); }


//-------------------------------------------------------
// SX1280
//-------------------------------------------------------

enum { CHIP_STANDBY, CHIP_FS, CHIP_TX, CHIP_RX };

struct tChip
{
    int mode;
    uint8_t packet_type, sf, tx_len, power;
    bool modulated; // set up since its reset
    bool implicit; // LoRa without a header
    double hz;
    uint16_t irq, irq_mask, dio_mask;
    int64_t busy_until; // INT64_MAX: it hangs, only a reset helps
    bool dead; // not even that
    int64_t until; // the end of what it is doing
    bool tx_cut; // by its timeout
    tSimListen listen;
    tSimHeard heard;
    uint8_t buf[256];
    uint8_t reg[0x1000];

    void (*isr)(void);
    bool isr_pending;

    bool selected;
    int num; // bytes of the transaction
    uint8_t cmd[300];
};

static tChip chip[SIM_RADIO_NUM];
static int air_seen;

static const uint8_t pin_cs[SIM_RADIO_NUM] = { SPI_CS_IO, SX2_CS_IO };
static const uint8_t pin_reset[SIM_RADIO_NUM] = { SX_RESET, SX2_RESET };
static const uint8_t pin_busy[SIM_RADIO_NUM] = { SX_BUSY, SX2_BUSY };
static const uint8_t pin_dio[SIM_RADIO_NUM] = { SX_DIO, SX2_DIO };


static void chip_reset(tChip* c)
{
    void (*isr)(void) = c->isr;
    bool dead = c->dead;
    memset((void*)c, 0, sizeof(tChip));
    c->isr = isr;
    c->dead = dead;
    if (dead) c->busy_until = INT64_MAX;
    c->until = INT64_MAX;
    c->reg[SX1280_REG_FIRMWARE_VERSION_MSB] = 0xA9; // as the SX1280 has it
    c->reg[SX1280_REG_FIRMWARE_VERSION_MSB + 1] = 0xB5;
}


static void chip_raise(tChip* c, uint16_t irq)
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
        chip_raise(c, (c->tx_cut) ? SX1280_IRQ_RX_TX_TIMEOUT : SX1280_IRQ_TX_DONE);
        return;
    }
    if (H->air_heard(H, r, &c->listen, c->until, &c->heard)) { // an interrupt can have taken the time past it
        c->mode = CHIP_FS;
        c->until = INT64_MAX;
        memcpy(c->buf, c->heard.data, c->heard.len);
        chip_raise(c, SX1280_IRQ_RX_DONE);
        return;
    }
    c->listen.since = H->now; // it had locked on that one
    chip_look(r);
}


static uint32_t chip_sync(const tChip* c) // of FLRC
{
    const uint8_t* r = &c->reg[SX1280_REG_FLRC_SyncWordAddress1];
    return (SIM_IS_LORA(c->sf)) ? 0 : (uint32_t)r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3];
}


static void chip_command(int r)
{
    tChip* c = &chip[r];
    const uint8_t* d = &c->cmd[1];
    int num = c->num - 1;
    int busy_ns = 1000;

    // started over by itself and set to nothing: it sends and hears what nobody here knows
    if (!c->modulated && (c->cmd[0] == SX1280_CMD_SET_TX || c->cmd[0] == SX1280_CMD_SET_RX)) { c->busy_until = H->now + 60000; return; }

    switch (c->cmd[0]) {
    case SX1280_CMD_SET_STANDBY: c->mode = CHIP_STANDBY; c->until = INT64_MAX; break;
    case SX1280_CMD_SET_FS: c->mode = CHIP_FS; c->until = INT64_MAX; busy_ns = 50000; break;
    case SX1280_CMD_SET_PACKET_TYPE: c->packet_type = d[0]; break;
    case SX1280_CMD_SET_RF_FREQUENCY: c->hz = ((d[0] << 16) | (d[1] << 8) | d[2]) * (52e6 / (1 << 18)); break;
    case SX1280_CMD_SET_TX_PARAMS: c->power = d[0]; break;
    case SX1280_CMD_SET_PACKET_PARAMS:
        c->tx_len = (c->packet_type == SX1280_PACKET_TYPE_LORA) ? d[2] : d[4];
        c->implicit = (c->packet_type == SX1280_PACKET_TYPE_LORA && d[1] == SX1280_LORA_HEADER_IMPLICIT);
        break;
    case SX1280_CMD_SET_MODULATION_PARAMS:
        c->modulated = true;
        c->sf = (c->packet_type == SX1280_PACKET_TYPE_LORA) ? d[0] >> 4 : (d[0] == SX1280_FLRC_BR_1_300_BW_1_2) ? SIM_FLRC_1300 : SIM_FLRC;
        if ((!SIM_IS_LORA(c->sf) && c->sf == SIM_FLRC && d[0] != SX1280_FLRC_BR_0_650_BW_0_6) ||
            d[1] != ((SIM_IS_LORA(c->sf)) ? SX1280_LORA_BW_800 : (c->sf == SIM_FLRC) ? SX1280_FLRC_CR_1_2 : SX1280_FLRC_CR_3_4)) H->fail(H, "modulation the simulation does not know");
        break;
    case SX1280_CMD_SET_DIOIRQ_PARAMS: c->irq_mask = (d[0] << 8) | d[1]; c->dio_mask = (d[2] << 8) | d[3]; break;
    case SX1280_CMD_CLR_IRQ_STATUS: c->irq &=~ ((d[0] << 8) | d[1]); break;
    case SX1280_CMD_WRITE_REGISTER:
        for (int i = 2; i < num; i++) c->reg[(((d[0] << 8) | d[1]) + i - 2) & 0xFFF] = d[i];
        break;
    case SX1280_CMD_WRITE_BUFFER:
        for (int i = 1; i < num; i++) c->buf[(uint8_t)(d[0] + i - 1)] = d[i];
        break;
    case SX1280_CMD_SET_BUFFER_BASEADDRESS:
        if (d[0] || d[1]) H->fail(H, "the simulation has the frames at the buffer's start");
        break;

    case SX1280_CMD_SET_TX: {
        tSimFrame f;
        tModeRadio radio = { MODEM_LORA, c->sf, 800, 0 };
        uint32_t toa_us = (SIM_IS_LORA(c->sf)) ? lora_toa_us(&radio, true, c->tx_len) : flrc_toa_us((c->sf == SIM_FLRC) ? 650 : 1300, c->tx_len);
        if (c->implicit) toa_us -= (8000UL << c->sf) / 812; // the header's symbols
        uint32_t tmo_us = ((d[1] << 8) | d[2]) * 125 / 2; // the period base is 62.5 us
        if (d[0] != SX1280_PERIODBASE_62p5_US) H->fail(H, "period base the simulation does not know");
        c->mode = CHIP_TX;
        c->tx_cut = (tmo_us && toa_us > tmo_us);
        c->until = H->now + ((c->tx_cut) ? tmo_us : toa_us) * 1000LL;
        f.node = H->node;
        f.radio = r;
        f.t0 = H->now + 60000; // the synthesizer locks and the PA ramps
        f.t1 = c->until;
        f.preamble = (SIM_IS_LORA(c->sf)) ? (LORA_PREAMBLE * 1000000LL << c->sf) / 812.5 : (c->sf == SIM_FLRC) ? 49000 : 24600;
        f.hz = c->hz;
        f.sf = c->sf;
        f.sync = chip_sync(c);
        f.fixed_len = (c->implicit) ? c->tx_len : 0;
        f.dbm = c->power - 18 + POWER_GAIN_DBM;
        f.len = c->tx_len;
        memcpy(f.data, c->buf, f.len);
        if (!c->tx_cut) H->air_send(H, &f);
        busy_ns = 60000;
        break; }

    case SX1280_CMD_SET_RX:
        if (d[1] || d[2]) H->fail(H, "a receive timeout, which the simulation does not have");
        c->mode = CHIP_RX;
        c->listen.since = H->now + 85000;
        c->listen.hz = c->hz;
        c->listen.sf = c->sf;
        c->listen.fixed_len = (c->implicit) ? c->tx_len : 0;
        c->listen.sync = chip_sync(c);
        chip_look(r);
        busy_ns = 85000;
        break;

    case SX1280_CMD_SET_REGULATOR_MODE:
    case SX1280_CMD_SET_AUTOFS:
        break;
    case SX1280_CMD_GET_STATUS:
    case SX1280_CMD_GET_PACKET_TYPE:
    case SX1280_CMD_GET_IRQ_STATUS:
    case SX1280_CMD_GET_PACKET_STATUS:
    case SX1280_CMD_GET_RX_BUFFER_STATUS:
    case SX1280_CMD_GET_RSSI_INST:
    case SX1280_CMD_READ_REGISTER:
    case SX1280_CMD_READ_BUFFER:
        busy_ns = 0;
        break;
    default:
        H->fail(H, "command the simulation does not know");
    }
    c->busy_until = H->now + busy_ns;
}


static bool chip_hung(int r) { return chip[r].busy_until == INT64_MAX; }


static uint8_t chip_answer(int r, int i) // the i-th byte of a transaction
{
    tChip* c = &chip[r];
    if (!i) return 0;
    int n = i - 2; // of what a command reads
    switch (c->cmd[0]) {
    case SX1280_CMD_READ_REGISTER: return (i < 4) ? 0 : c->reg[(((c->cmd[1] << 8) | c->cmd[2]) + i - 4) & 0xFFF];
    case SX1280_CMD_READ_BUFFER: return (i < 3) ? 0 : c->buf[(uint8_t)(c->cmd[1] + i - 3)];
    case SX1280_CMD_GET_PACKET_TYPE: return c->packet_type;
    case SX1280_CMD_GET_IRQ_STATUS: return (n == 0) ? c->irq >> 8 : (n == 1) ? c->irq : 0;
    case SX1280_CMD_GET_RX_BUFFER_STATUS: return (n == 0) ? c->heard.len : 0;
    case SX1280_CMD_GET_PACKET_STATUS:
        if (n == 0) return std::clamp(-2 * (c->heard.rssi - ((SIM_IS_LORA(c->sf) && c->heard.snr < 0) ? c->heard.snr : 0)), 0.0f, 240.0f);
        return (n == 1) ? (uint8_t)(int8_t)std::clamp(4 * c->heard.snr, -120.0f, 50.0f) : 0;
    case SX1280_CMD_GET_RSSI_INST:
        return (n == 0 && c->mode == CHIP_RX) ? std::clamp(-2 * H->air_rssi(H, r, c->listen.hz), 0.0f, 255.0f) : 255;
    }
    return 0;
}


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
            if (high && c->selected && c->num && !chip_hung(r)) chip_command(r);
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


esp_err_t nvs_get_u8(nvs_handle_t, const char*, uint8_t* v) { if (H->nvs_update < 0) return -1; *v = H->nvs_update; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t, const char*, uint8_t v) { H->nvs_update = v; delay(1); return ESP_OK; }


//-------------------------------------------------------
// Flash with two firmwares. An image is whole when its last 4 bytes are the sum of the others
//-------------------------------------------------------

static const esp_partition_t slots[2] = { { 0, SIM_SLOT_SIZE }, { 1, SIM_SLOT_SIZE } };
static int slot_len[2]; // written since the last erase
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
    slot_len[p->address] = 0;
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
    slot_len[p->address] = at + len;
    flash_busy(1000);
    return ESP_OK;
}

esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p)
{
    const uint8_t* d = H->slot[p->address];
    int len = slot_len[p->address] - 4;
    uint32_t sum = 0, want;
    if (len < 0) return -1;
    for (int i = 0; i < len; i++) sum = sum * 31 + d[i];
    memcpy(&want, d + len, 4);
    flash_busy(100000);
    if (sum != want) return -1;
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


static void node_loop(void) { sim_advance(LOOP_NS); loop(); }

static void node_rtc_save(void) { memcpy(H->rtc, __start_rtcnoinit, __stop_rtcnoinit - __start_rtcnoinit); }

static void node_store(void) { doParamsStore = true; }


static bool node_set(const char* name, const char* value)
{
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
    if (!strcmp(what, "lq_serial")) return stats.GetLQ_serial();
    if (!strcmp(what, "next_khz")) { tFhss f = fhss; f.HopToNext(); return f.CurrKHz(i); } // no radio outside knows it, an attacker of the tests does
    if (!strcmp(what, "time_ms")) return fhss.Time_ms(); // on the link's clock
    if (!strcmp(what, "channels")) return fhss.Cnt(ANTENNA_1);
    if (!strcmp(what, "channel_khz")) return fhss.KHz(ANTENNA_1, i);
    if (!strcmp(what, "bind")) return bind.IsInBind();
    if (!strcmp(what, "mode")) return Config.Mode;
    if (!strcmp(what, "band")) return Config.FrequencyBand;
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
    if (!strcmp(what, "stands_still")) { H->now += i * 1000000LL; return 1; } // for so many ms
    if (!strcmp(what, "radio_well")) { chip[i].dead = false; return 1; } // at its next reset
    if (!strcmp(what, "radio_restarts")) { chip_reset(&chip[i]); return 1; } // by itself, the firmware does not know
    if (!strcmp(what, "radio_hangs") || !strcmp(what, "radio_dead")) { // from here on
        chip[i].mode = CHIP_STANDBY;
        chip[i].until = chip[i].busy_until = INT64_MAX;
        chip[i].dead = !strcmp(what, "radio_dead");
        return 1;
    }
#ifdef SIM_TX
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
    if (!strcmp(what, "swapped")) { int n = 0; for (int k = 0; k < fhss.Cnt(ANTENNA_1); k++) n += channel_watch.Swapped(0, k); return n; }
    if (!strcmp(what, "turn_min")) return cycle_times.turn_min_us;
    if (!strcmp(what, "turn_max")) return cycle_times.turn_max_us;
    if (!strcmp(what, "slot_lq")) return rxslot[i].lq.GetLQ();
    if (!strcmp(what, "setup")) return connected_and_rx_setup_available();
    if (!strcmp(what, "lanes")) return tx_bond_lanes();
    if (!strcmp(what, "start_bind")) { bind.Start(i); return 1; }
    if (!strcmp(what, "state")) return rxslot[i].connect_state;
    if (!strcmp(what, "task")) return link_task | (link_task_slot << 4);
#else
    if (!strcmp(what, "start_bind")) { bind.Start(); return 1; }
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
