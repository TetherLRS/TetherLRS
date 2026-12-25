//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What ST's HAL asks its user to set, the same for all families
//*******************************************************
// Which of the HAL's modules there are: what a firmware does not call is not linked.
#ifndef STM32_CONF_COMMON_H
#define STM32_CONF_COMMON_H


#define HAL_MODULE_ENABLED
#define HAL_CORTEX_MODULE_ENABLED
#define HAL_DMA_MODULE_ENABLED
#define HAL_EXTI_MODULE_ENABLED
#define HAL_FLASH_MODULE_ENABLED
#define HAL_GPIO_MODULE_ENABLED
#define HAL_I2C_MODULE_ENABLED
#define HAL_PWR_MODULE_ENABLED
#define HAL_RCC_MODULE_ENABLED

#define HSE_STARTUP_TIMEOUT       100U // ms
#define LSE_VALUE                 32768U // Hz
#define LSE_STARTUP_TIMEOUT       5000U // ms
#define VDD_VALUE                 3300U // mV
#define TICK_INT_PRIORITY         15U // the lowest
#define USE_RTOS                  0U
#define USE_SPI_CRC               0U

#define assert_param(expr)        ((void)0U)


#endif // STM32_CONF_COMMON_H
