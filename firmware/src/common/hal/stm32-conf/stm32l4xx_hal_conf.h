//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// STM32L4 for ST's HAL, which includes this file
//*******************************************************
#ifndef STM32L4xx_HAL_CONF_H
#define STM32L4xx_HAL_CONF_H

#include "conf_common.h"


#define HSE_VALUE                 8000000U // the boards have none, they run on the HSI
#define MSI_VALUE                 4000000U
#define HSI_VALUE                 16000000U
#define HSI48_VALUE               48000000U
#define LSI_VALUE                 32000U
#define EXTERNAL_SAI1_CLOCK_VALUE 2097000U
#define EXTERNAL_SAI2_CLOCK_VALUE 48000U
#define PREFETCH_ENABLE           0U
#define INSTRUCTION_CACHE_ENABLE  1U
#define DATA_CACHE_ENABLE         1U

#include "stm32l4xx_hal_rcc.h"
#include "stm32l4xx_hal_gpio.h"
#include "stm32l4xx_hal_exti.h"
#include "stm32l4xx_hal_dma.h"
#include "stm32l4xx_hal_cortex.h"
#include "stm32l4xx_hal_flash.h"
#include "stm32l4xx_hal_i2c.h"
#include "stm32l4xx_hal_pwr.h"


#endif // STM32L4xx_HAL_CONF_H
