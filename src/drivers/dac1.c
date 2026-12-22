/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "dac1.h"
#include "board.h"
#include "txleak.h"
#include "clock.h"
#include "at32f403a_407_dac.h"
#include "at32f403a_407_tmr.h"

#if !POC_TXLEAK
#error "dac1.c belongs to the TXLEAK image only"
#endif

#define DAC_RST_BIT (1u << 29) /* APB1: DAC clock enable / reset */
#define CTRL_D1EN   (1u << 0)
#define CTRL_D2EN   (1u << 16)

static bool on;
static uint16_t code;

bool dac1_on(void) { return on; }
uint16_t dac1_code(void) { return code; }

static void clock_on(void)
{
    if (!(CRM->apb1en & DAC_RST_BIT) || (CRM->apb1rst & DAC_RST_BIT)) {
        CRM->apb1en |= DAC_RST_BIT;
        CRM->apb1rst &= ~DAC_RST_BIT;
        DAC->ctrl = 0;
    }
}

/* Both channels off: the DAC back in reset, PA5 a low GPIO. */
static void maybe_reset(void)
{
    if (!(DAC->ctrl & (CTRL_D1EN | CTRL_D2EN))) {
        CRM->apb1rst |= DAC_RST_BIT;
        CRM->apb1en &= ~DAC_RST_BIT;
    }
}

static void check_d2(void)
{
    if ((DAC->ctrl & CTRL_D2EN) && !txleak_pa_keyed()) {
        board_fault("dac2 on unkeyed", 0);
    }
}

void dac1_set(uint16_t c)
{
    if (c > DAC1_MAX) {
        c = DAC1_MAX;
    }
    if (!on) {
        pin_analog(PIN(GPIOA, 4));
        clock_on();
        DAC->ctrl |= CTRL_D1EN; /* buffer on, no trigger */
    }
    DAC->d1dth12r = c;
    check_d2();
    code = c;
    on = true;
    pin_set(PIN_MIC_INJ);
}

void dac1_off(void)
{
    pin_clr(PIN_MIC_INJ);
    if ((CRM->apb1en & DAC_RST_BIT) && !(CRM->apb1rst & DAC_RST_BIT)) {
        DAC->ctrl &= ~CTRL_D1EN;
        maybe_reset();
    }
    on = false;
}

#define CTRL_D1BITS  0xFFFFu    /* channel 1's half of the control register */
#define CTRL_D1TRGEN (1u << 2)  /* trigger on; select 0: TMR6 */
#define CTRL_D1TRI   (2u << 6)  /* triangle */
static bool tone_on;

void dac1_tone_setup(uint32_t hz, int level)
{
    if (!hz) {
        dac1_tone_off();
        return;
    }
    level = level < 1 ? 1 : level > 11 ? 11 : level;
    uint32_t amp = (1u << (level + 1)) - 1u;
    uint32_t trig = hz * 2u * amp; /* steps per second: up and down the triangle */
    uint32_t total = (TMR_HZ + trig / 2u) / trig;
    total = total < 2u ? 2u : total;
    uint32_t psc = (total - 1u) / 65536u + 1u;
    uint32_t div = (total + psc / 2u) / psc;
    div = div < 2u ? 2u : div > 65536u ? 65536u : div;
    pin_clr(PIN_MIC_INJ); /* never into the BK4829's microphone input */
    on = false;
    crm_periph_clock_enable(CRM_TMR6_PERIPH_CLOCK, TRUE);
    tmr_counter_enable(TMR6, FALSE);
    tmr_base_init(TMR6, div - 1u, psc - 1u);
    tmr_primary_mode_select(TMR6, TMR_PRIMARY_SEL_OVERFLOW);
    pin_analog(PIN(GPIOA, 4));
    clock_on();
    DAC->d1dth12r = 2048u - (amp + 1u) / 2u; /* the triangle's base: centred, its top at most 4095 (full scale) */
    DAC->ctrl = (DAC->ctrl & ~CTRL_D1BITS) | CTRL_D1EN | CTRL_D1TRGEN | CTRL_D1TRI | ((uint32_t)level << 8);
    check_d2();
    tone_on = true;
}

void dac1_tone_gate(bool g)
{
    if (tone_on) {
        tmr_counter_enable(TMR6, g ? TRUE : FALSE);
    }
}

void dac1_tone_off(void)
{
    if (!tone_on) {
        return;
    }
    tmr_counter_enable(TMR6, FALSE);
    pin_clr(PIN_MIC_INJ);
    if ((CRM->apb1en & DAC_RST_BIT) && !(CRM->apb1rst & DAC_RST_BIT)) {
        DAC->ctrl &= ~CTRL_D1BITS;
        maybe_reset();
    }
    crm_periph_clock_enable(CRM_TMR6_PERIPH_CLOCK, FALSE);
    tone_on = false;
}

void dac2_pa_set(uint8_t v)
{
    if (!txleak_pa_keyed() || v > TXPA_DRIVE_MAX) {
        dac2_pa_off();
        return;
    }
    clock_on();
    DAC->d2dth8r = v;
    if (!(DAC->ctrl & CTRL_D2EN)) {
        DAC->ctrl |= CTRL_D2EN;
        pin_analog(PIN_PA_DRIVE);
    }
}

void dac2_pa_off(void)
{
    if ((CRM->apb1en & DAC_RST_BIT) && !(CRM->apb1rst & DAC_RST_BIT)) {
        DAC->d2dth8r = 0;
        pin_clr(PIN_PA_DRIVE);
        pin_mode(PIN_PA_DRIVE, PIN_CFG_OUT_PP); /* PA5 a low GPIO again */
        DAC->ctrl &= ~CTRL_D2EN;
        maybe_reset();
    } else {
        pin_clr(PIN_PA_DRIVE);
        pin_mode(PIN_PA_DRIVE, PIN_CFG_OUT_PP);
    }
}
