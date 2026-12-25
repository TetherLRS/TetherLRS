/*******************************************************
 Copyright (c) TetherLRS project
 GPL3
 https://www.gnu.org/licenses/gpl-3.0.html
********************************************************
 Where everything goes on an STM32
********************************************************
 tools/build_stm32.py tells FLASH_START, FLASH_SIZE and RAM_SIZE. The settings are at the end of the flash, from
 SETTINGS_START on, which common/hal/stm32-start.h tells.
 ST's startup code copies _sidata to _sdata .. _edata, clears _sbss .. _ebss and begins with the stack at _estack.
*/

ENTRY(Reset_Handler)

MEMORY
{
  FLASH (rx)  : ORIGIN = FLASH_START, LENGTH = FLASH_SIZE
  RAM   (xrw) : ORIGIN = 0x20000000, LENGTH = RAM_SIZE
}

_estack = ORIGIN(RAM) + LENGTH(RAM);
_Min_Stack_Size = 0x400;

SECTIONS
{
  .isr_vector :
  {
    KEEP(*(.isr_vector))
    . = ALIGN(4);
  } >FLASH

  .text :
  {
    *(.text .text*)
    *(.glue_7 .glue_7t)
    *(.eh_frame)
    KEEP(*(.init))
    KEEP(*(.fini))
    . = ALIGN(4);
    _etext = .;
  } >FLASH

  .rodata :
  {
    *(.rodata .rodata*)
    . = ALIGN(4);
  } >FLASH

  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH
  .ARM.exidx :
  {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
    . = ALIGN(4);
  } >FLASH

  .init_array (READONLY) :
  {
    __preinit_array_start = .;
    KEEP(*(.preinit_array*))
    __preinit_array_end = .;
    __init_array_start = .;
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array*))
    __init_array_end = .;
    __fini_array_start = .;
    KEEP(*(SORT(.fini_array.*)))
    KEEP(*(.fini_array*))
    __fini_array_end = .;
    . = ALIGN(4);
  } >FLASH

  .data :
  {
    _sdata = .;
    *(.data .data*)
    *(.RamFunc .RamFunc*)
    . = ALIGN(4);
    _edata = .;
  } >RAM AT>FLASH
  _sidata = LOADADDR(.data);

  .bss :
  {
    _sbss = .;
    __bss_start__ = .;
    *(.bss .bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
    __bss_end__ = .;
  } >RAM

  .noinit (NOLOAD) : /* what a restart does not clear */
  {
    *(.noinit .noinit*)
    . = ALIGN(8);
    end = .;
    _end = .;
  } >RAM

  .stack (NOLOAD) : { . = . + _Min_Stack_Size; } >RAM /* at least so much has to be left */

  .ARM.attributes 0 : { *(.ARM.attributes) }
}

ASSERT(_sidata + SIZEOF(.data) <= SETTINGS_START, "the firmware does not fit, it reaches the settings")
