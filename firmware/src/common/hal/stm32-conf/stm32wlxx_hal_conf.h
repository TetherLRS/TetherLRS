//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// STM32WL for ST's HAL, which includes this file
//*******************************************************
#ifndef STM32WLxx_HAL_CONF_H
#define STM32WLxx_HAL_CONF_H

#include "conf_common.h"


// HSE_VALUE is the board's crystal, from tools/build_stm32.py
#define MSI_VALUE                 4000000U
#define HSI_VALUE                 16000000U
#define HSI48_VALUE               48000000U
#define LSI_VALUE                 32000U
#define PREFETCH_ENABLE           1U
#define INSTRUCTION_CACHE_ENABLE  1U
#define DATA_CACHE_ENABLE         0U // it gains next to nothing

#include "stm32wlxx_hal_rcc.h"
#include "stm32wlxx_hal_gpio.h"
#include "stm32wlxx_hal_exti.h"
#include "stm32wlxx_hal_dma.h"
#include "stm32wlxx_hal_cortex.h"
#include "stm32wlxx_hal_flash.h"
#include "stm32wlxx_hal_i2c.h"
#include "stm32wlxx_hal_pwr.h"


#endif // STM32WLxx_HAL_CONF_H
