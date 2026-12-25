//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// TetherLRS receiver
//*******************************************************


//#define DEBUG_ENABLED // the board's debug port, for development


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
#include "../common/hal/timer.h"
#include "../common/hal/esp-rxclock.h"

#else

#include "../common/hal/glue.h"
#include "../modules/stm32ll-lib/src/stdstm32.h"
#include "../modules/stm32ll-lib/src/stdstm32-peripherals.h"
#include "../modules/stm32ll-lib/src/stdstm32-mcu.h"
#include "../modules/stm32ll-lib/src/stdstm32-dac.h"
#include "../modules/stm32ll-lib/src/stdstm32-stack.h"
#include "../common/thirdparty/stdstm32-exti.h"
#include "../common/thirdparty/stdstm32-trng.h"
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
#include "../common/hal/stm32-uart.h"
#include "../common/hal/stm32-start.h"
#include "rxclock.h"

#endif //#if defined ESP8266 || defined ESP32

#include "../common/mavlink/fmav.h"
#include "../common/config.h"
#include "../common/common.h"
#include "../common/arq.h"
#include "../common/bond.h"
#include "../common/crypto.h"
#include "../common/stream_link.h"
#include "../common/libs/fifo.h"
#include "../common/tlrs_marker.h"

#include "powerup.h"


// what this image is, for the tool to read from a flash it reached through the ROM bootloader
const char tlrs_marker[] = TLRS_MARKER("Rx");
const char* volatile tlrs_marker_ref = tlrs_marker; // read at startup: the linker must keep the text

tRxClock rxclock;
tPowerup powerup;
tCrypto crypto;
tCrypto::tAhead crypto_ahead[2 * LINK_LANE_NUM];


// is required in bind.h
void clock_reset(uint8_t antenna) { rxclock.Heard(antenna, RX_LATE_US); }


// what no one can tell beforehand: true random numbers where the chip has them, else the moment
uint32_t device_random(void)
{
#if defined ESP32
    return esp_random();
#elif defined ESP8266
    return RANDOM_REG32;
#else
    return trng_get32() ^ SysTick->VAL;
#endif
}


//-------------------------------------------------------
// Serial ports, CAN
//-------------------------------------------------------

#include "mavlink_interface_rx.h"
tRxMavlink mavlink;

#include "msp_interface_rx.h"
tRxMsp msp;

union { // one of them is on
    tRxMavlinkMemory mavlink;
    tRxMspMemory msp;
    tSetup rxcli;
} link_memory;

#include "serial_out2.h"
tRxSerialOut2 serial_out2;

#include "sx_serial_interface_rx.h"
tRxSxSerial sx_serial;

#include "rx_cli.h"
tRxCli rxcli;

void rxcli_handle_command(const fmav_command_long_t* const cmd, uint8_t sysid, uint8_t compid) { rxcli.HandleCommand(cmd, sysid, compid); }
void rxcli_listen(const uint8_t* const buf, uint16_t len) { rxcli.Listen(buf, len); }



//-------------------------------------------------------
// Link
//-------------------------------------------------------

#include "rx_update.h"
tRxUpdate rx_update;

tLinkSender sender; // what goes up: lane A, and lane B of bonded radios
tShareRx share;
uint16_t tick_1hz_cycles;

#include "../common/link_move.h"
#include "rx_net.h"
#include "rx_link.h"
#include "rx_connect.h"


//-------------------------------------------------------
// Init
//-------------------------------------------------------

void init_hw(void)
{
    delay_init();
    systembootloader_init(); // after delay_init() since it may need delay
    timer_init();
#if !defined ESP32 && !defined ESP8266
    trng_init();
#endif

    leds_init();
    button_init();

    fan.Init();
    dbg.Init();

    radios_init();

    setup_init();

    rxclock.Init(Config.frame_rate_ms, rxclock_shift_us()); // rxclock needs Config, so call after setup_init()

    uartb_port.Init();
    Serials.Init(Setup.Rx.SerialPort, Config.SerialBaudrate);
    serial_out2.Init(Setup.Rx.SerialOut2, Config.SerialBaudrate2);
    dronecan.Begin(Setup.Rx.SerialPort); // after delay_init() since it needs delay
}


//##############################################################################################################
//*******************************************************
// MAIN routine
//*******************************************************

uint8_t power_update_cnt; // loops until the power is updated: the changes of a cycle come first


void systick_do(void)
{
    serial_poll();
    event_log.Tick_ms(serial_rx_full());

    if (connect_tmo_cnt) connect_tmo_cnt--;

    leds.Tick_ms(connected());

    bind.Tick_ms();
    fan.SetPower(radios_power_dbm());
    fan.Tick_ms();
    dronecan.Tick_ms();
}


void link_state_do(void)
{
    switch (link_state) {
    case LINK_STATE_RECEIVE:
        if (net_on() && net.Busy()) break; // the others have their turns
        if (own_clock_due) {
            if (!cycle_taken) own_clock_back();
            break;
        }
        if (link_move.go) {
            if (!cycle_taken) link_change();
            break; // the next cycle is listened for then
        }
        fhss.HopToNext();
        hopped = true;
        if (net_on()) net.Cycle();
        radios_tune();
        radios_listen();
        link_state = LINK_STATE_RECEIVE_WAIT;
        cycle_clear();
        radios_forget_events();
        break;

    case LINK_STATE_TRANSMIT:
        // Rx Downlink off: beside a receiver that answers; a slot beyond Rx Count has no reply window either
        if ((rx_silent || Setup.Rx.Downlink == RX_DOWNLINK_OFF || Config.RxSlot >= Config.RxCount ||
             rx_keys == RX_KEYS_UNPROVEN || (net_on() && !net.Answers())) && !bind.IsInBind()) {
            if (!net_on() || net.Answers()) sx_serial.discard(); // or the autopilot's old data would go out once the downlink is back
            if (rx_silent) share.Told(0); // the cycle is all the Tx's
        } else {
            answer_prepare(tdiversity.Antenna());
        }
        link_state = LINK_STATE_TRANSMIT_SEND;
        break;
    }
}


// the cycle's time has come: RX_ANSWER_US after the frame's end, in this receiver's slot
void cycle_time(void)
{
    cycle_taken = false;
    if (link_state != LINK_STATE_TRANSMIT_SEND) return;

    bool sending = answer_send(!cycles_missed);
    if (share.GroundLong() && !bind.IsInBind()) { // the next frame may end that much later
        rxclock.Wait(link_toa_us(share.Conf().cap) - link_toa_us(share.Conf().half));
    }
    link_state = (sending) ? LINK_STATE_TRANSMIT_WAIT : LINK_STATE_RECEIVE;
    link_sent = radios_stuck(); // nobody waits for that one's frame
    radios_forget_events(); // a frame that came at the last moment
}


void main_loop(void)
{
INITCONTROLLER_ONCE
    safe_start_init();
    powerup.Init(!safe_start_bad);
    event_log.Start();
    rx_update.Start();
    usb_port.InitOnce();
    stack_check_init();
RESTARTCONTROLLER
    init_hw();
    leds.Init(); // startup sign of life
    (void)tlrs_marker_ref;

    radios_check();
    radios_start();
    bind.Init();
    crypto.Store(crypto_ahead, LINK_LANE_NUM, LINK_LANE_NUM);
    crypto.Init(tCrypto::RX, Setup.Common[0].BindPhrase, Setup.bind_key[0], Setup.LinkKey, Setup.Common[0].Privacy);
    crypto.one_way_count = Setup.OneWayCount;
    link_init();

    loop_fifo.Init();
    mavlink.Init(&link_memory.mavlink);
    rxcli.Init(&link_memory.rxcli);
    msp.Init(&link_memory.msp);
    sx_serial.Init();
    fan.SetPower(radios_power_dbm());
    dronecan.Listen();

    power_update_cnt = 0;
    resetSysTask(); // helps in avoiding too short first loop
INITCONTROLLER_END

    if (doSysTask()) systick_do();

    //-- The link

    radios_unstick();
    link_state_do();
    if (net_on() && !bind.IsInBind()) net.Do();

    if (doPostReceive && cycle_taken) {
        doPostReceive = false;
        cycle_time();
        return;
    }

    radios_read();
    IF_SX(radio_event(ANTENNA_1));
    IF_SX2(radio_event(ANTENNA_2));

    if (!cycle_taken && !radios_pending() && (doPostReceive || cycle_whole())) { // a radio's frame that is there belongs to this cycle
        link_cycle();
        power_update_cnt = 5;
        return; // the answer is made at once
    }
    if (link_state == LINK_STATE_TRANSMIT_SEND && !Config.ReplyNominal) return; // it goes in a moment

    safe_start_do();

    if (radios_pending()) return; // a radio waits to be read, process immediately

    // the answer is on its way or the next frame is: the keys of the next ones
    if (!bind.IsInBind() && crypto.Ahead(fhss.Time_ms(), fhss.Next_ms(), Config.Lanes, 1, FRAME_DATA_MAX)) return;

    if (power_update_cnt && --power_update_cnt == 0) {
        rfpower.Set(Setup.Rx.Power); // the dynamic power below works from it
        if (!bind.IsInBind()) {
            rfpower.Dynamic(Setup.Common[0].DynPower, connected(), stats.received_rssi, stats.received_LQ_serial, link_sensitivity_dbm());
        }
    }

    //-- Do MAVLink & MSP & DroneCAN, or the settings session, which has the serial to itself

    rxcli.Do(connect_state == CONNECT_STATE_LISTEN && !bind.IsInBind(), (connect_state == CONNECT_STATE_LISTEN && serial_data_old()) || bind.IsInBind());
    if (!rxcli.Active()) {
        mavlink.Do();
        msp.Do();
        stream.Do();
    }
    dronecan.Do();
    rx_update.Do(link_state == LINK_STATE_TRANSMIT_WAIT || !connected());

    //-- Store parameters

    if (rxcli.StoreRequested()) { // the session's copy becomes the setup, and the receiver restarts with it
        delay_ms(50); // its "parameters stored" leaves first
        memcpy(&Setup, rxcli.Copy(), sizeof(tSetup));
        Setup.OneWayCount = crypto.one_way_count;
        doParamsStore = true;
    }
    if (connected() && !bind.IsInBind() && Setup.OneWayCount < crypto.one_way_count) {
        Setup.OneWayCount = crypto.one_way_count;
        setup_store();
    }
    if (doParamsStore) {
        radios_idle();
        leds.SetToParamStore();
        setup_store();
        event_log.Add(EVENT_STORED);
        GOTO_RESTARTCONTROLLER;
    }

}//end of main_loop
