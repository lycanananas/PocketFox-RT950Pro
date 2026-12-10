/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RT-950 Pro application image, started by the stock bootloader.
 *
 * - The bootloader owns 0x08000000-0x08002FFF and jumps to the image at 0x08003000.
 * - The model tag "RT-950      " must sit at image offsets 0x3E0 (read by the updater) and 0x7E0 (compared by the
 *   bootloader at every power-on; a mismatch shows "Firmware Error!"). Facts from public RT-950 documentation.
 * - RAM: 96 KB (the default SRAM size; the option bytes that enlarge it are never written).
 */
ENTRY(Reset_Handler)

MEMORY
{
  /* The program ends below 0x080F0000. Not ours above it: 0x080F0000 (a sector other firmware uses as a marker,
   * left alone); 0x080F8000-0x080FF7FF the QSO log (src/qlog.c); 0x080FF800 the settings (src/app.c). */
  FLASH (rx)  : ORIGIN = 0x08003000, LENGTH = 948K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 96K
}

_estack = ORIGIN(RAM) + LENGTH(RAM);
_min_stack = 0x800;   /* main stack (startup, interrupts once FreeRTOS runs) */
_min_heap  = 0x400;   /* newlib heap (should stay unused) */

SECTIONS
{
  .isr_vector ORIGIN(FLASH) :
  {
    KEEP(*(.isr_vector))
  } > FLASH

  .model_tag ORIGIN(FLASH) + 0x3E0 :
  {
    KEEP(*(.model_tag))
  } > FLASH

  .model_tag_boot ORIGIN(FLASH) + 0x7E0 :
  {
    KEEP(*(.model_tag_boot))
  } > FLASH

  .text ORIGIN(FLASH) + 0x800 :
  {
    *(.text*)
    *(.rodata*)
    KEEP(*(.init))
    KEEP(*(.fini))
    . = ALIGN(4);
  } > FLASH

  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
  .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; } > FLASH

  .preinit_array : { PROVIDE_HIDDEN(__preinit_array_start = .); KEEP(*(.preinit_array*)) PROVIDE_HIDDEN(__preinit_array_end = .); } > FLASH
  .init_array    : { PROVIDE_HIDDEN(__init_array_start = .); KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array*)) PROVIDE_HIDDEN(__init_array_end = .); } > FLASH
  .fini_array    : { PROVIDE_HIDDEN(__fini_array_start = .); KEEP(*(SORT(.fini_array.*))) KEEP(*(.fini_array*)) PROVIDE_HIDDEN(__fini_array_end = .); } > FLASH

  _sidata = LOADADDR(.data);

  .data :
  {
    . = ALIGN(4);
    _sdata = .;
    *(.data*)
    . = ALIGN(4);
    _edata = .;
  } > RAM AT > FLASH
  _eimage = LOADADDR(.data) + SIZEOF(.data); /* end of the load image: the SSB patch bundle follows (ssbpatch.h) */

  .bss (NOLOAD) :
  {
    . = ALIGN(4);
    _sbss = .;
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
  } > RAM

  ._heap_stack (NOLOAD) :
  {
    . = ALIGN(8);
    PROVIDE(end = .);
    PROVIDE(_end = .);
    _heap_start = .;
    . = . + _min_heap;
    _heap_end = .;
    . = . + _min_stack;
    . = ALIGN(8);
  } > RAM

  .ARM.attributes 0 : { *(.ARM.attributes) }
}

ASSERT(SIZEOF(.isr_vector) <= 0x3E0, "vector table overlaps the model tag")
