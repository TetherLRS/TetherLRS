//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The start of an STM32
//*******************************************************
// ST's startup code comes first, tools/st-drivers has it: it fills the RAM and calls main(). The boards of a family have
// the same clocks. HSE_VALUE is the board's crystal, from tools/build_stm32.py, and an oscillator with a supply of its own
// on most STM32WLE5. What a pin needs its driver sets up.
#ifndef STM32_START_H
#define STM32_START_H
#pragma once


extern "C" void _init(void) {} // the C library calls it before the constructors


extern "C" void Error_Handler(void) // the USB driver calls it too
{
    __disable_irq();
    while (1) {}
}


static void start_ok(HAL_StatusTypeDef status) { if (status != HAL_OK) Error_Handler(); }


void start_peripherals(void)
{
#if defined STM32F1
    __HAL_RCC_AFIO_CLK_ENABLE();
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_AFIO_REMAP_SWJ_NOJTAG(); // the ST-Link needs two pins, the others are free
#elif defined STM32F3 || defined STM32G4 || defined STM32L4
    __HAL_RCC_SYSCFG_CLK_ENABLE();
    __HAL_RCC_PWR_CLK_ENABLE();
#endif
#ifdef STM32G4
    HAL_PWREx_DisableUCPDDeadBattery(); // else two pins are pulled down
#endif
}


void start_clocks(void)
{
    RCC_OscInitTypeDef osc = {};
    osc.PLL.PLLState = RCC_PLL_ON;

    RCC_ClkInitTypeDef clk = {};
    clk.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = clk.APB2CLKDivider = RCC_HCLK_DIV1;

#if defined STM32F1 || defined STM32F3 // 72 MHz
    const uint32_t div = (HSE_VALUE > 16000000) ? 2 : 1;
    const uint32_t mul = 72000000 / (HSE_VALUE / div);
    STATIC_ASSERT(HSE_VALUE / div * mul == 72000000, "no 72 MHz with this crystal")
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.HSEPredivValue = (div == 2) ? RCC_HSE_PREDIV_DIV2 : RCC_HSE_PREDIV_DIV1;
    osc.HSIState = RCC_HSI_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLMUL = (mul - 2) * RCC_PLL_MUL3; // MUL2 is 0
    clk.APB1CLKDivider = RCC_HCLK_DIV2; // 36 MHz at most
    const uint32_t latency = FLASH_LATENCY_2;

#elif defined STM32G4 // 170 MHz, or 160 with 80 for the CAN port, as ArduPilot has
    STATIC_ASSERT(HSE_VALUE == 8000000, "the G4 boards have 8 MHz")
    HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = RCC_PLLM_DIV2;
#ifdef USE_DRONECAN
    osc.PLL.PLLN = 80;
    osc.PLL.PLLQ = RCC_PLLQ_DIV4;
#else
    osc.PLL.PLLN = 85;
    osc.PLL.PLLQ = RCC_PLLQ_DIV2;
#endif
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLR = RCC_PLLR_DIV2;
    const uint32_t latency = FLASH_LATENCY_4;

#elif defined STM32L4 // 80 MHz
    start_ok(HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1));
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
    osc.PLL.PLLM = 1;
    osc.PLL.PLLN = 10;
    osc.PLL.PLLP = RCC_PLLP_DIV7;
    osc.PLL.PLLQ = RCC_PLLQ_DIV2;
    osc.PLL.PLLR = RCC_PLLR_DIV2;
    const uint32_t latency = FLASH_LATENCY_4;

#elif defined STM32WL // 48 MHz
    STATIC_ASSERT(HSE_VALUE == 32000000, "the radio in it needs 32 MHz")
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
#ifdef TLRS_FEATURE_E77_XTAL
    osc.HSEState = RCC_HSE_ON;
#else
    osc.HSEState = RCC_HSE_BYPASS_PWR;
#endif
    osc.HSEDiv = RCC_HSE_DIV1;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = RCC_PLLM_DIV2;
    osc.PLL.PLLN = 6;
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLQ = RCC_PLLQ_DIV2;
    osc.PLL.PLLR = RCC_PLLR_DIV2;
    clk.ClockType |= RCC_CLOCKTYPE_HCLK3;
    clk.AHBCLK3Divider = RCC_SYSCLK_DIV1;
    const uint32_t latency = FLASH_LATENCY_2;
#endif

    start_ok(HAL_RCC_OscConfig(&osc));
    start_ok(HAL_RCC_ClockConfig(&clk, latency));
}


void main_loop(void);

int main(void)
{
    // for flash.ld, which checks that the firmware ends before the settings
    asm volatile(".global SETTINGS_START\n .set SETTINGS_START, %c0" : : "i"(EE_START_ADDRESS));

#ifdef TLRS_FEATURE_ELRS_BOOTLOADER
    HAL_RCC_DeInit(); // it leaves the clocks as it had them
#endif
    HAL_Init();
    start_peripherals();
    start_clocks();
    while (1) main_loop();
}


#endif // STM32_START_H
