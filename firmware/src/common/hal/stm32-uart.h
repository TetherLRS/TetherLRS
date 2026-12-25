//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// STM32 serial ports
//*******************************************************
// The library takes an interrupt for every byte, 23000 a second at 115200 both ways, and each of them goes before the
// radio's. Here the DMA carries the bytes of the data ports. The library still sets the port up, and its buffers and
// positions stay what they were:
// - what comes in goes round in the rx buffer, and where the DMA is gets read whenever somebody asks;
// - what goes out goes in one piece up to the buffer's end, and one interrupt starts the next piece.
//
// Each millisecond Poll_ms() looks if something waits in the port that the DMA does not take. A board on which it does
// not work goes on with the library's interrupts, with all that is in the buffers.
//*******************************************************
#ifndef STM32_UART_H
#define STM32_UART_H
#pragma once


#define UART_DMA_STUCK_MS  5


// P: the port's registers, buffers and positions, see UART_DMA_PORT. A position is that of the last byte, as in the library
template <class P>
class tUartDma
{
  public:
    void Start(void) // the library has set the port up
    {
        if (dead) return;

        P::Lock();
        P::Setup();
        P::rx()->CCR = 0;
        P::rx()->CPAR = P::rx_register();
        P::rx()->CMAR = (uintptr_t)P::rxbuf();
        P::rx()->CNDTR = P::RX_SIZE;
        P::tx()->CCR = 0;
        P::tx()->CPAR = P::tx_register();
        P::rxread() = P::rxwrite() = P::RX_SIZE - 1; // the first byte goes to the buffer's start
        P::txread() = P::txwrite() = tx_end = 0;
        sending = false;
        stuck_ms = 0;
        rx_seen = P::rxwrite();
        tx_seen = P::txread();

        P::LibraryIsr(false);
        P::rx()->CCR = DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_PL_1 | DMA_CCR_EN;
        P::uart()->CR3 |= USART_CR3_DMAR | USART_CR3_DMAT;
        on = true;
        P::Unlock();
    }

    void Stop(void) // what is in the buffers stays
    {
        if (!on) return;

        P::Lock();
        P::uart()->CR3 &=~ (USART_CR3_DMAR | USART_CR3_DMAT);
        rx_update();
        if (sending) P::txread() = (tx_end - P::tx()->CNDTR) & TX_MASK;
        P::rx()->CCR = 0;
        P::tx()->CCR = 0;
        sending = false;
        on = false;
    }

    // each millisecond; true: the DMA takes nothing, the library's interrupts have the port from now on
    bool Poll_ms(void)
    {
        if (!on) return false;

        uint32_t flags = P::Flags(&frame_error);
        rx_update();
        tx_update();
        bool stuck = ((flags & P::FLAG_RX) && P::rxwrite() == rx_seen) || ((flags & P::FLAG_TX) && sending && P::txread() == tx_seen);
        rx_seen = P::rxwrite();
        tx_seen = P::txread();
        if (!stuck) { stuck_ms = 0; return false; }
        if (++stuck_ms < UART_DMA_STUCK_MS) return false;

        Stop();
        dead = true;
        P::LibraryIsr(true);
        return true;
    }

    //-- in

    uint16_t RxNum(void)
    {
        rx_update();
        return (P::rxwrite() - P::rxread()) & RX_MASK;
    }

    bool RxAvailable(void)
    {
        if (P::rxread() == P::rxwrite()) rx_update();
        return (P::rxread() != P::rxwrite());
    }

    char RxGet(void) // there is one
    {
        P::rxread() = (P::rxread() + 1) & RX_MASK;
        return P::rxbuf()[P::rxread()];
    }

    void RxGetBuf(uint8_t* const buf, uint16_t len) // so many are there
    {
        for (uint16_t i = 0; i < len; i++) buf[i] = RxGet();
    }

    void RxFlush(void)
    {
        rx_update();
        P::rxread() = P::rxwrite();
    }

    uint16_t RxCount(void) // all bytes which came, runs over with the buffer
    {
        rx_update();
        return P::rxwrite();
    }

    bool RxFrameError(void) // a byte came without its stop bit since the last call
    {
        uint32_t num = P::LibraryFrameErrors();
        if (on) P::Flags(&frame_error);
        bool bad = (frame_error || num != frame_errors);
        frame_error = false;
        frame_errors = num;
        return bad;
    }

    //-- out

    uint16_t TxRoom(void)
    {
        tx_update();
        return (P::txread() - P::txwrite() - 1) & TX_MASK;
    }

    void TxPutBuf(const uint8_t* const buf, uint16_t len) // what finds no room is lost
    {
        uint16_t room = TxRoom();
        if (len > room) len = room;
        uint16_t pos = P::txwrite();
        for (uint16_t i = 0; i < len; i++) {
            pos = (pos + 1) & TX_MASK;
            P::txbuf()[pos] = buf[i];
        }
        if (!on) {
            P::txwrite() = pos;
            if (len) P::LibrarySend();
            return;
        }
        P::Lock();
        P::txwrite() = pos;
        if (!sending) send();
        P::Unlock();
    }

    void TxFlush(void)
    {
        if (!on) { P::txwrite() = P::txread(); return; }
        P::Lock();
        P::tx()->CCR = 0;
        P::TxDone();
        sending = false;
        P::txread() = P::txwrite() = tx_end;
        P::Unlock();
    }

    void TxIsr(void) // a piece is out
    {
        P::TxDone();
        if (!sending || P::tx()->CNDTR) return;
        P::txread() = tx_end;
        send();
    }

  private:
    static constexpr uint16_t RX_MASK = P::RX_SIZE - 1;
    static constexpr uint16_t TX_MASK = P::TX_SIZE - 1;

    void rx_update(void)
    {
        if (!on) return;
        uint16_t pos = (P::RX_SIZE - P::rx()->CNDTR - 1) & RX_MASK;
        uint16_t num = (P::rxwrite() - P::rxread()) & RX_MASK;
        uint16_t came = (pos - P::rxwrite()) & RX_MASK;
        P::rxwrite() = pos;
        if (num + came > RX_MASK) P::rxread() = (pos + 1) & RX_MASK; // nobody took them: the oldest are gone
    }

    void tx_update(void)
    {
        if (!on) return;
        P::Lock();
        if (sending) P::txread() = (tx_end - P::tx()->CNDTR) & TX_MASK;
        P::Unlock();
    }

    void send(void) // locked, or from the interrupt
    {
        uint16_t pos = (tx_end + 1) & TX_MASK;
        uint16_t len = (P::txwrite() - tx_end) & TX_MASK;
        if (len > P::TX_SIZE - pos) len = P::TX_SIZE - pos;
        P::tx()->CCR = 0;
        sending = (len > 0);
        if (!sending) return;
        tx_end = (tx_end + len) & TX_MASK;
        P::tx()->CMAR = (uintptr_t)&P::txbuf()[pos];
        P::tx()->CNDTR = len;
        P::tx()->CCR = DMA_CCR_MINC | DMA_CCR_DIR | DMA_CCR_PL_0 | DMA_CCR_TCIE | DMA_CCR_EN;
    }

    bool on = false;
    bool dead = false;
    bool frame_error = false;
    uint32_t frame_errors = 0;
    volatile bool sending = false;
    volatile uint16_t tx_end = 0; // the last byte of the piece that is under way
    uint8_t stuck_ms = 0;
    uint16_t rx_seen = 0;
    uint16_t tx_seen = 0;
};


#ifndef STM32_UART_CORE_ONLY

//-------------------------------------------------------
// Which channel
//-------------------------------------------------------

#if defined STM32G4 || defined STM32WL // every channel can have every port. 1 and 2 are the display's
  #define UART_DMA_B_RX  3
  #define UART_DMA_B_TX  4
  #define UART_DMA_D_RX  5
  #define UART_DMA_D_TX  6
  #if defined STM32G4
    #include "stm32g4xx_ll_dmamux.h"
  #else
    #include "stm32wlxx_ll_dmamux.h"
  #endif
  #define UART_DMA_REQ_USART1_IRQn(way)   LL_DMAMUX_REQ_USART1_##way
  #define UART_DMA_REQ_USART2_IRQn(way)   LL_DMAMUX_REQ_USART2_##way
  #define UART_DMA_REQ_USART3_IRQn(way)   LL_DMAMUX_REQ_USART3_##way
  #define UART_DMA_REQ_UART4_IRQn(way)    LL_DMAMUX_REQ_UART4_##way
  #define UART_DMA_REQ_LPUART1_IRQn(way)  LL_DMAMUX_REQ_LPUART1_##way
#else // each port has its own
  #define UART_DMA_RX_USART1_IRQn  5
  #define UART_DMA_TX_USART1_IRQn  4
  #define UART_DMA_RX_USART2_IRQn  6
  #define UART_DMA_TX_USART2_IRQn  7
  #define UART_DMA_RX_USART3_IRQn  3
  #define UART_DMA_TX_USART3_IRQn  2
  #define UART_DMA_B_RX  UART_DMA_CAT(UART_DMA_RX_, UARTB_IRQn)
  #define UART_DMA_B_TX  UART_DMA_CAT(UART_DMA_TX_, UARTB_IRQn)
  #define UART_DMA_D_RX  UART_DMA_CAT(UART_DMA_RX_, UARTD_IRQn)
  #define UART_DMA_D_TX  UART_DMA_CAT(UART_DMA_TX_, UARTD_IRQn)
#endif

#define UART_DMA_CAT_(a, b)       a##b
#define UART_DMA_CAT(a, b)        UART_DMA_CAT_(a, b)
#define UART_DMA_CHANNEL_(n)      DMA1_Channel##n
#define UART_DMA_CHANNEL(n)       UART_DMA_CHANNEL_(n)
#define UART_DMA_IRQN_(n)         DMA1_Channel##n##_IRQn
#define UART_DMA_IRQN(n)          UART_DMA_IRQN_(n)
#define UART_DMA_HANDLER_(n)      DMA1_Channel##n##_IRQHandler
#define UART_DMA_HANDLER(n)       UART_DMA_HANDLER_(n)


#if defined STM32F1
  #define UART_DMA_RX_REGISTER  DR
#else
  #define UART_DMA_RX_REGISTER  RDR
#endif


static inline void uart_dma_clock(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();
#if defined STM32G4 || defined STM32WL
    __HAL_RCC_DMAMUX1_CLK_ENABLE();
#endif
}


static inline void uart_dma_request(uint8_t channel, uint32_t request)
{
#if defined STM32G4 || defined STM32WL
    (DMAMUX1_Channel0 + channel - 1)->CCR = request;
#elif defined STM32L4
    uint8_t shift = 4 * (channel - 1);
    DMA1_CSELR->CSELR = (DMA1_CSELR->CSELR & ~(0xFUL << shift)) | (request << shift);
#endif
}


// what the port says, and its error flags cleared: one that stays would stop the port
static inline uint32_t uart_dma_flags(USART_TypeDef* const uart, bool* const frame_error)
{
    uint32_t flags = uart->REG_SR;
    if (flags & FLAG_SR_FE) *frame_error = true;
#if defined STM32F1
    // reading the byte clears them, which the DMA does with the next one
    if ((flags & (FLAG_SR_FE | FLAG_SR_NE | FLAG_SR_ORE)) && !(flags & FLAG_SR_RXNE)) (void)uart->DR;
#else
    uart->ICR = flags & FLAGS_ICR; // they have the same places there
#endif
    return flags;
}


#if defined STM32G4 || defined STM32WL
  #define UART_DMA_REQUEST_(irqn, way)  UART_DMA_REQ_##irqn(way)
  #define UART_DMA_REQUEST(irqn, way)   UART_DMA_REQUEST_(irqn, way)
#else
  #define UART_DMA_REQUEST(irqn, way)   2 // the STM32L4's number for these three ports, the others have none
#endif


// X, x: the library's letter of the port
#define UART_DMA_PORT(X, x) \
struct tUart##X##Dma { \
    static constexpr uint16_t RX_SIZE = UART##X##_RXBUFSIZE; \
    static constexpr uint16_t TX_SIZE = UART##X##_TXBUFSIZE; \
    static constexpr uint32_t FLAG_RX = FLAG_SR_RXNE; \
    static constexpr uint32_t FLAG_TX = FLAG_SR_TXE; \
    static USART_TypeDef* uart(void) { return UART##X##_UARTx; } \
    static DMA_Channel_TypeDef* rx(void) { return UART_DMA_CHANNEL(UART_DMA_##X##_RX); } \
    static DMA_Channel_TypeDef* tx(void) { return UART_DMA_CHANNEL(UART_DMA_##X##_TX); } \
    static uint32_t rx_register(void) { return (uint32_t)&(uart()->UART_DMA_RX_REGISTER); } \
    static uint32_t tx_register(void) { return (uint32_t)&(uart()->REG_DR); } \
    static volatile char* rxbuf(void) { return uart##x##_rxbuf; } \
    static volatile char* txbuf(void) { return uart##x##_txbuf; } \
    static volatile uint16_t& rxread(void) { return uart##x##_rxreadpos; } \
    static volatile uint16_t& rxwrite(void) { return uart##x##_rxwritepos; } \
    static volatile uint16_t& txread(void) { return uart##x##_txreadpos; } \
    static volatile uint16_t& txwrite(void) { return uart##x##_txwritepos; } \
    static void Lock(void) { NVIC_DisableIRQ(UART_DMA_IRQN(UART_DMA_##X##_TX)); __DSB(); __ISB(); } \
    static void Unlock(void) { NVIC_EnableIRQ(UART_DMA_IRQN(UART_DMA_##X##_TX)); } \
    static void TxDone(void) { DMA1->IFCR = DMA_IFCR_CGIF1 << (4 * (UART_DMA_##X##_TX - 1)); } \
    static uint32_t Flags(bool* const frame_error) { return uart_dma_flags(uart(), frame_error); } \
    static void Setup(void) \
    { \
        uart_dma_clock(); \
        uart_dma_request(UART_DMA_##X##_RX, UART_DMA_REQUEST(UART##X##_IRQn, RX)); \
        uart_dma_request(UART_DMA_##X##_TX, UART_DMA_REQUEST(UART##X##_IRQn, TX)); \
        NVIC_SetPriority(UART_DMA_IRQN(UART_DMA_##X##_TX), UART##X##_IRQ_PRIORITY); \
    } \
    static void LibraryIsr(bool enable) \
    { \
        if (enable) { \
            LL_USART_EnableIT_RXNE(uart()); \
            LL_USART_EnableIT_TXE(uart()); \
        } else { \
            LL_USART_DisableIT_RXNE(uart()); \
            LL_USART_DisableIT_TXE(uart()); \
        } \
    } \
    static void LibrarySend(void) { LL_USART_EnableIT_TXE(uart()); } \
    static uint32_t LibraryFrameErrors(void) { return uart##x##_errorcnt_rxframe; } \
}; \
tUartDma<tUart##X##Dma> uart##x##_dma; \
extern "C" void UART_DMA_HANDLER(UART_DMA_##X##_TX)(void) { uart##x##_dma.TxIsr(); }


//-------------------------------------------------------
// The names the ports are used by, the same as an ESP's
//-------------------------------------------------------
// From here on they mean the DMA, not the library's functions.

#if defined USE_SERIAL || defined USE_COM_ON_SERIAL
#ifndef UARTB_USE_RXERRORCOUNT
#define uartb_errorcnt_rxframe        0
#endif
UART_DMA_PORT(B, b)

static inline void uartb_dma_init(void) { uartb_init(); uartb_dma.Start(); }
static inline void uartb_dma_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    uartb_dma.Stop();
    uartb_setprotocol(baud, parity, stopbits);
    uartb_dma.Start();
}

#define uartb_init()                  uartb_dma_init()
#define uartb_setprotocol(b, p, s)    uartb_dma_setprotocol(b, p, s)
#define uartb_changebaudrate(b)       uartb_dma_setprotocol(b, XUART_PARITY_NO, UART_STOPBIT_1)
#define uartb_poll()                  uartb_dma.Poll_ms()
#define uartb_putbuf(buf, len)        uartb_dma.TxPutBuf(buf, len)
#define uartb_tx_room()               uartb_dma.TxRoom()
#define uartb_tx_notfull()            (uartb_dma.TxRoom() > 0)
#define uartb_tx_flush()              uartb_dma.TxFlush()
#define uartb_rx_bytesavailable()     uartb_dma.RxNum()
#define uartb_rx_available()          uartb_dma.RxAvailable()
#define uartb_getc()                  uartb_dma.RxGet()
#define uartb_getbuf(buf, len)        uartb_dma.RxGetBuf(buf, len)
#define uartb_rx_flush()              uartb_dma.RxFlush()
#define uartb_rx_count()              uartb_dma.RxCount()
#define uartb_rx_frameerror()         uartb_dma.RxFrameError()
#endif

#ifdef USE_SERIAL2
#define uartd_errorcnt_rxframe        0
UART_DMA_PORT(D, d)

static inline void uartd_dma_init(void) { uartd_init(); uartd_dma.Start(); }
static inline void uartd_dma_setprotocol(uint32_t baud, UARTPARITYENUM parity, UARTSTOPBITENUM stopbits)
{
    uartd_dma.Stop();
    uartd_setprotocol(baud, parity, stopbits);
    uartd_dma.Start();
}

#define uartd_init()                  uartd_dma_init()
#define uartd_setprotocol(b, p, s)    uartd_dma_setprotocol(b, p, s)
#define uartd_poll()                  uartd_dma.Poll_ms()
#define uartd_putbuf(buf, len)        uartd_dma.TxPutBuf(buf, len)
#define uartd_tx_room()               uartd_dma.TxRoom()
#define uartd_tx_notfull()            (uartd_dma.TxRoom() > 0)
#define uartd_tx_flush()              uartd_dma.TxFlush()
#define uartd_rx_bytesavailable()     uartd_dma.RxNum()
#define uartd_rx_available()          uartd_dma.RxAvailable()
#define uartd_getc()                  uartd_dma.RxGet()
#define uartd_getbuf(buf, len)        uartd_dma.RxGetBuf(buf, len)
#define uartd_rx_flush()              uartd_dma.RxFlush()
#endif

#if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB // the command line has too little to say to be worth a DMA
static inline uint16_t uartc_tx_room(void) { return (uartc_txreadpos - uartc_txwritepos - 1) & UARTC_TXBUFSIZEMASK; }
#endif

#endif // STM32_UART_CORE_ONLY

#endif // STM32_UART_H
