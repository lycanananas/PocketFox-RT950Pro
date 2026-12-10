/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Faults, kernel hooks: every path ends in board_fault (safe state, red LED, message on the cable). */
#include "board.h"
#include "FreeRTOS.h"
#include "task.h"

void hardfault_c(uint32_t *frame) __attribute__((used, noreturn));

__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4      \n"
        "ite   eq          \n"
        "mrseq r0, msp     \n"
        "mrsne r0, psp     \n"
        "b     hardfault_c \n");
}

void hardfault_c(uint32_t *frame)
{
    /* Stacked frame: r0 r1 r2 r3 r12 lr pc xpsr. */
    board_fault("hardfault", frame[6]);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    board_fault(name ? name : "stack overflow", 0);
}

void vApplicationMallocFailedHook(void) { board_fault("malloc failed", 0); }
