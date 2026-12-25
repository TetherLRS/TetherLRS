//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// STM32F1 for ST's HAL, which includes this file
//*******************************************************
#ifndef STM32F1xx_HAL_CONF_H
#define STM32F1xx_HAL_CONF_H

#include "conf_common.h"


// HSE_VALUE is the board's crystal, from tools/build_stm32.py
#define HSI_VALUE                 8000000U
#define LSI_VALUE                 40000U
#define PREFETCH_ENABLE           1U

#include "stm32f1xx_hal_rcc.h"
#include "stm32f1xx_hal_gpio.h"
#include "stm32f1xx_hal_exti.h"
#include "stm32f1xx_hal_dma.h"
#include "stm32f1xx_hal_cortex.h"
#include "stm32f1xx_hal_flash.h"
#include "stm32f1xx_hal_i2c.h"
#include "stm32f1xx_hal_pwr.h"


#endif // STM32F1xx_HAL_CONF_H
