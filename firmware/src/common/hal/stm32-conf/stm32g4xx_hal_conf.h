//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// STM32G4 for ST's HAL, which includes this file
//*******************************************************
#ifndef STM32G4xx_HAL_CONF_H
#define STM32G4xx_HAL_CONF_H

#include "conf_common.h"


#define HAL_FDCAN_MODULE_ENABLED
#define HAL_PCD_MODULE_ENABLED

// HSE_VALUE is the board's crystal, from tools/build_stm32.py
#define HSI_VALUE                 16000000U
#define HSI48_VALUE               48000000U
#define LSI_VALUE                 32000U
#define EXTERNAL_CLOCK_VALUE      12288000U
#define PREFETCH_ENABLE           0U
#define INSTRUCTION_CACHE_ENABLE  1U
#define DATA_CACHE_ENABLE         0U // it gains next to nothing

#include "stm32g4xx_hal_rcc.h"
#include "stm32g4xx_hal_gpio.h"
#include "stm32g4xx_hal_exti.h"
#include "stm32g4xx_hal_dma.h"
#include "stm32g4xx_hal_cortex.h"
#include "stm32g4xx_hal_flash.h"
#include "stm32g4xx_hal_i2c.h"
#include "stm32g4xx_hal_pwr.h"
#include "stm32g4xx_hal_fdcan.h"
#include "stm32g4xx_hal_pcd.h"


#endif // STM32G4xx_HAL_CONF_H
