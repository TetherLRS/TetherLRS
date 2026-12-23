//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// mLRS RX
//*******************************************************


#define DBG_MAIN(x)
#define DBG_MAIN_SLIM(x)
#define DEBUG_ENABLED
#define FAIL_ENABLED


// we set the priorities here to have an overview, SysTick is at 15
#define CLOCK_IRQ_PRIORITY          10
#define UARTB_IRQ_PRIORITY          11 // serial
#define UART_IRQ_PRIORITY           12 // out pin
#define UARTF_IRQ_PRIORITY          11 // debug
#define SX_DIO_EXTI_IRQ_PRIORITY    13
#define SX2_DIO_EXTI_IRQ_PRIORITY   13 // on single spi diversity systems must be equal to DIO priority
#define SWUART_TIM_IRQ_PRIORITY      9 // debug on swuart
#define FDCAN_IRQ_PRIORITY          14

#include "../common/common_conf.h"
#include "../common/common_types.h" // includes setup_types.h
#include "../common/sx-drivers/sx12xx.h"

#if defined ESP8266 || defined ESP32

#include "../common/hal/esp-glue.h"
#include "../modules/stm32ll-lib/src/stdstm32.h"
#include "../modules/esp-lib/esp-peripherals.h"
#include "../modules/esp-lib/esp-mcu.h"
#include "../modules/esp-lib/esp-stack.h"
#include "../common/hal/hal.h"
#include "../modules/esp-lib/esp-delay.h" // these are dependent on hal
#include "../modules/esp-lib/esp-spi.h"
#ifdef USE_SERIAL
#include "../modules/esp-lib/esp-uartb.h"
#endif
#ifdef USE_USB
#include "../modules/esp-lib/esp-usb.h"
#endif
#ifdef USE_DEBUG
#ifdef DEVICE_HAS_DEBUG_SWUART
#include "../modules/esp-lib/esp-uart-sw.h"
#else
#include "../modules/esp-lib/esp-uartf.h"
#endif
#endif
#include "../common/hal/esp-timer.h"
#include "../common/hal/esp-powerup.h"
#include "../common/hal/esp-rxclock.h"

#else

#include "../common/hal/glue.h"
#include "../modules/stm32ll-lib/src/stdstm32.h"
#include "../modules/stm32ll-lib/src/stdstm32-peripherals.h"
#include "../modules/stm32ll-lib/src/stdstm32-mcu.h"
#include "../modules/stm32ll-lib/src/stdstm32-dac.h"
#include "../modules/stm32ll-lib/src/stdstm32-stack.h"
#include "../common/thirdparty/stdstm32-exti.h"
#ifdef STM32WL
#include "../modules/stm32ll-lib/src/stdstm32-subghz.h"
#endif
#include "../common/hal/hal.h"
#include "../modules/stm32ll-lib/src/stdstm32-delay.h" // these are dependent on hal
#include "../modules/stm32ll-lib/src/stdstm32-eeprom.h"
#include "../modules/stm32ll-lib/src/stdstm32-spi.h"
#ifdef USE_SX2
#include "../modules/stm32ll-lib/src/stdstm32-spib.h"
#endif
#ifdef USE_SERIAL
#include "../modules/stm32ll-lib/src/stdstm32-uartb.h"
#endif
#ifdef USE_SERIAL_OUT2
#include "../modules/stm32ll-lib/src/stdstm32-uart.h"
#endif
#ifdef USE_DEBUG
#ifdef DEVICE_HAS_DEBUG_SWUART
#include "../modules/stm32ll-lib/src/stdstm32-uart-sw.h"
#else
#include "../modules/stm32ll-lib/src/stdstm32-uartf.h"
#endif
#endif
#ifdef USE_I2C
#include "../modules/stm32ll-lib/src/stdstm32-i2c.h"
#endif
#include "../common/hal/timer.h"
#include "powerup.h"
#include "rxclock.h"

#endif //#if defined ESP8266 || defined ESP32

#include "../common/mavlink/fmav.h"
#include "../common/setup.h"
#include "../common/common.h"

// TetherLRS: what this image is, for the tool to read from a flash it reached through the ROM bootloader
#include "../common/tlrs_marker.h"
const char tlrs_marker[] = TLRS_MARKER("Rx");
const char* volatile tlrs_marker_ref = tlrs_marker; // read at startup: the linker must keep the text
#include "../common/diversity.h"
#ifdef DEVICE_HAS_ANTENNA_SWITCH
#include "../common/antenna_switch.h"
#endif
#include "../common/arq.h"
#include "../common/bond.h"
#include "../common/crypto.h"
//#include "../common/time_stats.h" // un-comment if you want to use
//#include "../common/test.h" // un-comment if you want to compile for board test



#include "../common/libs/fifo.h"

tFifo<uint8_t, 512> loop_fifo; // Rx Test loopback: what came down waits here to go back up

tRxClock rxclock;
tPowerupCounter powerup;
tRDiversity rdiversity;
tTDiversity tdiversity;
#ifdef DEVICE_HAS_ANTENNA_SWITCH
tAntennaSwitch antsw;
#endif
tLinkSender sender; // what goes up: lane A, and lane B of bonded radios
tArqReceiver rarq[LINK_LANE_NUM]; // what came down
tShareRx share;
tCrypto crypto;


// is required in bind.h
void clock_reset(void) { rxclock.Heard(RX_LATE_US); }


// what no one can tell beforehand, even if not every chip has true random numbers
uint32_t device_random(void)
{
#if defined ESP32
    return esp_random();
#elif defined ESP8266
    return RANDOM_REG32;
#else
    return SysTick->VAL;
#endif
}


//-------------------------------------------------------
// MAVLink & MSP & DroneCAN
//-------------------------------------------------------

#include "mavlink_interface_rx.h"

tRxMavlink mavlink;

#include "msp_interface_rx.h"

tRxMsp msp;

#include "serial_out2.h"
tRxSerialOut2 serial_out2;
#include "sx_serial_interface_rx.h"

tRxSxSerial sx_serial;

#include "rx_cli.h"

tRxCli rxcli;

void rxcli_handle_cmd_long(fmav_message_t* const msg) { rxcli.HandleCmdLong(msg); }
void rxcli_listen(const uint8_t* const buf, uint16_t len) { rxcli.Listen(buf, len); }

#include "dronecan_interface_rx.h"

tRxDroneCan dronecan;


//-------------------------------------------------------
// Init
//-------------------------------------------------------

// when the receiver answers a frame: later by its slot when there are several (up to about 200 ms)
uint32_t rxclock_shift_us(void)
{
    uint32_t shift_us = RX_ANSWER_US;
    if (Config.RxSlot < Config.RxCount) shift_us += Config.RxSlot * Config.SlotPeriod_ms * 1000;
    return shift_us;
}


void init_hw(void)
{
    delay_init();
    systembootloader_init(); // after delay_init() since it may need delay
    timer_init();

    leds_init();
    button_init();


    fan.Init();
    dbg.Init();

    sx.Init();
    sx2.Init();

    setup_init();
    powerup.Init();

    rxclock.Init(Config.frame_rate_ms, rxclock_shift_us()); // rxclock needs Config, so call after setup_init()

    uartb_port.Init();
    dronecan_port.Init();
    Serials.Init(Setup.Rx.SerialPort, Config.SerialBaudrate);
    serial_out2.Init(Setup.Rx.SerialOut2, Config.SerialBaudrate2);
    dronecan.Init(Setup.Rx.SerialPort); // after delay_init() since it needs delay
}


//-------------------------------------------------------
// SX12xx
//-------------------------------------------------------

// the interrupts only mark, the loop reads the radio: two radios on one SPI bus must not talk over each other
volatile bool irq_pending;
volatile bool irq2_pending;
#ifdef STM32WL
volatile uint32_t irq_status_isr;
#endif
uint32_t irq_status;
uint32_t irq2_status;

IRQHANDLER(
void SX_DIO_EXTI_IRQHandler(void)
{
    sx_dio_exti_isr_clearflag();
    rxclock_mark();
#ifdef STM32WL // level triggered: it would fire again until the radio's flags are cleared; this radio has its own SPI
    irq_status_isr = sx.GetAndClearIrqStatus(SX_IRQ_ALL);
#endif
    irq_pending = true;
})
#ifdef USE_SX2
IRQHANDLER(
void SX2_DIO_EXTI_IRQHandler(void)
{
    sx2_dio_exti_isr_clearflag();
    rxclock_mark();
    irq2_pending = true;
})
#endif


void irq_clear(void)
{
    irq_pending = irq2_pending = false;
    irq_status = irq2_status = 0;
}


void irq_read(void)
{
    if (irq_pending) {
        irq_pending = false; // before the read, so an interrupt during it is not lost
#ifdef STM32WL
        irq_status = irq_status_isr;
#else
        irq_status = sx.GetAndClearIrqStatus(SX_IRQ_ALL);
#endif
        if (irq_status & SX_IRQ_RX_DONE) {
            if (bind.IsInBind()) {
                uint64_t bind_signature;
                sx.ReadBuffer(0, (uint8_t*)&bind_signature, 8);
                if (bind_signature != bind.TxSignature) irq_status = 0; // not binding frame, so ignore it
            } else {
                uint16_t sync_word;
                sx.ReadBuffer(0, (uint8_t*)&sync_word, 2); // rxStartBufferPointer is always 0, so no need for sx.GetRxBufferStatus()
                if (sync_word != Config.FrameSyncWord) irq_status = 0; // not for us, so ignore it
            }
        }
    }
#ifdef USE_SX2
    if (irq2_pending) {
        irq2_pending = false;
        irq2_status = sx2.GetAndClearIrqStatus(SX2_IRQ_ALL);
        if (irq2_status & SX2_IRQ_RX_DONE) {
            if (bind.IsInBind()) {
                uint64_t bind_signature;
                sx2.ReadBuffer(0, (uint8_t*)&bind_signature, 8);
                if (bind_signature != bind.TxSignature) irq2_status = 0;
            } else {
                uint16_t sync_word;
                sx2.ReadBuffer(0, (uint8_t*)&sync_word, 2);
                if (sync_word != Config.FrameSyncWord) irq2_status = 0;
            }
        }
    }
#endif
}


uint8_t link_rx1_status;
uint8_t link_rx2_status;
bool rx_silent; // the Tx's last frame said Downlink off; frames keep saying it, so nothing is stored
bool bond_single_rx; // bonded radios: the Tx's last frame said one frame goes out on both; mirrored in the replies
uint8_t rx_silent_missed[LINK_LANE_NUM]; // frames missed in a row where the Tx sends one way
tBondReorder bond; // the Tx's lanes, put out in order


bool rx_lanes(void) { return Config.Bonded && !bond_single_rx; }


// the data a cycle carries, for the autopilot's flow control: up it is what the last answers had room for, on average,
// and at most a whole cycle's when the other end has none
uint16_t link_data_up_x8;

uint16_t rx_link_data_up(void) { return link_data_up_x8 / 8; }

uint16_t rx_link_data_max(void) { return (share.Conf().cap - share.Conf().empty) * ((rx_lanes()) ? 2 : 1); }


// what came down goes out of the serial port, or back up with the loopback test
void rx_output(uint8_t* const data, uint8_t len)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) {
        loop_fifo.PutBuf(data, len);
    } else {
        sx_serial.putbuf(data, len);
    }
}


//-- Tx/Rx cmd frame handling

uint8_t link_task;
bool link_hello; // the Tx has to name this receiver's random before its keys count: tell it
bool doParamsStore;
bool doLinkRestart; // Mode = auto: the link restarts with mode_auto_current
bool link_restart_after_ack; // the answer naming the new mode went out: restart once the Tx has it
uint8_t mode_auto_lost_s;


void link_task_init(void)
{
    link_task = LINK_TASK_NONE;
    link_hello = false;

    doParamsStore = false;
    doLinkRestart = false;
    link_restart_after_ack = false;
    mode_auto_lost_s = 0;
    mode_auto_pending = MODE_AUTO;
}


// a frame from the Tx without a command tells that it has the answer, and so does the end of the link
void link_task_reset(void) { link_task = LINK_TASK_NONE; }


bool frame_for_me(tFrame* const frame) // the receiver its command and the reception it reports are for
{
    return !Config.LinkHeader || ((frame_link_header(frame) >> LINK_HDR_TX_SLOT_SHIFT) & LINK_HDR_SLOT_MASK) == Config.RxSlot;
}


void process_received_txcmdframe(tFrame* const frame)
{
uint8_t* data = frame_data(frame);

    // with several receivers a command is for one of them, or for all with the settings of the one it names
    bool for_me = frame_for_me(frame);
    if (!for_me && !(frame_link_header(frame) & LINK_HDR_TX_ALL)) return;

    switch (data[0]) {
    case FRAME_CMD_GET_RX_SETUPDATA:
        if (!for_me) break;
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break;
    case FRAME_CMD_SET_RX_PARAMS:
        unpack_txcmdframe_setrxparams(data, for_me); // the others take the common ones
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break;
    case FRAME_CMD_STORE_RX_PARAMS:
        doParamsStore = true;
        break;
    case FRAME_CMD_GET_RX_SETUPDATA_WRELOAD:
        if (!for_me) break;
        setup_reload();
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break;
    case FRAME_CMD_SET_LINK: {
        if (!for_me) break;
        // Mode = auto: the mode and band to restart with; the answer names them, the restart waits for the Tx to have
        // the answer; a band or mode this receiver cannot run is not taken, and the answer says none
        uint8_t mode = data[1];
        uint8_t band = data[2];
        bool band_ok = (band == Config.Band1) || (band == Config.Band2);
        if (Config.ModeAuto && band_ok && mode < MODE_AUTO && (mode_mask_for_band(band, Config.Region) & (1 << mode))) {
            mode_auto_pending = mode;
            band_auto_pending = band;
        } else {
            mode_auto_pending = MODE_AUTO;
        }
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        break; }
    }
}


// the Tx's STARTUP with the session's keys: true when it is from the Tx and for this receiver
bool process_received_startup(tFrame* const frame)
{
uint8_t* data = frame_data(frame);

    if (data[0] != FRAME_CMD_GET_RX_SETUPDATA_STARTUP || frame->data_len != 1 + CRYPTO_STARTUP_LEN) return false;

    switch (crypto.OpenStartup(data + 1, (Config.LinkHeader) ? Config.RxSlot : 0, connected())) {
    case CRYPTO_STARTUP_ASK:
        link_hello = true;
        return !connected(); // it can be a recorded one, a link does not live on it
    case CRYPTO_STARTUP_SAME:
    case CRYPTO_STARTUP_NEW_KEYS:
        Config.SessionRandom = crypto.SessionRandom(); // only for reporting
        link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
        return true;
    }
    return false;
}


// bonded lanes bring two frames a cycle: the LQ counts the cycle once
bool lq_frame_counted, lq_valid_counted, lq_serial_counted;


//-- normal Tx, Rx frames handling
// transmit
//   -> prepare_transmit_frame(antenna)      what goes up: the hello, a payload, or an empty frame; one per lane
//   -> do_transmit(antenna)
// receive
//   isr:        -> irq_pending, irq_read() -> irq_status
//   isr loop:   -> link_rx1/2_status = do_receive(antenna, do_clock_reset)
//   post loop:  -> handle_receive(antenna, lane) or handle_receive_none(lane)
//                  if valid -> process_received_frame(frame, lane) or process_received_startup(frame)

// the data to send up: from the serial port, or what came down with the loopback test
uint8_t rx_read_payload(uint8_t* const payload, uint8_t len_max)
{
    if (Setup.Rx.Test == RX_TEST_LOOPBACK) { // the tool's benchmark: what came down goes back up
        sx_serial.discard();
        return loop_fifo.GetBuf(payload, len_max);
    }
    return sx_serial.getbuf(payload, len_max);
}


uint16_t rx_payload_waiting(void)
{
    if (!connected()) return 0;
    return (Setup.Rx.Test == RX_TEST_LOOPBACK) ? loop_fifo.Available() : sx_serial.queued();
}


void set_transmit_status(tFrame* const frame, uint8_t antenna)
{
    frame->rx.antenna = stats.last_antenna;
    frame->rx.transmit_antenna = antenna;
    frame->rx.rssi_u7 = rssi_u7_from_i8(stats.GetLastRssi());
    frame->rx.LQ_link = stats.GetLQ_link();
    frame->rx.LQ_serial = stats.GetLQ_serial();
    frame->rx.power_code = rfpower.Code();
    frame->rx.queued = 0;

    uint8_t link_header = Config.RxSlot & LINK_HDR_RX_SLOT_MASK;
    if (Config.Bonded && bond_single_rx) {
        link_header |= LINK_HDR_BOND_SINGLE | (rarq[LINK_LANE_B].seq << LINK_HDR_RX_ACK_B_SHIFT);
    }
    frame_set_link_header(frame, link_header);
}


// the random the Tx's next STARTUP has to name
void prepare_transmit_hello(uint8_t antenna)
{
tFrame* frame = &outFrame[LINK_LANE_A];

    uint32_t noise[4] = { micros16(), millis32(), device_random(), (uint32_t)stats.GetLastRssi() ^ ((uint32_t)stats.GetLastSnr() << 8) };
    uint64_t hello = crypto.Hello(noise);

    set_transmit_status(frame, antenna);
    frame->rx.kind = FRAME_KIND_PLAIN;
    frame_data(frame)[0] = FRAME_CMD_RX_HELLO;
    memcpy(frame_data(frame) + 1, &hello, 8);
    frame_close(frame, LINK_LANE_A, 1 + 8);
    link_hello = false;
}


void prepare_transmit_frame(uint8_t antenna)
{
    bool lanes = rx_lanes(); // a frame per lane, as the Tx runs them

    stats.last_transmit_antenna = antenna;

    if (link_restart_after_ack && sender.arq[LINK_LANE_A].acked) { // the Tx has the answer naming the new mode: restart with it
        link_restart_after_ack = false;
        doLinkRestart = true;
    }

    uint8_t data_room = share.Room() - frame_layout.empty;
    uint8_t data_max = share.Limit() - frame_layout.empty;
    link_data_up_x8 += data_max * ((lanes) ? 2 : 1) - link_data_up_x8 / 8;

    // the Tx alone hears it, whatever the number of receivers
    sender.SetTries(link_tries(Config.Mode, Setup.Rx.SerialLinkMode == SERIAL_LINK_MODE_TRANSPARENT, lanes, stats.GetFrameCnt()));

    if (sender.Free(lanes)) {
        if (link_task == LINK_TASK_RX_SEND_RX_SETUPDATA) {
            sender.LoadCmd(lanes, pack_rxcmdframe_rxsetupdata(sender.Data(LINK_LANE_A)));
            if (mode_auto_pending != MODE_AUTO) link_restart_after_ack = true;
        } else
        if (doLinkRestart) { // no data into the last frame before the link restarts, it would be lost
        } else
        if (connected()) {
            if (sender.Load(lanes, data_max, rx_read_payload)) {
                stats.bytes_transmitted.Add(sender.Len(LINK_LANE_A) + ((lanes) ? sender.Len(LINK_LANE_B) : 0));
            }
        } else {
            sx_serial.discard();
        }
    }

    // what the ground has to leave room for: a payload that does not fit now, else what waits
    bool pending = sender.Pending(LINK_LANE_A);
    bool fits = sender.Fits(LINK_LANE_A, data_room);
    uint16_t queued = rx_payload_waiting();
    if (pending && !fits) {
        queued = sender.Len(LINK_LANE_A);
    } else
    if (!pending && queued > share.Conf().half - frame_layout.empty) {
        queued = share.Conf().half - frame_layout.empty;
    }
    queued = (queued + FRAME_QUEUED_UNIT - 1) / FRAME_QUEUED_UNIT;
    if (queued > FRAME_QUEUED_MAX) queued = FRAME_QUEUED_MAX;
    share.Told(queued * FRAME_QUEUED_UNIT);

    if (!pending || (fits && !sender.arq[LINK_LANE_A].tries)) {
        stats.cntFrameTransmitted();
        if (connected()) stats.serial_data_transmitted.Inc();
    } else {
        stats.cntFrameSkipped();
    }

    for (uint8_t lane = 0; lane < ((lanes) ? LINK_LANE_NUM : 1); lane++) {
        tFrame* frame = &outFrame[lane];
        set_transmit_status(frame, (lane == LINK_LANE_A) ? antenna : ANTENNA_2);
        frame->rx.queued = queued;
        frame_fill(frame, &sender, lane, rarq[lane].seq, data_room);
    }
}


void parsers_frame_lost(void)
{
    mavlink.FrameLost();
    msp.FrameLost();
}


void process_received_frame(tFrame* const frame, uint8_t lane)
{
    if (frame_for_me(frame)) {
        stats.received_antenna = frame->tx.antenna;
        stats.received_transmit_antenna = frame->tx.transmit_antenna;
        stats.received_rssi = rssi_i8_from_u7(frame->tx.rssi_u7);
    }
    stats.received_LQ_serial = frame->tx.LQ_serial;
    rx_silent = frame->tx.rx_silent;

    // bonded: the Tx says how its frames go, a lane each or one on both
    if (Config.Bonded) {
        bool single = (frame_link_header(frame) & LINK_HDR_BOND_SINGLE) != 0;
        if (single != bond_single_rx) {
            bond_single_rx = single;
            if (single) {
                sender.ToSingle();
            } else {
                sender.ToLanes();
                rarq[LINK_LANE_B] = rarq[LINK_LANE_A]; // the lanes' payloads pair by their number
            }
        }
        if (single) sender.Answer(LINK_LANE_B, sender.arq[LINK_LANE_B].Has(frame_ack(frame, 1)));
    }

    uint8_t ack = frame_ack(frame, (Config.RxCount > 1) ? Config.RxSlot : 0);
    if (!connected()) {
        sender.Drop();
        sender.Skip(ack);
    }
    sender.Answer(lane, sender.arq[lane].Has(ack));

    bool is_cmd = (frame->tx.kind == FRAME_KIND_CMD);
    bool is_new = false;
    if (is_cmd || (frame->tx.kind == FRAME_KIND_DATA && connected())) {
        is_new = rarq[lane].Payload(frame->tx.seq_no);
        if (rarq[lane].lost) parsers_frame_lost(); // before the data after the gap gets to them
    }

    if (is_cmd) {
        if (is_new) process_received_txcmdframe(frame);
        return;
    }

    // no command: the Tx has its answer, on lane A, lane B carries data beside lane A's commands; and a link change still
    // waiting was given up, since after a change the Tx sends one more SET_LINK and restarts
    if (lane == LINK_LANE_A) {
        link_task_reset();
        mode_auto_pending = MODE_AUTO;
        link_restart_after_ack = false;
    }

    if (!connected()) return;
    if (is_new) {
        if (Config.Bonded) {
            bond.Accepted(lane, frame->tx.seq_no, frame_data(frame), frame->data_len);
        } else {
            rx_output(frame_data(frame), frame->data_len);
        }
        stats.bytes_received.Add(frame->data_len);
    }
    if ((is_new || frame->tx.kind == FRAME_KIND_EMPTY) && !lq_serial_counted) {
        stats.serial_data_received.Inc();
        lq_serial_counted = true;
    }
}


//-- transmit/receive handling api

void do_transmit(uint8_t antenna) // we send a frame to transmitter
{
    if (bind.IsInBind()) {
        bind.do_transmit(antenna);
        return;
    }

    // to test asymmetric connection, fake the frame, to no send doesn't work as it blocks the sx
    sxSendOutFrames(antenna, rx_lanes() && outFrame[LINK_LANE_A].rx.kind != FRAME_KIND_PLAIN, SEND_FRAME_TMO_MS);
}


// called in isr loop
uint8_t do_receive(uint8_t antenna, bool do_clock_reset) // we receive a frame from receiver
{
uint8_t res;
uint8_t rx_status = RX_STATUS_INVALID; // this also signals that a frame was received

    if (bind.IsInBind()) {
        return bind.do_receive(antenna, do_clock_reset);
    }

    // we could save 2 byte's time by not reading sync_word again, but hey
    tFrame* frame = in_frame(antenna);
    uint8_t len = sxReadFrame(antenna, FRAME_AIR(frame), FRAME_LEN_MAX);
    res = frame_check(frame, len);

    if (res != CHECK_OK) {
        DBG_MAIN(dbg.puts("fail ");dbg.putc('\n');)
dbg.puts("fail a");dbg.putc(antenna+'0');dbg.puts(" ");dbg.puts(u8toHEX_s(res));dbg.putc('\n');
    }

    // must not happen !
    // it can happen though, I've observed it on R9, maybe if in the ca 1 ms after receive the sx starts receiving something?
    if (res == CHECK_ERROR_SYNCWORD) { FAIL_WMSG("do_receive() CHECK_ERROR_SYNCWORD"); return RX_STATUS_INVALID; }

    // can be CHECK_ERROR_HEADER, CHECK_ERROR_CRC, CHECK_OK

    if (res == CHECK_OK) {
        if (do_clock_reset) rxclock.Heard(RX_LATE_US + (int32_t)radio_toa_us(antenna, Config.FrameLenHalf) - (int32_t)radio_toa_us(antenna, len), Config.ReplyNominal);
        rx_status = RX_STATUS_VALID;
    }

    // we want to have the rssi,snr stats even if it's a bad packet
    sxGetPacketStatus(antenna, &stats);

    return rx_status; // INVALID, VALID
}


uint8_t heard_len; // of the cycle's frame, 0: none


// called in doPostReceive loop
void handle_receive_none(uint8_t lane) // nothing came, or nothing of the Tx
{
    sender.NoAnswer(lane);

    // one way nothing is sent again: after a gap as long as the numbers go round, the same number is a new payload
    if (rx_silent && rx_silent_missed[lane] < ARQ_SEQ_MASK) {
        rx_silent_missed[lane]++;
        if (rx_silent_missed[lane] == ARQ_SEQ_MASK) rarq[lane].Drop();
    }
}


// called in doPostReceive loop; lane: whose ARQ the frame feeds, A unless the radios run bonded lanes
bool handle_receive(uint8_t antenna, uint8_t lane) // RX_STATUS_INVALID, RX_STATUS_VALID
{
uint8_t rx_status = (antenna == ANTENNA_1) ? link_rx1_status : link_rx2_status;
tFrame* frame = in_frame(antenna);

    if (bind.IsInBind()) {
        bind.handle_receive(antenna, rx_status);
        return true;
    }

    if (rx_status < RX_STATUS_INVALID) { // = RX_STATUS_NONE, must not happen
        FAIL_WSTATE(BLINK_4, "rx_status failure", 0,0, link_rx1_status, link_rx2_status);
    }

    // for all received frames
    stats.last_antenna = antenna;
    if (!lq_frame_counted) { stats.doFrameReceived(); lq_frame_counted = true; }

    uint8_t opened = (rx_status == RX_STATUS_VALID) ? frame_open(frame, 0, lane) : FRAME_OPEN_BAD;
    if (opened == FRAME_OPEN_BAD) {
        handle_receive_none(lane);
        return false;
    }

    // of a frame of the key exchange the header is believed only this, and only until there is a link
    stats.received_fhss_index_band = frame->tx.fhss_index_band;
    stats.received_fhss_index = frame->tx.fhss_index;

    if (opened == FRAME_OPEN_PLAIN) {
        if (!connected()) rx_silent = frame->tx.rx_silent;
        sender.NoAnswer(lane);
        if (!process_received_startup(frame)) return false;
    } else {
        rx_silent_missed[lane] = 0;
        process_received_frame(frame, lane);
    }

    heard_len = frame->len;
    if (!lq_valid_counted) { stats.doValidFrameReceived(); lq_valid_counted = true; }
    return true;
}


//##############################################################################################################
//*******************************************************
// MAIN routine
//*******************************************************

uint16_t tick_1hz;
uint16_t tick_1hz_commensurate;

uint8_t link_state;
uint8_t link_tx_status;
uint8_t connect_state;
uint16_t connect_tmo_cnt;
uint8_t connect_sync_cnt;
uint8_t connect_fhss_index_band_seen;
uint8_t connect_listen_cnt;
bool connect_occured_once;

uint8_t doPostReceive2_cnt;
bool doPostReceive2;


bool connected(void)
{
    return (connect_state == CONNECT_STATE_CONNECTED);
}


// the link's state, at a restart of the controller and of the link alone
void link_init(void)
{
    fhss.Init(&Config.Fhss, &Config.Fhss2);
    fhss.Start();
    rfpower.Init();
    regulatory.Init();

    sx.SetRfFrequency(fhss.GetCurrFreq());
    sx2.SetRfFrequency(fhss.GetCurrFreq2());

    doPostReceive2_cnt = 0;
    doPostReceive2 = false;
    link_state = LINK_STATE_RECEIVE;
    connect_state = CONNECT_STATE_LISTEN;
    connect_tmo_cnt = 0;
    connect_sync_cnt = 0;
    connect_fhss_index_band_seen = 0;
    connect_listen_cnt = 0;
    connect_occured_once = false;
    link_rx1_status = link_rx2_status = RX_STATUS_NONE;
    link_tx_status = TX_STATUS_NONE;
    link_task_init();

    stats.Init(Config.LQAveragingPeriod, Config.frame_rate_hz, Config.frame_rate_ms);
    rdiversity.Init();
    tdiversity.Init(Config.frame_rate_ms);
#ifdef DEVICE_HAS_ANTENNA_SWITCH
    antsw.Init();
#endif
    frame_layout_init();
    share.Init(frame_share_conf());
    sender.Init();
    for (uint8_t lane = 0; lane < LINK_LANE_NUM; lane++) {
        rarq[lane].Init();
        rx_silent_missed[lane] = 0;
    }
    link_data_up_x8 = 8 * rx_link_data_max();
    bond_single_rx = false;
    rx_silent = false;
    bond.Init(rx_output);
    crypto.Restart();
}


// Mode = auto's steps: the link alone starts again, in mode_auto_current; the sessions on the serial ports and the
// setup in RAM, stored or not, stay as they are
void link_restart(void)
{
    sx.SetToIdle();
    sx2.SetToIdle();

    setup_configure_link();
    rxclock.SetPeriod(Config.frame_rate_ms);
    rxclock.SetShift(rxclock_shift_us());
    rxclock.Reset();
    doPostReceive = false;

    IF_SX(sx.StartUp(&Config.Sx)); // a radio the link needs now and not started yet: StartUp is a no-op once started
    IF_SX2(sx2.StartUp(&Config.Sx2));
    IF_SX(sx.Configure(&Config.Sx)); // from standby, as Configure begins
    IF_SX2(sx2.Configure(&Config.Sx2));
    irq_clear();
    link_init();

    mavlink.LinkRestarted();
    msp.FrameLost();
    fan.SetPower(SX_OR_SX2(sx.RfPower_dbm(),sx2.RfPower_dbm()));
}


void main_loop(void)
{
#ifdef BOARD_TEST_H
    main_test();
#endif
INITCONTROLLER_ONCE
    safe_start_init();
    usb_port.InitOnce();
    stack_check_init();
RESTARTCONTROLLER
    init_hw();
    DBG_MAIN(dbg.puts("\n\n\nHello\n\n");)

    // startup sign of life
    leds.Init();
    (void)tlrs_marker_ref;

    // start up sx
    if (!sx.isOk()) { FAILALWAYS(BLINK_RD_GR_OFF, "Sx not ok"); } // fail!
    if (!sx2.isOk()) { FAILALWAYS(BLINK_GR_RD_OFF, "Sx2 not ok"); } // fail!
    irq_clear();
    IF_SX(sx.StartUp(&Config.Sx));
    IF_SX2(sx2.StartUp(&Config.Sx2));
    bind.Init();
    crypto.Init(tCrypto::RX,
        Setup.Common[0].BindPhrase, Setup.peer_uid[0], Setup.tx_random[0],
        Setup.Common[0].Privacy, Setup.LinkKey);
    link_init();

    loop_fifo.Init();
    mavlink.Init();
    rxcli.Init();
    msp.Init();
    sx_serial.Init();
    fan.SetPower(SX_OR_SX2(sx.RfPower_dbm(),sx2.RfPower_dbm()));
    dronecan.Start();

    tick_1hz = 0;
    tick_1hz_commensurate = 0;
    resetSysTask(); // helps in avoiding too short first loop
INITCONTROLLER_END

    //-- SysTask handling

    if (doSysTask()) {
        serial_poll();

        if (connect_tmo_cnt) {
            connect_tmo_cnt--;
        }

        leds.Tick_ms(connected());

        DECc(tick_1hz, SYSTICK_DELAY_MS(1000));

        if (!connect_occured_once) bind.AutoBind();
        bind.Tick_ms();
        fan.SetPower(SX_OR_SX2(sx.RfPower_dbm(),sx2.RfPower_dbm()));
        fan.Tick_ms();
        dronecan.Tick_ms();

        if (!tick_1hz) {
            dbg.puts(".");
/*            dbg.puts("\nRX: ");
            dbg.puts(u8toBCD_s(stats.GetLQ_link())); dbg.putc(',');
            dbg.puts(u8toBCD_s(stats.GetLQ_serial()));
            dbg.puts(" (");
            dbg.puts(u8toBCD_s(stats.frames_received.GetLQ())); dbg.putc(',');
            dbg.puts(u8toBCD_s(stats.valid_frames_received.GetLQ()));
            dbg.puts("),");
            dbg.puts(u8toBCD_s(stats.received_LQ_serial)); dbg.puts(", ");

            dbg.puts(s8toBCD_s(stats.last_rssi1)); dbg.putc(',');
            dbg.puts(s8toBCD_s(stats.received_rssi)); dbg.puts(", ");
            dbg.puts(s8toBCD_s(stats.last_snr1)); dbg.puts("; ");

            dbg.puts(u16toBCD_s(stats.bytes_transmitted.GetBytesPerSec())); dbg.puts(", ");
            dbg.puts(u16toBCD_s(stats.bytes_received.GetBytesPerSec())); dbg.puts("; "); */
        }
    }

    //-- SX handling

    switch (link_state) {
    case LINK_STATE_RECEIVE:
        if (connect_state >= CONNECT_STATE_SYNC) { // we hop only if not in listen
            fhss.HopToNext();
        }
        sx.SetRfFrequency(fhss.GetCurrFreq());
        sx2.SetRfFrequency(fhss.GetCurrFreq2());
        IF_ANTENNA1(sx.SetToRx());
        IF_ANTENNA2(sx2.SetToRx());
        link_state = LINK_STATE_RECEIVE_WAIT;
        link_rx1_status = link_rx2_status = RX_STATUS_NONE;
        irq_clear();
        DBG_MAIN_SLIM(dbg.puts("\n>");)
        break;

    case LINK_STATE_TRANSMIT: {
        // Rx Downlink off: beside a receiver that answers; a slot beyond Rx Count has no reply window either
        bool silent = (rx_silent || Setup.Rx.Downlink == RX_DOWNLINK_OFF || Config.RxSlot >= Config.RxCount) && !bind.IsInBind();
        uint8_t ant = tdiversity.Antenna();
        bool go = false;
        if (silent) {
            sx_serial.discard(); // or the autopilot's old data would go out once the downlink is back
            if (rx_silent) share.Told(0); // the cycle is all the Tx's
        } else {
            rfpower.Update();
            if (bind.IsInBind()) {
                go = transmit_go(ant, FRAME_TX_RX_LEN, FRAME_TX_RX_LEN);
            } else {
                if (link_hello || !crypto.SessionKeys()) prepare_transmit_hello(ant); else prepare_transmit_frame(ant);
                go = transmit_go(ant, outFrame[LINK_LANE_A].len, outFrame[(rx_lanes()) ? LINK_LANE_B : LINK_LANE_A].len);
                if (!go) out_frames_held(&sender, rx_lanes());
            }
        }
        if (share.GroundLong() && !bind.IsInBind()) { // the next frame may end that much later
            rxclock.Wait(link_toa_us(share.Conf().cap) - link_toa_us(share.Conf().half));
        }
        if (!go) {
            link_state = LINK_STATE_RECEIVE;
            break;
        }
        do_transmit(ant);
        link_state = LINK_STATE_TRANSMIT_WAIT;
        link_tx_status = TX_STATUS_NONE;
        irq_clear(); // important, in low connection condition, RxDone isr could trigger
        DBG_MAIN_SLIM(dbg.puts("t");)
        break; }
    }//end of switch(link_state)

    irq_read();

IF_SX(
    if (irq_status) {
        if (link_state == LINK_STATE_TRANSMIT_WAIT) {
            if (irq_status & SX_IRQ_TX_DONE) {
                irq_status = 0;
                link_tx_status |= TX_STATUS_TX1_DONE;
                if (!Config.TransmitBoth || (link_tx_status & TX_STATUS_TX2_DONE)) { link_state = LINK_STATE_RECEIVE; }
                DBG_MAIN_SLIM(dbg.puts("1<");)
            }
        } else
        if (link_state == LINK_STATE_RECEIVE_WAIT) {
            if (irq_status & SX_IRQ_RX_DONE) {
                irq_status = 0;
                if (link_rx1_status != RX_STATUS_VALID) { // the cycle's frame stays; what follows are other receivers' replies
                    bool do_clock_reset = (link_rx2_status == RX_STATUS_NONE);
                    link_rx1_status = do_receive(ANTENNA_1, do_clock_reset);
                    if (link_rx1_status == RX_STATUS_VALID) sx.HandleAFC();
                    if (link_rx1_status == RX_STATUS_VALID && Config.RxCount > 1) sx.SetToIdle(); // nothing more for us this cycle
                }
                DBG_MAIN_SLIM(dbg.puts("1!");)
            }
        }

        if (irq_status) { // these should not happen
            if (irq_status & SX_IRQ_TIMEOUT) {
                FAIL_WSTATE(BLINK_COMMON, "IRQ TMO FAIL", irq_status, link_state, link_rx1_status, link_rx2_status);
            }
            if (irq_status & SX_IRQ_RX_DONE) { // R, T, TW
                FAIL_WSTATE(BLINK_RD_GR_OFF, "IRQ RX DONE FAIL", irq_status, link_state, link_rx1_status, link_rx2_status);
            }
            if (irq_status & SX_IRQ_TX_DONE) {
                FAIL_WSTATE(BLINK_GR_RD_OFF, "IRQ TX DONE FAIL", irq_status, link_state, link_rx1_status, link_rx2_status);
            }
            irq_status = 0;
            link_state = LINK_STATE_RECEIVE;
            link_rx1_status = link_rx2_status = RX_STATUS_NONE;
            DBG_MAIN_SLIM(dbg.puts("1?");)
        }
    }//end of if(irq_status)
);
IF_SX2(
    if (irq2_status) {
        if (link_state == LINK_STATE_TRANSMIT_WAIT) {
            if (irq2_status & SX2_IRQ_TX_DONE) {
                irq2_status = 0;
                link_tx_status |= TX_STATUS_TX2_DONE;
                if (!Config.TransmitBoth || (link_tx_status & TX_STATUS_TX1_DONE)) { link_state = LINK_STATE_RECEIVE; }
                DBG_MAIN_SLIM(dbg.puts("2<");)
            }
        } else
        if (link_state == LINK_STATE_RECEIVE_WAIT) {
            if (irq2_status & SX2_IRQ_RX_DONE) {
                irq2_status = 0;
                if (link_rx2_status != RX_STATUS_VALID) {
                    bool do_clock_reset = (link_rx1_status == RX_STATUS_NONE);
                    link_rx2_status = do_receive(ANTENNA_2, do_clock_reset);
                    if (link_rx2_status == RX_STATUS_VALID) sx2.HandleAFC();
                    if (link_rx2_status == RX_STATUS_VALID && Config.RxCount > 1) sx2.SetToIdle();
                }
                DBG_MAIN_SLIM(dbg.puts("2!");)
            }
        }

        if (irq2_status) { // this should not happen
            if (irq2_status & SX2_IRQ_TIMEOUT) {
                FAIL_WSTATE(BLINK_ALTERNATE, "IRQ2 TMO FAIL", irq2_status, link_state, link_rx1_status, link_rx2_status);
            }
            if (irq2_status & SX2_IRQ_RX_DONE) { // R, T, TW
                FAIL_WSTATE(BLINK_RD_GR_ON, "IRQ2 RX DONE FAIL", irq2_status, link_state, link_rx1_status, link_rx2_status);
            }
            if (irq2_status & SX2_IRQ_TX_DONE) {
                FAIL_WSTATE(BLINK_GR_RD_ON, "IRQ2 TX DONE FAIL", irq2_status, link_state, link_rx1_status, link_rx2_status);
            }
            irq2_status = 0;
            link_state = LINK_STATE_RECEIVE;
            link_rx1_status = link_rx2_status = RX_STATUS_NONE;
            DBG_MAIN_SLIM(dbg.puts("2?");)
        }
    }//end of if(irq2_status)
);

    // this happens RX_ANSWER_US after a frame, or 1 ms after one should have been received
    if (doPostReceive && !irq_pending && !irq2_pending) { // a radio's frame that is there belongs to this cycle
        doPostReceive = false;

#ifdef TLRS_TEST_LOSS // bench builds only: so many of 100 frames count as not received
        if (rand() % 100 < TLRS_TEST_LOSS) link_rx1_status = link_rx2_status = RX_STATUS_NONE;
#endif

        bool frame_received, valid_frame_received, invalid_frame_received;
        if (USE_ANTENNA1 && USE_ANTENNA2) {
            frame_received = (link_rx1_status > RX_STATUS_NONE) || (link_rx2_status > RX_STATUS_NONE);
            valid_frame_received = (link_rx1_status > RX_STATUS_INVALID) || (link_rx2_status > RX_STATUS_INVALID);
            invalid_frame_received = frame_received && !valid_frame_received;
        } else if (USE_ANTENNA2) {
            frame_received = (link_rx2_status > RX_STATUS_NONE);
            valid_frame_received = (link_rx2_status > RX_STATUS_INVALID);
            invalid_frame_received = (link_rx2_status == RX_STATUS_INVALID);
        } else { // use antenna1
            frame_received = (link_rx1_status > RX_STATUS_NONE);             // INVALID, VALID
            valid_frame_received = (link_rx1_status > RX_STATUS_INVALID);    // VALID
            invalid_frame_received = (link_rx1_status == RX_STATUS_INVALID); // INVALID, = frame_received && !valid_frame_received
        }

/*dbg.puts("\n> 1: ");
dbg.puts(s8toBCD_s(stats.last_rssi1));
dbg.puts(" 2: ");
dbg.puts(s8toBCD_s(stats.last_rssi2));*/

        // bonded radios: each antenna is a lane, unless the Tx's frames say one went out on both: the better copy then
        bool lanes = false;
        lq_frame_counted = lq_valid_counted = lq_serial_counted = false;
        heard_len = 0;
        if (Config.Bonded) {
            tFrame* frame = (link_rx1_status == RX_STATUS_VALID) ? in_frame(ANTENNA_1) :
                            (link_rx2_status == RX_STATUS_VALID) ? in_frame(ANTENNA_2) : nullptr;
            bool single = bond_single_rx;
            if (frame) single = (frame->status.kind == FRAME_KIND_PLAIN) || (frame_link_header(frame) & LINK_HDR_BOND_SINGLE);
            lanes = !single;
        }

        if (lanes) {
            bool ok_a = false, ok_b = false;
            if (link_rx1_status > RX_STATUS_NONE) ok_a = handle_receive(ANTENNA_1, LINK_LANE_A); else handle_receive_none(LINK_LANE_A);
            if (link_rx2_status > RX_STATUS_NONE) ok_b = handle_receive(ANTENNA_2, LINK_LANE_B); else handle_receive_none(LINK_LANE_B);
            valid_frame_received = ok_a || ok_b;
            invalid_frame_received = frame_received && !valid_frame_received;
        } else
        if (frame_received) { // frame received
            uint8_t antenna = ANTENNA_1;
            if (USE_ANTENNA1 && USE_ANTENNA2) {
                antenna = rdiversity.Antenna(link_rx1_status, link_rx2_status, stats.last_rssi1, stats.last_rssi2);
            } else if (USE_ANTENNA2) {
                antenna = ANTENNA_2;
            }
            bool decrypt_ok = handle_receive(antenna, LINK_LANE_A);
            if (!decrypt_ok) { // if decrypt fails, count it as invalid
                valid_frame_received = false;
                invalid_frame_received = true;
            }
        } else {
            handle_receive_none(LINK_LANE_A);
        }
        if (heard_len) share.Heard(heard_len); else share.Missed();

#ifdef DEVICE_HAS_ANTENNA_SWITCH
        antsw.Update(valid_frame_received, stats.last_rssi1);
#endif

        if (TRANSMIT_USE_ANTENNA1 && TRANSMIT_USE_ANTENNA2) {
            tdiversity.DoEstimate(link_rx1_status, link_rx2_status, stats.last_rssi1, stats.last_rssi2);
        } else if (TRANSMIT_USE_ANTENNA2) {
            tdiversity.SetAntenna(ANTENNA_2);
        } else {
            tdiversity.SetAntenna(ANTENNA_1);
        }

        // serial data is received if !IsInBind() && RX_STATUS_VALID && !FRAME_TYPE_CMD && connected()
        // a missed frame is not lost yet: the ARQ tells the parsers when a payload really went missing

        // check fhss index
        // do it only in LISTEN and SYNC
        // for older versions not supporting the mechanism holds received_fhss_index >= 63
        if ((connect_state <= CONNECT_STATE_SYNC) && valid_frame_received &&
            (stats.received_fhss_index < 63)) { // only when supported by tx, older version don't offer this
            if (stats.received_fhss_index_band == 0) {
                if (fhss.GetCurrI() != stats.received_fhss_index) { // somehow wrong frequency, discard
                    valid_frame_received = false;
                    invalid_frame_received = true;
                    fhss.SetCurrI(stats.received_fhss_index); // set 1st band, should only happen for dual band
                } else { // ok
                    connect_fhss_index_band_seen |= 0x01; // 0 seen
                }
            } else {
                if (fhss.GetCurrI2() != stats.received_fhss_index) { // somehow wrong frequency, so discard
                    valid_frame_received = false;
                    invalid_frame_received = true;
                    fhss.SetCurrI2(stats.received_fhss_index); // set 2nd band, should only happen for dual band
                } else { // ok
                    connect_fhss_index_band_seen |= 0x02; // 1 seen
                }
            }
        }

        if (valid_frame_received) { // valid frame received
            switch (connect_state) {
            case CONNECT_STATE_LISTEN:
                connect_state = CONNECT_STATE_SYNC;
                connect_sync_cnt = 0;
                connect_fhss_index_band_seen = (stats.received_fhss_index < 63) ? 0 : 0x03; // set as seen when mechanism not supported
                break;
            case CONNECT_STATE_SYNC:
                connect_sync_cnt++;
                uint8_t connect_sync_cnt_max = CONNECT_SYNC_CNT;
                if (!connect_occured_once) {
                    connect_sync_cnt_max = Config.connect_sync_cnt_max;
                }
                uint8_t band_seen_needed = (Config.IsDualBand) ? 0x03 : 0x01; // one band: the Tx always reports band 0
                if ((connect_sync_cnt >= connect_sync_cnt_max) && ((connect_fhss_index_band_seen & band_seen_needed) != band_seen_needed)) {
                    connect_sync_cnt = connect_sync_cnt_max - 1; // not yet
                }
                // can't connect if crypto doesn't allow, nor without the keys of a STARTUP; a bind has none
                if (connect_sync_cnt >= connect_sync_cnt_max && (bind.IsInBind() || (crypto.ValidKeys() && crypto.SessionKeys()))) {
                    connect_state = CONNECT_STATE_CONNECTED;
                    connect_occured_once = true;
                    bind.auto_bind_tmo_ms = 0; // the bind after power up is for a receiver that never linked
                }
                break;
            }
            connect_tmo_cnt = CONNECT_TMO_SYSTICKS;

            link_state = LINK_STATE_TRANSMIT; // switch to TX
        }

        // when in listen: we received something, but something wrong, so we need go back to RX
        if ((connect_state == CONNECT_STATE_LISTEN) && invalid_frame_received) {
            link_state = LINK_STATE_RECEIVE;
        }

        // when in listen, slowly loop through frequencies
        if (connect_state == CONNECT_STATE_LISTEN) {
            connect_listen_cnt++;
            if (connect_listen_cnt >= CONNECT_LISTEN_HOP_CNT) {
                fhss.HopToNext();
                connect_listen_cnt = 0;
                link_state = LINK_STATE_RECEIVE; // switch back to RX
            }
            if (fhss.HopToNextBind()) {
                bind.HopToNextBind(fhss.GetCurrBindSetupFrequencyBand());
                link_state = LINK_STATE_RECEIVE; // switch back to RX
            }
        }

        // we just disconnected, or are in sync but don't receive anything
        if ((connect_state >= CONNECT_STATE_SYNC) && !connect_tmo_cnt) {
            // switch to listen state
            // only do it if not in listen, since otherwise it never could reach receive wait and hence never could connect
            connect_state = CONNECT_STATE_LISTEN;
            connect_listen_cnt = 0;
            link_state = LINK_STATE_RECEIVE; // switch back to RX
            // Mode = auto: silent since the answer naming the new mode went out, so the Tx has it and restarted (its
            // last frame, the ack, can be lost or not sent); a Tx that gave the change up sends data frames
            if (link_restart_after_ack) doLinkRestart = true;
        }

        // we didn't receive a valid frame
        if ((connect_state >= CONNECT_STATE_SYNC) && !valid_frame_received) {
            // reset sync counter, relevant if in sync
            // connect_sync_cnt = 0; // NO!! when in sync this means that we need to get five in a row, right!?!
            // switch to transmit state
            // only do it if receiving, else keep it in RX mode, otherwise chances to connect are dim
            // we are on the correct frequency, so no need to hop
            link_state = LINK_STATE_TRANSMIT; // TODO: is superfluous, isn't it? no path for which it would not be TX
        }

        if ((connect_state >= CONNECT_STATE_SYNC) ||
            (link_state == LINK_STATE_RECEIVE) || (link_state == LINK_STATE_TRANSMIT)) {
            sx.SetToIdle();
            sx2.SetToIdle();
        }

        if (connect_state == CONNECT_STATE_LISTEN) {
            link_task = LINK_TASK_RX_SEND_RX_SETUPDATA;
            // any other link change is given up with the link, as the Tx gives it up
            if (!doLinkRestart) {
                mode_auto_pending = MODE_AUTO;
                link_restart_after_ack = false;
            }
        }

        if (!connected()) {
            sender.Drop();
            rarq[LINK_LANE_A].Drop();
            rarq[LINK_LANE_B] = rarq[LINK_LANE_A];
        }

        DECc(tick_1hz_commensurate, Config.frame_rate_hz);
        if (!tick_1hz_commensurate) {
            stats.Update1Hz();
            // a key resumed after a replay counts on from where it was: before its 3 byte nonce wraps the keys go,
            // the Tx deals new ones at the reconnect
            if (crypto.NonceRunsOut()) crypto.Restart();
            // Mode = auto: without a link both ends take turns at the meeting point and where the link went
            if (Config.ModeAuto && !bind.IsInBind()) {
                if (connected()) {
                    mode_auto_lost_s = 0;
                    mode_auto_lost_mode = MODE_AUTO;
                } else if (++mode_auto_lost_s >= mode_auto_revert_s()) {
                    mode_auto_lost_s = 0;
                    mode_auto_pending = MODE_AUTO;
                    if (mode_auto_lost_next()) doLinkRestart = true;
                }
            }
        }
        stats.Next();
        if (!connected()) stats.Clear();

        powerup.Do();
        if (powerup.Task() == POWERUPCNT_TASK_BIND) bind.StartBind();

        bind.Do();
        switch (bind.Task()) {
        case BIND_TASK_CHANGED_TO_BIND:
            mode_auto_current = MODE_AUTO; // after the bind both ends start at the meeting point
            mode_auto_lost_mode = MODE_AUTO;
            band_auto_current = SETUP_FREQUENCY_BAND_NUM;
            bind.ConfigForBind(); // may change Config
            rxclock.SetPeriod(Config.frame_rate_ms);
            rxclock.SetShift(rxclock_shift_us()); // the bind runs with one receiver
            rxclock.Reset();
            fhss.SetToBind(Config.frame_rate_ms); // needs to come after fhss
            leds.SetToBind();
            connect_state = CONNECT_STATE_LISTEN;
            link_state = LINK_STATE_RECEIVE;
            break;
        case BIND_TASK_RX_STORE_PARAMS:
            // is already set in tBindBase::handle_receive()
            //Setup.Common[0].FrequencyBand = fhss.GetCurrBindSetupFrequencyBand();
            doParamsStore = true;
            break;
        }

        doPostReceive2_cnt = 5; // postpone this few loops, to allow link_state changes to be handled

        return; // link state may have changed, process immediately
    }//end of if(doPostReceive)

    safe_start_do();

    if (irq_pending || irq2_pending) return; // a radio waits to be read, process immediately

    //-- Update channels, Out handling, etc

    if (doPostReceive2_cnt) {
        doPostReceive2_cnt--;
        if (!doPostReceive2_cnt) doPostReceive2 = true;
    }
    if (doPostReceive2) {
        doPostReceive2 = false;

        rfpower.Set(Setup.Rx.Power); // the dynamic power below works from it
        if (!bind.IsInBind()) {
            rfpower.Dynamic(Setup.Common[0].DynPower, connected(), stats.received_rssi, stats.received_LQ_serial,
                            sx.ReceiverSensitivity_dbm());
        }
    }//end of if(doPostReceive2)

    //-- Do MAVLink & MSP & DroneCAN, or the settings session, which has the serial to itself

    rxcli.Do(connect_state == CONNECT_STATE_LISTEN && !bind.IsInBind(), connect_state == CONNECT_STATE_LISTEN || bind.IsInBind());
    if (!rxcli.Active()) {
        mavlink.Do();
        msp.Do();
    }
    dronecan.Do();

    //-- Store parameters

    if (rxcli.StoreRequested()) { // the session's copy becomes the setup, and the receiver restarts with it
        delay_ms(50); // its "parameters stored" leaves first
        memcpy(&Setup, rxcli.Copy(), sizeof(tSetup));
        doParamsStore = true;
    }
    if (doParamsStore) {
        sx.SetToIdle();
        sx2.SetToIdle();
        leds.SetToParamStore();
        setup_store();
        GOTO_RESTARTCONTROLLER;
    }

    // Mode = auto: the link restarts with the mode the Tx chose, nothing stored; a bind takes its course first
    if (doLinkRestart && !bind.IsInBind()) {
        if (mode_auto_pending != MODE_AUTO) {
            mode_auto_current = mode_auto_pending;
            band_auto_current = band_auto_pending;
        }
        link_restart();
    }

}//end of main_loop
