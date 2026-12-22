/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RT-950 Pro application image, started by the stock bootloader.
 *
 * - The bootloader owns 0x08000000-0x08002FFF and jumps to the image at 0x08003000.
 * - The model tag "RT-950      " must sit at image offsets 0x3E0 (read by the updater) and 0x7E0 (compared by the
 *   bootloader at every power-on; a mismatch shows "Firmware Error!"). Facts from public RT-950 documentation.
 * - RAM: 96 KB (the default SRAM size) for everything the program needs. RAM2, the upper 128 KB, exists only after
 *   the EOPB0 option byte selected 224 KB (src/platform/mem.h): .ram2 (NOLOAD, used only when mem_big()) goes there, and
 *   what it leaves joins the FreeRTOS heap.
 * - In 224 KB mode only the first 128 KB of flash (to 0x08020000) run without wait states: the time-critical code
 *   (.text) is linked first and must end below that; the user interface and console (.text_cold) follow.
 *   Also cold: WSPR (off, 2026-12-22), log formatting, text editing, the calendar, scanf / strtod. CI's older gcc
 *   makes larger code than a current one: keep a margin (gcc 16: _ehot 0x0801C87C, 2026-12-22).
 */
ENTRY(Reset_Handler)

MEMORY
{
  /* The program ends below 0x080EF800: the 2 KB sector 0x080EF800-0x080EFFFF counts the RAM size writes at start
   * (src/platform/memsetup.c, the memory tool too). Not ours above it: 0x080F0000 (a sector other firmware uses as a marker,
   * left alone); 0x080F8000-0x080FF7FF the QSO log (src/services/qlog/qlog.c); 0x080FF800 the settings (src/core/app.c). */
  FLASH (rx)  : ORIGIN = 0x08003000, LENGTH = 946K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 96K
  RAM2  (rwx) : ORIGIN = 0x20018000, LENGTH = 128K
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
    *(EXCLUDE_FILE(*ui.c.obj *ui_*.c.obj *numentry.c.obj *logo.c.obj *font8x16.c.obj *cmd.c.obj *qlog.c.obj *ftxmsg.c.obj *gps.c.obj *lcd.c.obj *spiflash.c.obj *ssbpatch.c.obj *app.c.obj *eopb0.c.obj *mem.c.obj *memsetup.c.obj *bkrx.c.obj *qso.c.obj *keys.c.obj *battery.c.obj *console.c.obj *cmd_radio.c.obj *ftx_cmd.c.obj *wspr_cmd.c.obj *wsprtx.c.obj *apps.c.obj *hfrx.c.obj *bandplan.c.obj *fmtone.c.obj *fmmem.c.obj *fmradio.c.obj *fm_cmd.c.obj *fmvfo.c.obj *tuning.c.obj *freq.c.obj *setdesc.c.obj *appops.c.obj *wsprrx.c.obj *wsprcode.c.obj *qlogfmt.c.obj *textedit.c.obj *civil.c.obj *lib_a-*scanf*.o *libc_a-*scanf*.o *lib_a-gdtoa-*.o *libc_a-gdtoa-*.o *lib_a-*printf*.o *lib_a-dtoa*.o *lib_a-*vfprintf*.o *lib_a-mprec.o *lib_a-strto*.o *libc_a-*printf*.o *libc_a-dtoa*.o *libc_a-mprec.o *libc_a-strto*.o) .text*)
    *(EXCLUDE_FILE(*ui.c.obj *ui_*.c.obj *numentry.c.obj *logo.c.obj *font8x16.c.obj *cmd.c.obj *qlog.c.obj *ftxmsg.c.obj *gps.c.obj *lcd.c.obj *spiflash.c.obj *ssbpatch.c.obj *app.c.obj *eopb0.c.obj *mem.c.obj *memsetup.c.obj *bkrx.c.obj *qso.c.obj *keys.c.obj *battery.c.obj *console.c.obj *cmd_radio.c.obj *ftx_cmd.c.obj *wspr_cmd.c.obj *wsprtx.c.obj *apps.c.obj *hfrx.c.obj *bandplan.c.obj *fmtone.c.obj *fmmem.c.obj *fmradio.c.obj *fm_cmd.c.obj *fmvfo.c.obj *tuning.c.obj *freq.c.obj *setdesc.c.obj *appops.c.obj *wsprrx.c.obj *wsprcode.c.obj *qlogfmt.c.obj *textedit.c.obj *civil.c.obj *lib_a-*scanf*.o *libc_a-*scanf*.o *lib_a-gdtoa-*.o *libc_a-gdtoa-*.o *lib_a-*printf*.o *lib_a-dtoa*.o *lib_a-*vfprintf*.o *lib_a-mprec.o *lib_a-strto*.o *libc_a-*printf*.o *libc_a-dtoa*.o *libc_a-mprec.o *libc_a-strto*.o) .rodata*)
    KEEP(*(.init))
    KEEP(*(.fini))
    . = ALIGN(4);
    _ehot = .;
  } > FLASH

  .text_cold :
  {
    *(.text*)
    *(.rodata*)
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

  .ram2 (NOLOAD) :
  {
    _ram2_start = .;
    *(.ram2*)
    . = ALIGN(8);
    _ram2_free = .; /* the rest of RAM2 goes to the FreeRTOS heap (src/platform/mem.c) */
  } > RAM2
  _eram2 = ORIGIN(RAM2) + LENGTH(RAM2);
  /* the task stacks (about 22 KB, src/core/main.c and the xTaskCreate calls) come from that heap: a start without
   * them hangs before the console, so the build fails instead */
  ASSERT(_eram2 - _ram2_free >= 23K, "RAM2: under 23 KB left for the FreeRTOS heap (the task stacks)")

  .ARM.attributes 0 : { *(.ARM.attributes) }
}

ASSERT(SIZEOF(.isr_vector) <= 0x3E0, "vector table overlaps the model tag")
ASSERT(_ehot <= 0x08020000, "time-critical .text must end in the first 128 KB of flash (zero wait in 224 KB mode)")
