/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "board.h"
#include "clock.h"
#include "console.h"

#include <stdio.h>

void pin_mode(pin_t p, uint32_t cfg)
{
    volatile uint32_t *reg = (p.n < 8) ? &p.port->cfglr : &p.port->cfghr;
    uint32_t shift = (uint32_t)(p.n & 7u) * 4u;
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    *reg = (*reg & ~(0xFu << shift)) | ((cfg & 0xFu) << shift);
    __set_PRIMASK(primask);
}

void pin_output(pin_t p, bool level)
{
    pin_write(p, level); /* level first, so the pin never glitches */
    pin_mode(p, PIN_CFG_OUT_PP);
}

void pin_input_pullup(pin_t p)
{
    pin_set(p); /* ODT = 1 selects the pull-up */
    pin_mode(p, PIN_CFG_IN_PULL);
}

void pin_input_float(pin_t p) { pin_mode(p, PIN_CFG_IN_FLOAT); }
void pin_analog(pin_t p) { pin_mode(p, PIN_CFG_ANALOG); }

/* Pins driven low in the safe state: every RF select and the PA drive, the amplifiers, the relay, the Si4732 input
 * selects, PE9 (BK4829/RF cluster), the mic injection and audio switches, and the unused PA3/PB2. */
static const pin_t safe_low[] = {
    PIN_VHF_RX, PIN_VHF_TX, PIN_UHF_RX, PIN_UHF_TX, PIN_HF_RX, PIN_HF_TX, PIN_PA_DRIVE,
    PIN_AMP_EN0, PIN_AMP_EN1, PIN_RELAY, PIN_SI_IN0, PIN_SI_IN1, PIN(GPIOE, 9),
    PIN_MIC_INJ, PIN_PC9, PIN_ACC_ROUTE, PIN_SPARE_ADC, PIN(GPIOB, 2), PIN_BK_SCK,
};

static const pin_t safe_high[] = {
    PIN_BK_CS0, PIN_BK_CS1, PIN_FLASH_CS, PIN_POWER_HOLD, PIN_UART_TX,
};

void board_safe_state(void)
{
    CRM->apb2en |= (1u << 0) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6); /* IOMUX, GPIOA-E */
    CRM->apb1rst |= (1u << 29); /* hold the DAC in reset: it can never drive PA4/PA5 */
    for (unsigned i = 0; i < sizeof safe_low / sizeof safe_low[0]; i++) {
        pin_output(safe_low[i], false);
    }
    for (unsigned i = 0; i < sizeof safe_high / sizeof safe_high[0]; i++) {
        pin_output(safe_high[i], true);
    }
}

void board_init(void)
{
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    gpio_pin_remap_config(SWJTAG_GMUX_010, TRUE); /* JTAG off, SWD kept: frees PA15, PB3, PB4 */

    pin_output(PIN_REPEAT, true); /* stock's receive state: the mic, not the receiver, feeds the transmitter */
    pin_output(PIN_LED_RED, false);
    pin_output(PIN_LED_GREEN, false);
    pin_output(PIN_LIGHT_LCD, false);
    pin_output(PIN_LIGHT_KEYS, false);
    pin_input_pullup(PIN_POWER_SW);
    pin_input_pullup(PIN_ACC_DET);
    pin_output(PIN_SI_RST, false); /* Si4732 held in reset until used */
    pin_output(PIN_GPS_PWR_N, true);
    pin_output(PIN_BT_PWR, false);
    pin_output(PIN(GPIOB, 10), false); /* the GPS module's RX: held low, nothing is sent to it */
    pin_input_float(PIN(GPIOA, 9));
    pin_analog(PIN(GPIOA, 4));
    pin_input_pullup(PIN(GPIOC, 7));
    pin_input_pullup(PIN(GPIOC, 8));
    pin_analog(PIN_AF_ADC);
    pin_input_pullup(PIN_BK_SDA);
    pin_input_pullup(PIN_SI_SCL);
    pin_input_pullup(PIN_SI_SDA);
}

void board_led(bool red, bool green)
{
    pin_write(PIN_LED_RED, red);
    pin_write(PIN_LED_GREEN, green);
}

bool board_power_switch_off(void) { return pin_read(PIN_POWER_SW); }

void board_power_off(void)
{
    __disable_irq();
    board_safe_state();
    board_led(false, false);
    pin_clr(PIN_POWER_HOLD);
    for (;;) {
        /* Powered from the cable or the switch flipped back: stay safe and idle. */
        __WFI();
    }
}

static void busy_ms(uint32_t ms)
{
    /* Interrupts are off here: a plain loop of about 10 cycles a turn at SYSCLK_HZ, good enough for a debounce. */
    for (volatile uint32_t i = 0; i < ms * (SYSCLK_HZ / 10000u); i++) {
    }
}

void board_fault(const char *what, uint32_t pc)
{
    __disable_irq();
    board_safe_state();
    board_led(true, false);
    if (CRM->apb1en & (1u << 19)) {
        pin_mode(PIN_UART_TX, PIN_CFG_AF_PP); /* the safe state made it a GPIO: the cable gets the message again */
    }
    char line[160];
    snprintf(line, sizeof line, "\r\n*** FAULT %s pc=0x%08lx\r\n", what ? what : "?", (unsigned long)pc);
    console_panic_write(line);
    for (;;) {
        if (board_power_switch_off()) {
            busy_ms(50);
            if (board_power_switch_off()) {
                board_power_off();
            }
        }
    }
}

void board_fault_assert(const char *file, int line)
{
    char what[64];
    snprintf(what, sizeof what, "assert %s:%d", file, line);
    board_fault(what, 0);
}

static const struct {
    const char *name;
    pin_t a;
    pin_t b;
    bool two;
} sw_table[SW_COUNT] = {
    [SW_PE1] = {"pe1", PIN_ACC_ROUTE, PIN_ACC_ROUTE, false},
    [SW_PC9] = {"pc9", PIN_PC9, PIN_PC9, false},
    [SW_PA15] = {"pa15", PIN_REPEAT, PIN_REPEAT, false},
    [SW_AMP] = {"amp", PIN_AMP_EN0, PIN_AMP_EN1, true},
    [SW_PC12] = {"pc12", PIN_MIC_INJ, PIN_MIC_INJ, false},
};

bool board_sw_set(board_sw_t sw, bool on)
{
    if (sw >= SW_COUNT) {
        return false;
    }
    pin_write(sw_table[sw].a, on);
    if (sw_table[sw].two) {
        pin_write(sw_table[sw].b, on);
    }
    return true;
}

bool board_sw_get(board_sw_t sw) { return sw < SW_COUNT && pin_out_level(sw_table[sw].a); }

const char *board_sw_name(board_sw_t sw) { return sw < SW_COUNT ? sw_table[sw].name : "?"; }
