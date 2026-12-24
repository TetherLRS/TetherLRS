//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// hal
//*******************************************************

//-------------------------------------------------------
// XRC Technologies NOVALINK 915MHz/2.4GHz Transmitter, STM32G473CE
//-------------------------------------------------------
/*
Pinout
label    pin      functions
TX1      PA9      U1_TX, ESP32-C3 RXD0 pin
RX1      PA10     U1_RX, ESP32-C3 TXD0 pin
TX2      PB3      U2_TX
RX2      PB4      U2_RX
LTx      PA2      LPU1_TX
LRx      PA3      LPU1_RX
CAN_TX   PB13     CAN_TX
CAN_RX   PB12     CAN_RX
D-       PA11     USB DM
D+       PA12     USB DP
SWD      PA13     SWDIO
SWC      PA14     SWDCLK
*/


#define DEVICE_HAS_NO_SERIAL
#define DEVICE_HAS_COM_ON_USB
#define DEVICE_HAS_NO_DEBUG
#define DEVICE_HAS_ESP_WIFI_BRIDGE_ESP32C3    // target has ESP32-C3 with RESET,GPIO support
#define DEVICE_HAS_ESP_WIFI_BRIDGE_CONFIGURE  // target has ESPxx which allows configuration


//-- Timers, Timing, EEPROM, and such stuff

#define DELAY_USE_DWT

#define EE_START_PAGE             120 // 512 kB flash, 2 kB page

#define MICROS_TIMx               TIM3
#define MICROS_TIM_NAMEPREFIX     TIM3_


//-- UARTS
// UARTB = serial port
// UARTC (or USB) = com (CLI) port
// UARTD = serial2 port or wireless bridge port
// UARTF or SWUART = debug port

#define UARTD_USE_UART1_PA9PA10 // serial2 or wireless bridge
#define UARTD_BAUD                115200
#define UARTD_USE_TX
#define UARTD_TXBUFSIZE           TX_SERIAL_TXBUFSIZE
#define UARTD_USE_TX_ISR
#define UARTD_USE_RX
#define UARTD_RXBUFSIZE           TX_SERIAL_RXBUFSIZE

#define UARTF_USE_LPUART1_PA2PA3 // debug
#define UARTF_BAUD                115200
#define UARTF_USE_TX
#define UARTF_TXBUFSIZE           512
#define UARTF_USE_TX_ISR
//#define UARTF_USE_RX
//#define UARTF_RXBUFSIZE           512


//-- SX: LR2021 & SPI

#define SPI_USE_SPI1              // PA5, PA6, PA7
#define SPI_CS_IO                 IO_PA4
#define SPI_USE_CLK_LOW_1EDGE     // datasheet says CPHA = 0  CPOL = 0
#define SPI_USE_CLOCKSPEED_9MHZ

#define SX_RESET                  IO_PB6
#define SX_DIO                    IO_PB7
#define SX_BUSY                   IO_PC4

#define SX_DIO_SYSCFG_EXTI_PORTx  LL_SYSCFG_EXTI_PORTB
#define SX_DIO_SYSCFG_EXTI_LINEx  LL_SYSCFG_EXTI_LINE7
#define SX_DIO_EXTI_LINE_x        LL_EXTI_LINE_7
#define SX_DIO_EXTI_IRQn          EXTI9_5_IRQn
#define SX_DIO_EXTI_IRQHandler    EXTI9_5_IRQHandler
//#define SX_DIO_EXTI_IRQ_PRIORITY    13

#define SX_USE_IRQ_DIO_NO         LR20XX_DIO_9
#define SX_USE_TCXO_VOLTAGE       LR20XX_TCXO_SUPPLY_VOLTAGE_3_3
#define SX_USE_RFSW_DIO_CONFIG  {{LR20XX_DIO_5, LR20XX_DIO_RF_SWITCH_CONFIG_RX_HF}, \
                                 {LR20XX_DIO_6, LR20XX_DIO_RF_SWITCH_CONFIG_TX_LF}, \
                                 {LR20XX_DIO_7, LR20XX_DIO_RF_SWITCH_CONFIG_RX_HF | LR20XX_DIO_RF_SWITCH_CONFIG_TX_HF}, \
                                 {LR20XX_DIO_8, LR20XX_DIO_RF_SWITCH_CONFIG_TX_HF }}

void sx_init_gpio(void)
{
    gpio_init(SX_RESET, IO_MODE_OUTPUT_PP_HIGH, IO_SPEED_VERYFAST);
    gpio_init(SX_DIO, IO_MODE_INPUT_PD, IO_SPEED_VERYFAST);
    gpio_init(SX_BUSY, IO_MODE_INPUT_PU, IO_SPEED_VERYFAST);
}

bool sx_busy_read(void)
{
    return (gpio_read_activehigh(SX_BUSY)) ? true : false;
}

void sx_amp_transmit(void)
{
}

void sx_amp_receive(void)
{
}

void sx_band(bool high_band)
{
}

void sx_dio_init_exti_isroff(void)
{
    LL_SYSCFG_SetEXTISource(SX_DIO_SYSCFG_EXTI_PORTx, SX_DIO_SYSCFG_EXTI_LINEx);

    // let's not use LL_EXTI_Init(), but let's do it by hand, is easier to allow enabling isr later
    LL_EXTI_DisableEvent_0_31(SX_DIO_EXTI_LINE_x);
    LL_EXTI_DisableIT_0_31(SX_DIO_EXTI_LINE_x);
    LL_EXTI_DisableFallingTrig_0_31(SX_DIO_EXTI_LINE_x);
    LL_EXTI_EnableRisingTrig_0_31(SX_DIO_EXTI_LINE_x);

    NVIC_SetPriority(SX_DIO_EXTI_IRQn, SX_DIO_EXTI_IRQ_PRIORITY);
    NVIC_EnableIRQ(SX_DIO_EXTI_IRQn);
}

void sx_dio_enable_exti_isr(void)
{
    LL_EXTI_ClearFlag_0_31(SX_DIO_EXTI_LINE_x);
    LL_EXTI_EnableIT_0_31(SX_DIO_EXTI_LINE_x);
}

void sx_dio_exti_isr_clearflag(void)
{
    LL_EXTI_ClearFlag_0_31(SX_DIO_EXTI_LINE_x);
}


//-- Button, pull-down externally, shared with boot0, active high

#define BUTTON                    IO_PB0

void button_init(void)
{
    gpio_init(BUTTON, IO_MODE_INPUT_PD, IO_SPEED_DEFAULT);
}

bool button_pressed(void)
{
    return gpio_read_activehigh(BUTTON);
}


//-- LEDs

#define LED_GREEN                 IO_PA1
#define LED_RED                   IO_PA0

void leds_init(void)
{
    gpio_init(LED_GREEN, IO_MODE_OUTPUT_PP_LOW, IO_SPEED_DEFAULT);
    gpio_init(LED_RED, IO_MODE_OUTPUT_PP_LOW, IO_SPEED_DEFAULT);
    gpio_low(LED_GREEN); // LED_GREEN_OFF
    gpio_low(LED_RED); // LED_RED_OFF
}

void led_green_off(void) { gpio_low(LED_GREEN); }
void led_green_on(void) { gpio_high(LED_GREEN); }
void led_green_toggle(void) { gpio_toggle(LED_GREEN); }

void led_red_off(void) { gpio_low(LED_RED); }
void led_red_on(void) { gpio_high(LED_RED); }
void led_red_toggle(void) { gpio_toggle(LED_RED); }


//-- ESP32 Wifi Bridge

#define ESP_RESET                 IO_PB5
#define ESP_GPIO0                 IO_PA8 // boot0/IO9 on C3
#define ESP_DTR_RTS_USB

#ifdef DEVICE_HAS_ESP_WIFI_BRIDGE_ESP32C3
void esp_init(void)
{
    gpio_init(ESP_GPIO0, IO_MODE_OUTPUT_PP_HIGH, IO_SPEED_DEFAULT); // low -> esp will start in bootloader mode
    gpio_init(ESP_RESET, IO_MODE_OUTPUT_PP_LOW, IO_SPEED_DEFAULT);  // low -> esp is in reset
}

void esp_reset_high(void) { gpio_high(ESP_RESET); }
void esp_reset_low(void)  { gpio_low(ESP_RESET); }

void esp_gpio0_high(void) { gpio_high(ESP_GPIO0); }
void esp_gpio0_low(void)  { gpio_low(ESP_GPIO0); }
#endif // DEVICE_HAS_ESP_WIFI_BRIDGE_ESP32C3


//-- POWER

#include "../../setup_types.h" // needed for frequency band condition in rfpower calc

void lr20xx_rfpower_calc(const int8_t power_dbm, int8_t* sx_power, int8_t* actual_power_dbm, const uint8_t frequency_band)
{
    if (frequency_band == SETUP_FREQUENCY_BAND_2P4_GHZ) {
        if        (power_dbm >= POWER_30_DBM) {  *sx_power =  -3;  *actual_power_dbm = 30;
        } else if (power_dbm >= POWER_27_DBM) {  *sx_power = -10;  *actual_power_dbm = 27;
        } else if (power_dbm >= POWER_24_DBM) {  *sx_power = -17;  *actual_power_dbm = 24;
        } else if (power_dbm >= POWER_20_DBM) {  *sx_power = -27;  *actual_power_dbm = 20;
        } else                                {  *sx_power = -39;  *actual_power_dbm = 15; // LR20XX_POWER_HF_MIN = -39
        }
    } else {
        if        (power_dbm >= POWER_30_DBM) {  *sx_power =  35;  *actual_power_dbm = 30;
        } else if (power_dbm >= POWER_27_DBM) {  *sx_power =  26;  *actual_power_dbm = 27;
        } else if (power_dbm >= POWER_24_DBM) {  *sx_power =  21;  *actual_power_dbm = 24;
        } else if (power_dbm >= POWER_20_DBM) {  *sx_power =  12;  *actual_power_dbm = 20;
        } else if (power_dbm >= POWER_14_DBM) {  *sx_power =  -1;  *actual_power_dbm = 14;
        } else if (power_dbm >= POWER_10_DBM) {  *sx_power = -12;  *actual_power_dbm = 10;
        } else                                {  *sx_power = -18;  *actual_power_dbm =  6; // LR20XX_POWER_LF_MIN = -18
        }
    }
}

#define RFPOWER_DEFAULT           2 // index into rfpower_list array

const rfpower_t rfpower_list[] = {
    { .dbm = POWER_MIN, .mW = INT8_MIN },
    { .dbm = POWER_10_DBM, .mW = 10 },
    { .dbm = POWER_14_DBM, .mW = 25 },
    { .dbm = POWER_20_DBM, .mW = 100 },
    { .dbm = POWER_24_DBM, .mW = 250 },
    { .dbm = POWER_27_DBM, .mW = 500 },
    { .dbm = POWER_30_DBM, .mW = 1000 },
};


//-- TEST

uint32_t porta[] = {
    LL_GPIO_PIN_0, LL_GPIO_PIN_1, LL_GPIO_PIN_2, LL_GPIO_PIN_3,
    LL_GPIO_PIN_4, LL_GPIO_PIN_5, LL_GPIO_PIN_6, LL_GPIO_PIN_7,
    LL_GPIO_PIN_8, LL_GPIO_PIN_9, LL_GPIO_PIN_10, LL_GPIO_PIN_11,
    LL_GPIO_PIN_12, LL_GPIO_PIN_13, LL_GPIO_PIN_14, LL_GPIO_PIN_15,
};

uint32_t portb[] = {
    LL_GPIO_PIN_0, LL_GPIO_PIN_3, LL_GPIO_PIN_4,
    LL_GPIO_PIN_5, LL_GPIO_PIN_6, LL_GPIO_PIN_7,
    LL_GPIO_PIN_12, LL_GPIO_PIN_13,
};

uint32_t portc[] = {
    LL_GPIO_PIN_4
};
