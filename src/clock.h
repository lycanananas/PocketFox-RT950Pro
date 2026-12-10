/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

#define SYSCLK_HZ 120000000u /* HEXT 8 MHz x 15, as stock */
#define APB_HZ    60000000u  /* APB1 and APB2 /2 */
#define TMR_HZ    120000000u /* timers on either APB run at twice the APB clock */

/* Stock's clock tree: HEXT 8 MHz x 15 = 120 MHz, AHB /1, APB1 /2, APB2 /2. Returns 0 when the crystal or the PLL
 * fails to start (the caller faults). Also starts the DWT cycle counter used by the delays. */
int clock_init(void);

static inline uint32_t clock_cycles(void) { return *(volatile uint32_t *)0xE0001004u; /* DWT_CYCCNT */ }

/* Busy waits on the cycle counter (no interrupts needed). */
void delay_cycles(uint32_t n);
static inline void delay_ns(uint32_t ns) { delay_cycles((ns * (SYSCLK_HZ / 1000000u) + 999u) / 1000u); }
static inline void delay_us(uint32_t us) { delay_cycles(us * (SYSCLK_HZ / 1000000u)); }

#endif
