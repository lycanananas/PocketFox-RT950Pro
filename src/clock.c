/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "clock.h"
#include "at32f403a_407.h"

unsigned int system_core_clock = 8000000u; /* SystemCoreClock (macro); HICK until clock_init */

int clock_init(void)
{
    /* The image is entered by a jump from the bootloader, not a reset: back to HICK first (crm_reset switches the
     * system clock to HICK, then clears the PLL and dividers). */
    crm_reset();

    crm_clock_source_enable(CRM_CLOCK_SOURCE_HEXT, TRUE);
    if (crm_hext_stable_wait() == ERROR) {
        return 0;
    }
    crm_pll_config(CRM_PLL_SOURCE_HEXT_DIV, CRM_PLL_MULT_60, CRM_PLL_OUTPUT_RANGE_GT72MHZ);
    crm_hext_clock_div_set(CRM_HEXT_DIV_2);
    crm_clock_source_enable(CRM_CLOCK_SOURCE_PLL, TRUE);
    for (uint32_t n = 0; crm_flag_get(CRM_PLL_STABLE_FLAG) != SET; n++) {
        if (n > 0x100000u) {
            return 0;
        }
    }
    crm_ahb_div_set(CRM_AHB_DIV_1);
    crm_apb2_div_set(CRM_APB2_DIV_2);
    crm_apb1_div_set(CRM_APB1_DIV_2);
    crm_auto_step_mode_enable(TRUE); /* step the core clock up gradually, as stock does */
    crm_sysclk_switch(CRM_SCLK_PLL);
    while (crm_sysclk_switch_status_get() != CRM_SCLK_PLL) {
    }
    crm_auto_step_mode_enable(FALSE);
    SystemCoreClock = SYSCLK_HZ;

    /* DWT cycle counter for the bit-banged buses. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    return 1;
}

void delay_cycles(uint32_t n)
{
    uint32_t start = clock_cycles();
    while ((uint32_t)(clock_cycles() - start) < n) {
    }
}

void system_core_clock_update(void) { SystemCoreClock = SYSCLK_HZ; }
