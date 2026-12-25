//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The picture for the display, and the STM32's way to it: by DMA, a row at a time, to a display that may come off. The
// ESP32's way and the pages are in the link simulation, scenario "display"
//*******************************************************
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>


static int failures;

#define CHECK(x) do { if (!(x)) { failures++; printf("  line %d: %s\n", __LINE__, #x); } } while (0)


//-- what the firmware has of ST's HAL, and an SSD1306

typedef enum { HAL_OK, HAL_ERROR, HAL_BUSY } HAL_StatusTypeDef;
typedef enum { HAL_I2C_STATE_READY, HAL_I2C_STATE_BUSY } HAL_I2C_StateTypeDef;
#define HAL_I2C_ERROR_NONE  0
#define HAL_I2C_ERROR_AF    4
#define I2C_USE_DMAMODE

typedef struct {
    const uint8_t* buf; // under way
    uint16_t len;
    uint8_t what;
    int left; // how often it is still busy when asked
    uint32_t error;
} I2C_HandleTypeDef;
static I2C_HandleTypeDef hi2c;

static struct {
    bool gone;
    bool on;
    int row, col, setups, rows;
    uint8_t ram[8][128];
} display;


static void arrives(uint8_t what, const uint8_t* buf, uint16_t len)
{
    if (what == 0x40) {
        display.rows++;
        for (uint16_t i = 0; i < len; i++) { display.ram[display.row][display.col] = buf[i]; display.col = (display.col + 1) % 128; }
        return;
    }
    if (len > 3) { display.on = (buf[len - 1] == 0xAF); display.setups++; return; }
    for (uint16_t i = 0; i < len; i++) {
        if ((buf[i] & 0xF8) == 0xB0) display.row = buf[i] & 0x07;
        if (buf[i] < 0x10) display.col = (display.col & 0x70) | buf[i];
        if ((buf[i] & 0xF8) == 0x10) display.col = (display.col & 0x0F) | (buf[i] & 0x07) << 4;
    }
}

static HAL_I2C_StateTypeDef HAL_I2C_GetState(I2C_HandleTypeDef* h)
{
    if (h->left && !--h->left) {
        if (display.gone) h->error = HAL_I2C_ERROR_AF; else arrives(h->what, h->buf, h->len); // only now it reads the bytes
    }
    return (h->left) ? HAL_I2C_STATE_BUSY : HAL_I2C_STATE_READY;
}

static uint32_t HAL_I2C_GetError(I2C_HandleTypeDef* h) { return h->error; }
static HAL_StatusTypeDef HAL_I2C_IsDeviceReady(I2C_HandleTypeDef*, uint16_t, uint32_t, uint32_t) { return (display.gone) ? HAL_ERROR : HAL_OK; }
static void i2c_init(void) {}
static void i2c_setdeviceadr(uint8_t) {}
static HAL_StatusTypeDef i2c_device_ready(void) { return HAL_I2C_IsDeviceReady(&hi2c, 0, 1, 1); }

static HAL_StatusTypeDef i2c_put_blocked(uint8_t what, uint8_t* buf, uint16_t len)
{
    if (display.gone) return HAL_ERROR;
    arrives(what, buf, len);
    return HAL_OK;
}

static HAL_StatusTypeDef i2c_put(uint8_t what, uint8_t* buf, uint16_t len)
{
    if (hi2c.left) return HAL_BUSY;
    hi2c.what = what;
    hi2c.buf = buf;
    hi2c.len = len;
    hi2c.left = 1 + rand() % 5;
    hi2c.error = HAL_I2C_ERROR_NONE;
    return HAL_OK;
}


#include "../src/common/hal/display_bus.h"
#include "../src/tx/picture.h"


static tDisplayBus bus;
static tPicture picture;


static bool same(void) { return !memcmp(display.ram, picture.Bytes(), sizeof(display.ram)); }

static int out(void) // until all is there
{
    int n = 0;
    while (!bus.Ready() && n < 1000) { bus.Do(); n++; }
    return n;
}


static void test_bus(void)
{
    memset(display.ram, 0x5A, sizeof(display.ram));
    display.gone = true;
    CHECK(!bus.Init());
    display.gone = false;
    CHECK(bus.Init() && display.on && bus.Ready());

    picture.Clear();
    picture.TextAt(0, 6, "Hello");
    bus.Send(picture.Bytes(), 0xFF);
    CHECK(!bus.Ready());
    out();
    CHECK(same() && !bus.Failed());

    for (int i = 0; i < 2000; i++) { // some of the rows
        uint8_t rows = rand();
        for (int row = 0; row < 8; row++) if (rows & (1 << row)) picture.Dot(rand() % 128, 8 * row + rand() % 8, rand() & 1);
        display.rows = 0;
        bus.Send(picture.Bytes(), rows);
        int n = out();
        CHECK(same() && n < 200 && display.rows == __builtin_popcount(rows));
    }

    // it comes off in the middle of it: that is noticed, and when it answers again it gets all it needs
    for (int i = 0; i < 200; i++) {
        bus.Send(picture.Bytes(), 0xFF);
        for (int k = rand() % 60; k; k--) bus.Do();
        bool under_way = !bus.Ready();
        display.gone = true;
        CHECK(out() < 1000);
        CHECK(bus.Failed() == under_way);
        bus.Send(picture.Bytes(), 0xFF);
        CHECK(out() < 1000 && bus.Failed());
        bus.Send(picture.Bytes(), 0xFF);
        CHECK(bus.Ready() && bus.Failed()); // no time goes by while it is away
        display.gone = display.on = false;
        memset(display.ram, rand(), sizeof(display.ram));
        bus.Send(picture.Bytes(), 0xFF);
        out();
        CHECK(!bus.Failed() && display.on && same());
    }
}


static bool dot(const tPicture& p, int x, int y) { return p.Bytes()[y / 8 * 128 + x] >> (y % 8) & 1; }


static void test_picture(void)
{
    static tPicture a, b;

    // letters by columns are those by dots, also over an edge
    for (int i = 0; i < 3000; i++) {
        char c = ' ' + rand() % 96;
        int x = rand() % 150 - 12, y = rand() % 90 - 12;
        bool inverted = rand() & 1;
        a.Clear();
        b.Clear();
        a.Inverted(inverted);
        a.At(x, y);
        a.Put(c);
        for (int k = 0; k < 6; k++) for (int n = 0; n < 8; n++) if ((font6x8[(c - ' ') * 6 + k] >> n & 1) != inverted) b.Dot(x + k, y - 6 + n);
        CHECK(!memcmp(a.Bytes(), b.Bytes(), 1024));
    }

    // large ones, anywhere: nothing is written outside, see -fsanitize
    for (int i = 0; i < 3000; i++) {
        a.Font((i & 1) ? &FreeMono9pt7b : &FreeMono12pt7b);
        a.Inverted(rand() & 1);
        a.At(rand() % 200 - 40, rand() % 120 - 30);
        a.Put(rand());
        a.LineH(rand() % 300 - 100, rand() % 100 - 20, rand() % 300);
        a.LineV(rand() % 300 - 100, rand() % 100 - 20, rand() % 300);
        a.Box(rand() % 300 - 100, rand() % 100 - 20, rand() % 100, rand() % 100);
    }

    // upside down
    b = a;
    b.Turn();
    bool ok = true;
    for (int y = 0; y < 64; y++) for (int x = 0; x < 128; x++) if (dot(a, x, y) != dot(b, 127 - x, 63 - y)) ok = false;
    CHECK(ok);

    // which rows are others
    a.Clear();
    for (int row = 0; row < 8; row++) a.RowChanged(row);
    for (int i = 0; i < 20000; i++) {
        int row = rand() % 8, x = rand() % 128, y = row * 8 + rand() % 8;
        a.Dot(x, y, !dot(a, x, y));
        for (int k = 0; k < 8; k++) if (a.RowChanged(k) != (k == row)) ok = false;
    }
    CHECK(ok);

    const struct { int32_t n; const char* s; } numbers[] = { { 0, "0" }, { 7, "7" }, { -45, "-45" }, { 123456, "123456" }, { INT32_MAX, "2147483647" }, { INT32_MIN, "-2147483648" } };
    for (auto& k : numbers) {
        a.Clear();
        a.Number(k.n);
        b.Clear();
        b.Text(k.s);
        CHECK(!memcmp(a.Bytes(), b.Bytes(), 1024));
    }
    a.Clear();
    a.Right(128, 6, "abc");
    b.Clear();
    b.TextAt(110, 6, "abc");
    CHECK(!memcmp(a.Bytes(), b.Bytes(), 1024));
    CHECK(a.Width("abc") == 18);
}


int main(void)
{
    srand(1);
    test_bus();
    test_picture();
    printf("test_display: %s\n", (failures) ? "FAILED" : "ok");
    return (failures != 0);
}
