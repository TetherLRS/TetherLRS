//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Test: the STM32 serial ports' DMA (common/hal/stm32-uart.h), on a port and a DMA made up here. Their time goes on
// whenever the code under test looks at a register or a position, so that a byte or the interrupt comes at every place
// where it can.
//*******************************************************
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

#define DMA_CCR_EN    0x0001
#define DMA_CCR_TCIE  0x0002
#define DMA_CCR_DIR   0x0010
#define DMA_CCR_CIRC  0x0020
#define DMA_CCR_MINC  0x0080
#define DMA_CCR_PL_0  0x1000
#define DMA_CCR_PL_1  0x2000
#define USART_CR3_DMAR  0x0040
#define USART_CR3_DMAT  0x0080

#define STM32_UART_CORE_ONLY
#include "../src/common/hal/stm32-uart.h"

static int fails = 0;

static void check(const char* what, bool ok)
{
    printf("%s: %s\n", what, (ok) ? "ok" : "FAIL");
    if (!ok) fails++;
}


//-- the port and its DMA

static void time_goes_on(void);

struct tChannel
{
    // the settings are taken when it is switched on, a write to CCR does it
    struct tCcr {
        tChannel* c;
        void operator=(uint32_t v)
        {
            if ((v & DMA_CCR_EN) && !(value & DMA_CCR_EN)) { c->adr = (char*)c->CMAR; c->size = c->left; }
            value = v;
        }
        uint32_t value = 0;
    } CCR;
    struct tCndtr {
        tChannel* c;
        void operator=(uint32_t v) { if (!(c->CCR.value & DMA_CCR_EN)) c->left = v; }
        operator uint32_t() { time_goes_on(); return c->left; }
    } CNDTR;
    uintptr_t CPAR = 0;
    uintptr_t CMAR = 0;

    tChannel(void) { CCR.c = CNDTR.c = this; }

    bool on(void) { return (CCR.value & DMA_CCR_EN) && left; }
    char* at(void) { return adr + (size - left); }

    char* adr = nullptr;
    uint32_t size = 0;
    uint32_t left = 0;
};

struct tUart { uint32_t CR3 = 0; };

#define RX_BUF  256
#define TX_BUF  128

static tUart uart;
static tChannel dma_rx, dma_tx;
static char rxbuf[RX_BUF], txbuf[TX_BUF];
static volatile uint16_t rxread, rxwrite, txread, txwrite;

static bool dma_dead; // it takes nothing
static bool locked = true, in_isr, done; // the interrupt
static bool library; // its interrupts have the port
static bool rx_full; // RXNE
static bool frame_error_flag;
static uint32_t errors_counted;

static int speed; // of 1000 places where time can go on, at so many a byte's time is over
static std::vector<uint8_t> in; // what was sent to the port
static std::vector<uint8_t> out; // what came out of it
static bool sender_on;
static uint32_t sent, taken_by_nobody;

struct tFake
{
    static constexpr uint16_t RX_SIZE = RX_BUF;
    static constexpr uint16_t TX_SIZE = TX_BUF;
    static constexpr uint32_t FLAG_RX = 1;
    static constexpr uint32_t FLAG_TX = 2;
    static tUart* uart(void) { return &::uart; }
    static tChannel* rx(void) { return &dma_rx; }
    static tChannel* tx(void) { return &dma_tx; }
    static uint32_t rx_register(void) { return 0; }
    static uint32_t tx_register(void) { return 0; }
    static char* rxbuf(void) { return ::rxbuf; }
    static char* txbuf(void) { return ::txbuf; }
    static volatile uint16_t& rxread(void) { time_goes_on(); return ::rxread; }
    static volatile uint16_t& rxwrite(void) { time_goes_on(); return ::rxwrite; }
    static volatile uint16_t& txread(void) { time_goes_on(); return ::txread; }
    static volatile uint16_t& txwrite(void) { time_goes_on(); return ::txwrite; }
    static void Lock(void) { time_goes_on(); locked = true; }
    static void Unlock(void);
    static void TxDone(void) { done = false; }
    static uint32_t Flags(bool* const frame_error)
    {
        if (frame_error_flag) *frame_error = true;
        frame_error_flag = false;
        bool tx_empty = !(uart()->CR3 & USART_CR3_DMAT) || !dma_tx.on() || dma_dead;
        return ((rx_full) ? FLAG_RX : 0) | ((tx_empty) ? FLAG_TX : 0);
    }
    static void Setup(void) {}
    static void LibraryIsr(bool enable) { library = enable; }
    static void LibrarySend(void) {}
    static uint32_t LibraryFrameErrors(void) { return errors_counted; }
};

static tUartDma<tFake> dma;

void tFake::Unlock(void) { locked = false; time_goes_on(); }


static void byte_in(uint8_t c)
{
    if (library) {
        uint16_t next = (::rxwrite + 1) % RX_BUF;
        if (next == ::rxread) { taken_by_nobody++; return; }
        ::rxbuf[next] = c;
        ::rxwrite = next;
        return;
    }
    if (!dma_dead && (uart.CR3 & USART_CR3_DMAR) && dma_rx.on()) {
        *dma_rx.at() = c;
        if (!--dma_rx.left) dma_rx.left = dma_rx.size;
        return;
    }
    if (rx_full) taken_by_nobody++;
    rx_full = true;
}


static void byte_time(void)
{
    if (sender_on) {
        uint8_t c = rand();
        in.push_back(c);
        byte_in(c);
    }
    if (library) {
        if (::txread != ::txwrite) {
            ::txread = (::txread + 1) % TX_BUF;
            out.push_back(::txbuf[::txread]);
        }
    } else if (!dma_dead && (uart.CR3 & USART_CR3_DMAT) && dma_tx.on()) {
        out.push_back(*dma_tx.at());
        if (!--dma_tx.left && (dma_tx.CCR.value & DMA_CCR_TCIE)) done = true;
    }
}


static void interrupt(void)
{
    if (locked || in_isr) return;
    if (!done && rand() % 20) return; // it can come once more, as the flag takes a moment to go
    in_isr = true;
    dma.TxIsr();
    in_isr = false;
}


static void time_goes_on(void)
{
    if (rand() % 1000 < speed) byte_time();
    if (rand() % 3 == 0) interrupt(); // it can be late
}


static void start(int _speed)
{
    speed = 0;
    uart = tUart();
    done = library = rx_full = frame_error_flag = dma_dead = sender_on = false;
    errors_counted = 0;
    taken_by_nobody = sent = 0;
    in.clear();
    out.clear();
    dma = tUartDma<tFake>();
    dma.Start();
    speed = _speed;
}


static std::vector<uint8_t> given, got; // to the port to send, and read from it

static void give(uint16_t num)
{
    uint8_t buf[TX_BUF * 2];
    for (uint16_t i = 0; i < num; i++) buf[i] = rand();
    uint16_t room = dma.TxRoom(); // more can only be there later
    dma.TxPutBuf(buf, num);
    for (uint16_t i = 0; i < num && i < room; i++) given.push_back(buf[i]);
}

static void take(uint16_t num_max)
{
    uint8_t buf[RX_BUF];
    if (rand() % 4 == 0) {
        while (num_max-- && dma.RxAvailable()) got.push_back(dma.RxGet());
        return;
    }
    uint16_t num = dma.RxNum();
    if (num > num_max) num = num_max;
    dma.RxGetBuf(buf, num);
    got.insert(got.end(), buf, buf + num);
}

static void pass(uint32_t places)
{
    while (places--) time_goes_on();
}


// both ways at once, with the room asked for before
static void both_ways(const char* what, int _speed)
{
    start(_speed);
    given.clear();
    got.clear();
    sender_on = true;
    bool went_back = false;
    for (uint32_t i = 0; i < 200000; i++) {
        uint16_t room = dma.TxRoom();
        uint16_t num = rand() % 60;
        if (num <= room) give(num);
        take(RX_BUF);
        if (i % 4 == 0 && dma.Poll_ms()) went_back = true;
    }
    sender_on = false;
    speed = 1000;
    pass(10 * TX_BUF);
    take(RX_BUF);
    char s[100];
    snprintf(s, sizeof(s), "%s, %u bytes in, %u out, all in order", what, (unsigned)in.size(), (unsigned)out.size());
    check(s, in == got && out == given && in.size() > 5000 && !went_back);
}


int main(void)
{
    srand(1);

    both_ways("a slow port", 5);
    both_ways("a fast one", 50);
    both_ways("one that keeps the reader busy", 150);

    // more is given than fits: what fits goes out, in order
    start(100);
    given.clear();
    bool whole = true;
    for (uint32_t i = 0; i < 20000; i++) {
        size_t before = given.size();
        speed = 0;
        give(rand() % (2 * TX_BUF));
        whole = whole && given.size() - before < TX_BUF;
        speed = 100;
        pass(rand() % 300);
    }
    speed = 1000;
    pass(10 * TX_BUF);
    check("what finds no room is dropped, the rest goes out", whole && out == given && out.size() > 100000);

    // nobody reads for a while: the latest are there
    bool ok = true;
    for (uint32_t k = 0; k < 300; k++) {
        start(1000);
        sender_on = true;
        uint32_t len = RX_BUF + rand() % (RX_BUF / 2);
        uint32_t looks = 1 + rand() % 3;
        for (uint32_t i = 0; i < looks; i++) { speed = 1000; while (in.size() < (i + 1) * len / looks) time_goes_on(); speed = 0; dma.Poll_ms(); }
        sender_on = false;
        got.clear();
        take(RX_BUF);
        ok = ok && got.size() <= RX_BUF - 1 && got.size() >= (looks > 1 ? RX_BUF - 1 : 0) &&
             std::equal(got.begin(), got.end(), in.end() - got.size());
        if (looks > 1) ok = ok && dma.RxNum() == 0;
    }
    check("nobody reads: the latest bytes stay, the oldest are gone", ok);

    // flush and a new speed, at any time
    start(100);
    given.clear();
    ok = true;
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < 20000; i++) {
        give(rand() % TX_BUF);
        pass(rand() % 200);
        size_t gone = out.size();
        if (rand() % 2) {
            dma.TxFlush();
            ok = ok && dma.TxRoom() == TX_BUF - 1;
        } else {
            dma.Stop();
            dma.Start();
            ok = ok && dma.TxRoom() == TX_BUF - 1 && dma.RxNum() == 0;
        }
        // nothing old comes any more, what is given next does
        gone = out.size();
        pass(300);
        if (out.size() != gone) wrong++;
        given.clear();
        speed = 0;
        give(30);
        speed = 1000;
        pass(200);
        if (std::vector<uint8_t>(out.begin() + gone, out.end()) != given) wrong++;
        speed = 100;
    }
    check("a flush or a new speed leaves nothing old, and the port goes on", ok && !wrong);

    // a DMA that does nothing, from the start: the library takes over, and what was given is not lost
    for (int way = 0; way < 2; way++) {
        start(100);
        dma_dead = true;
        given.clear();
        got.clear();
        if (way) give(100); else sender_on = true;
        int ms = 0;
        bool back = false;
        while (ms < 100 && !back) { pass(50); back = dma.Poll_ms(); ms++; }
        check((way) ? "a DMA that sends nothing: back to interrupts" : "a DMA that takes nothing: back to interrupts", back && ms <= 2 * UART_DMA_STUCK_MS);
        rx_full = false;
        size_t from = in.size();
        sender_on = true;
        for (uint32_t i = 0; i < 20000; i++) {
            uint16_t num = rand() % 60;
            if (num <= dma.TxRoom()) give(num);
            take(RX_BUF);
            if (dma.Poll_ms()) back = false;
        }
        sender_on = false;
        speed = 1000;
        pass(10 * TX_BUF);
        take(RX_BUF);
        check("  and it goes on with them, whole", back && out == given && std::vector<uint8_t>(in.begin() + from, in.end()) == got && got.size() > 5000);
        dma.Stop();
        dma.Start();
        check("  also at a new speed", library);
    }

    // it dies while it works
    start(100);
    given.clear();
    got.clear();
    sender_on = true;
    bool back = false;
    int ms = 0;
    size_t from = 0, had = 0;
    for (uint32_t i = 0; i < 40000; i++) {
        if (i == 20000) dma_dead = true;
        uint16_t num = rand() % 60;
        if (num <= dma.TxRoom()) give(num);
        take(RX_BUF);
        if (dma.Poll_ms()) {
            back = true;
            ms = i - 20000;
            take(RX_BUF);
            from = in.size();
            had = got.size();
            rx_full = false;
        }
    }
    sender_on = false;
    speed = 1000;
    pass(10 * TX_BUF);
    take(RX_BUF);
    check("a DMA that dies: nothing given is lost", back && ms < 200 && out == given);
    check("  and what comes is whole again", std::vector<uint8_t>(in.begin() + from, in.end()) == std::vector<uint8_t>(got.begin() + had, got.end()));

    // the stop bit
    start(0);
    check("a byte without its stop bit is told once", !dma.RxFrameError());
    frame_error_flag = true;
    bool first = dma.RxFrameError();
    check("  yes, then no", first && !dma.RxFrameError());
    frame_error_flag = true;
    dma.Poll_ms();
    first = dma.RxFrameError();
    check("  also when the port was looked after in between", first && !dma.RxFrameError());
    errors_counted++;
    first = dma.RxFrameError();
    check("  and as the library counts them", first && !dma.RxFrameError());

    printf("%d failures\n", fails);
    return fails ? 1 : 0;
}
