//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// TetherLRS ground radio
//*******************************************************


//#define DEBUG_ENABLED // the board's debug port, for development


// we set the priorities here to have an overview, SysTick is at 15, I2C is at 15, USB is at 0
#define UART_IRQ_PRIORITY           10 // jrpin5 bridge, this needs to be high, when lower than DIO1, the module could stop sending via the bridge
#define UARTB_IRQ_PRIORITY          11 // serial
#define UARTC_IRQ_PRIORITY          11 // com
#define UARTD_IRQ_PRIORITY          15 // serial2/ESP/BT
#define UARTF_IRQ_PRIORITY          15 // debug
#define SX_DIO_EXTI_IRQ_PRIORITY    13
#define SX2_DIO_EXTI_IRQ_PRIORITY   13 // on single spi diversity systems must be equal to DIO priority
#define SWUART_TIM_IRQ_PRIORITY      9 // debug on swuart
#define BUZZER_TIM_IRQ_PRIORITY     14

#include "../common/common_conf.h"
#include "../common/common_types.h" // includes setup_types.h
#include "../common/sx-drivers/sx12xx.h"

#if defined ESP8266 || defined ESP32

#include "../common/hal/esp-glue.h"
#include "../modules/stm32ll-lib/src/stdstm32.h"
#include "../modules/esp-lib/esp-peripherals.h"
#include "../modules/esp-lib/esp-mcu.h"
#include "../modules/esp-lib/esp-stack.h"
#include "../modules/esp-lib/esp-trng.h"
#include "../common/hal/hal.h"
#include "../modules/esp-lib/esp-delay.h" // these are dependent on hal
#include "../modules/esp-lib/esp-spi.h"
#ifdef USE_SERIAL
#include "../modules/esp-lib/esp-uartb.h"
#endif
#if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
#include "../modules/esp-lib/esp-uartc.h"
#endif
#ifdef USE_USB
#include "../modules/esp-lib/esp-usb.h"
#endif
#ifdef USE_SERIAL2 // is set when either HAS_SERIAL2 or USE_WIRELESS_BRIDGE
#include "../modules/esp-lib/esp-uartd.h"
#endif
#ifdef USE_DEBUG
#ifdef DEVICE_HAS_DEBUG_SWUART
#include "../modules/esp-lib/esp-uart-sw.h"
#else
#include "../modules/esp-lib/esp-uartf.h"
#endif
#endif
#ifdef USE_I2C
#include "../modules/esp-lib/esp-i2c.h"
#elif defined DEVICE_HAS_SPI_DISPLAY || defined DEVICE_HAS_TFT_DISPLAY
#include "../modules/esp-lib/esp-display-spi.h"
#endif
#include "../common/hal/esp-timer.h"

#else

#include "../common/hal/glue.h"
#include "../modules/stm32ll-lib/src/stdstm32.h"
#include "../modules/stm32ll-lib/src/stdstm32-peripherals.h"
#include "../modules/stm32ll-lib/src/stdstm32-mcu.h"
#include "../modules/stm32ll-lib/src/stdstm32-adc.h"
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
#if defined USE_COM && !defined DEVICE_HAS_COM_ON_USB
#include "../modules/stm32ll-lib/src/stdstm32-uartc.h"
#endif
#ifdef USE_SERIAL2 // is set when either HAS_SERIAL2 or USE_WIRELESS_BRIDGE
#include "../modules/stm32ll-lib/src/stdstm32-uartd.h"
#endif
#ifdef USE_USB
#include "../modules/stm32-usb-device/stdstm32-usb-vcp.h"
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

#endif //#if defined ESP8266 || defined ESP32

#include "../common/mavlink/fmav.h"
#include "../common/config.h"
#include "../common/common.h"
#include "../common/arq.h"
#include "../common/bond.h"
#include "../common/crypto.h"
#include "../common/tlrs_marker.h"

#include "tasks.h"
#include "config_id.h"
#include "info.h"
#include "cycle_times.h"
tCycleTimes cycle_times;
#include "channel_watch.h"
tChannelWatch channel_watch;
bool channel_watch_due; // a second is over

#include "cli.h"


// what this image is, for the tool to read from a flash it reached through the ROM bootloader
const char tlrs_marker[] = TLRS_MARKER("Tx");
const char* volatile tlrs_marker_ref = tlrs_marker; // read at startup: the linker must keep the text

tCrypto crypto;
tConfigId config_id;
tTxInfo txinfo;
tTxCli cli;
tTxTasks tasks;
tTxScan scan;
tTxUpdate rx_update;


//-------------------------------------------------------
// Serial ports, display, bridges
//-------------------------------------------------------

#include "mavlink_interface_tx.h"
tTxMavlink mavlink;

#include "msp_interface_tx.h"
tTxMsp msp;

#include "sx_serial_interface_tx.h"
tTxSxSerial sx_serial;

#include "disp.h"
tTxDisp disp;

#include "esp-wifi-bridge.h"
tTxEspWifiBridge espbridge;

#include "hc04-bridge.h"
tTxHc04Bridge hc04bridge;


//-------------------------------------------------------
// Link
//-------------------------------------------------------

tLinkSender sender; // what goes up, to all receivers: a new payload once every connected one has the last; two lanes when bonded
tArqReceiver rarq[RX_SLOT_NUM]; // what came down, one per receiver or per lane of bonded radios
tShareTx share;

#include "tx_slots.h"
#include "tx_bond.h"
#include "tx_commands.h"
#include "tx_mode_auto.h"
#include "tx_link.h"
#include "tx_connect.h"


//-------------------------------------------------------
// Spare time
//-------------------------------------------------------
// The CLI and the display get the longer pause of a cycle, once: while the frame goes out, or while the answer comes,
// which waits in the radio. With several receivers it is the frame's: after it each answer has to be read before the
// next one comes.

uint8_t spare_cnt; // loops until the work begins: what the pause starts with comes first; 0: done
uint32_t spare_us; // how long the pause is


bool spare_while_sending(uint32_t sent_us)
{
    return Config.RxCount > 1 || 2 * sent_us > (uint32_t)Config.frame_rate_ms * 1000;
}


void spare_start(uint32_t us)
{
    spare_us = us;
    spare_cnt = 10;
}


void spare_do(void)
{
    if (!spare_cnt || --spare_cnt) return;

    if (channel_watch_due) {
        channel_watch_due = false;
        channel_watch.Update1Hz(micros16());
    }

    cli.Do();
    // a silent receiver may be there, and a scan listens
    link_history.Do(Setup.Tx[Config.ConfigId].Downlink != TX_DOWNLINK_OFF && !scan.Running());

#ifdef USE_DISPLAY
    uint32_t tnow_ms = millis32();

    static uint32_t main_tlast_ms = 0;
    if (tnow_ms - main_tlast_ms >= 250) { // Update Main page at 4 Hz
        main_tlast_ms = tnow_ms;
        disp.UpdateMain();
    }

    if (bind.IsInBind()) disp.SetBind();

    // drawing takes time, ca 30 ms on G4, slower on other mcu: not in a short pause that has just updated
    static uint32_t draw_tlast_ms = 0;
    if ((spare_us > 2000 || main_tlast_ms != tnow_ms) && tnow_ms - draw_tlast_ms >= 50) {
        draw_tlast_ms = tnow_ms;
        disp.Draw();
    }
#endif
}


//-------------------------------------------------------
// Init
//-------------------------------------------------------

void init_hw(void)
{
    // disable all interrupts, they may be enabled with restart
    __disable_irq();

    delay_init();
    systembootloader_init(); // after delay_init() since it may need delay
    timer_init();
    trng_init();

    leds_init();
    button_init();
    esp_init();
    fiveway_init();

    uartb_port.Init();
    uartc_port.Init();
    uartd_port.Init();

    buzzer.Init();
    fan.Init();
    dbg.Init();

    setup_init();

    esp_enable(Setup.Tx[Config.ConfigId].SerialPort, Setup.Tx[Config.ConfigId].SerialPort2);
    Serials.Init(Setup.Tx[Config.ConfigId].SerialPort, Config.SerialBaudrate, Setup.Tx[Config.ConfigId].SerialBaudrate == SERIAL_BAUDRATE_AUTO,
                 Setup.Tx[Config.ConfigId].SerialPort2, Config.SerialBaudrate2);

    sx.Init(); // these take time
    sx2.Init();

    __enable_irq();
}


//##############################################################################################################
//*******************************************************
// MAIN routine
//*******************************************************

void systick_do(void)
{
    serial_poll();
    Serials.Tick_ms();
    event_log.Tick_ms(serial_rx_full());
    cycle_tick_do();
    link_task_tick_ms();
    if (link_change_ms) link_change_ms--;
    if (cycle_due) return;

    leds.Tick_ms(connected()); // can take long
    bind.Tick_ms();
    disp.Tick_ms(); // can take long
    fan.SetPower(radios_power_dbm());
    fan.Tick_ms();
    espbridge.Tick_ms();
}


void link_state_do(void)
{
    switch (link_state) {
    case LINK_STATE_TRANSMIT:
        fhss.HopToNext();
        transmit_prepare(tdiversity.Antenna());
        link_state = LINK_STATE_TRANSMIT_SEND;
        break;

    case LINK_STATE_TRANSMIT_SEND: {
        uint8_t antenna = tdiversity.Antenna();
        uint16_t dt = micros16() - cycle_tstamp_us;
        if (transmit_listens_first(antenna)) dt += REGULATORY_CCA_TIME_US; // it ends about when the frame would go
        if (dt < CYCLE_PREPARE_US) break;
        cycle_guard = false;
        cycle_sent_us = transmit(antenna);
        link_state = (cycle_sent_us) ? LINK_STATE_TRANSMIT_WAIT : LINK_STATE_RECEIVE;
        link_sent = radios_stuck(); // nobody waits for that one's frame
        radios_forget_events();
        if (cycle_sent_us && spare_while_sending(cycle_sent_us)) {
            spare_start(((Config.RxCount > 1) ? link_toa_us(Config.FrameLenHalf) : cycle_sent_us) - 1000);
        }
        break; }

    case LINK_STATE_RECEIVE:
        radios_listen();
        link_state = LINK_STATE_RECEIVE_WAIT;
        rx_status_clear();
        radios_forget_events();
        if (!cycle_sent_us || !spare_while_sending(cycle_sent_us)) {
            spare_start(Config.frame_rate_ms * 1000 - CYCLE_PREPARE_US - cycle_sent_us - 2000);
        }
        break;
    }
}


// the channel scan has the radios, and the CLI prints what it finds; then the link starts again as it was
void scan_do(void)
{
    if (scan.Do()) {
        radios_idle();
        link_init();
        event_log.Add(EVENT_SCAN);
    }
    radios_forget_events();
    cycle_due = cycle_guard = false;
    if (serial_data_old()) sx_serial.discard();
#ifdef USE_SERIAL_ESCAPE
    serial_escape.Do();
#endif
    spare_cnt = 1;
    spare_do();
    if (!scan.Running()) link_restart();
}


void enter_system_bootloader(void)
{
    disp.DrawBoot();
    safe_start_leave();
    BootLoaderInit();
}


void main_loop(void)
{
INITCONTROLLER_ONCE
    safe_start_init();
    event_log.Start();
    link_history.Start();
    stack_check_init();
    usb_port.InitOnce();
RESTARTCONTROLLER
    init_hw();
    leds.Init(); // startup sign of life
    (void)tlrs_marker_ref;
    txinfo.Init();

    radios_check();
    radios_start();
    bind.Init();
    rx_selected = 0;
    crypto.Init(tCrypto::TX, Setup.Common[Config.ConfigId].BindPhrase, Setup.bind_key[Config.ConfigId], Setup.LinkKey,
                Setup.Common[Config.ConfigId].Privacy);
    link_init();

    mavlink.Init();
    msp.Init();
    sx_serial.Init();
    cli.Init();
    espbridge.Init();
    hc04bridge.Init();
    fan.SetPower(radios_power_dbm());
    disp.Init();
    tasks.Init();
    config_id.Init();
    scan.Init();

    spare_cnt = 0;
    cycle_sent_us = 0;
    resetSysTask(); // helps in avoiding too short first loop
INITCONTROLLER_END

    // after a long task, like a display transfer, it is called once for each tick missed, so nothing in it may need the
    // exact time
    if (doSysTask()) systick_do();

    radios_unstick();

    if (scan.Running()) {
        safe_start_do();
        scan_do();
        return;
    }

    //-- The link

    link_state_do();

    radios_read();
    IF_SX(radio_event(ANTENNA_1));
    IF_SX2(radio_event(ANTENNA_2));

    if (cycle_due) {
        cycle_due = false;
        link_cycle();

        if (doParamsStore) {
            radios_idle();
            leds.SetToParamStore();
            setup_store();
            event_log.Add(EVENT_STORED);
            GOTO_RESTARTCONTROLLER;
        }

        if (link_restart_due()) { // nothing is stored
            if (mode_auto_pending != MODE_AUTO) {
                mode_auto_current = mode_auto_pending;
                band_auto_current = band_auto_pending;
                event_log.LinkChanged(mode_auto_current, band_auto_current);
            }
            mode_auto_hold_s = MODE_AUTO_HOLD_S;
            link_restart();
        }
        return; // the frame comes next
    }

    safe_start_do();

    if (radios_pending()) return; // a radio waits to be read, process immediately
    if (cycle_guard || link_state == LINK_STATE_TRANSMIT_SEND) return; // the frame has to go at its time

    // the frame is on its way or the answer is: the keys of the next ones
    if (!bind.IsInBind() && crypto.Ahead(fhss.Cycle(), Config.Bonded, Config.RxCount, FRAME_DATA_MAX)) return;

    //-- Do MAVLink & MSP

#ifdef USE_SERIAL_ESCAPE
    serial_escape.Do();
#endif
    mavlink.Do();
    msp.Do();

    //-- CLI and display

    spare_do();

    //-- What they, or MAVLink, ask for

    uint8_t tx_task = tasks.Task();
    switch (tx_task) {
    case TASK_RX_PARAM_SET:
        if (connected()) link_task_request(LINK_TASK_TX_SET_RX_PARAMS);
        break;
    case TASK_PARAM_STORE:
        if (connected()) link_task_request(LINK_TASK_TX_STORE_RX_PARAMS); else doParamsStore = true;
        break;
    case TASK_PARAM_RELOAD:
        setup_reload();
        if (connected()) link_task_request(LINK_TASK_TX_GET_RX_SETUPDATA_WRELOAD);
        break;
    case TASK_BIND_START: bind.StartBind(tasks.GetBindSlot()); break;
    case TASK_GET_RX_LOG: if (connected()) link_task_request(LINK_TASK_TX_GET_RX_LOG); break;
    case TASK_SELECT_RX: tx_select_rx(tasks.GetConfigIdValue()); break;
    case TASK_BIND_STOP: bind.StopBind(); break;
    case TASK_SYSTEM_BOOT: enter_system_bootloader(); break;
    case TASK_CHANGE_CONFIG_ID: config_id.Change(tasks.GetConfigIdValue()); break;
    }
    espbridge.HandleTask(tx_task, tasks.GetEspBridgeStr());
    hc04bridge.HandleTask(tx_task, tasks.GetHc04BridgeValue());
    if (tx_task == TASK_RESTART_CONTROLLER) { GOTO_RESTARTCONTROLLER; }

    //-- Wifi bridge, configurations

    espbridge.Do();
    if (config_id.Do()) doParamsStore = true;

}//end of main_loop
