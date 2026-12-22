/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "lcd.h"
#include "board.h"
#include "clock.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_tmr.h"
#include "FreeRTOS.h"
#include "task.h"

extern const uint8_t font8x16[95][16];

/* ST7789V commands (datasheet). */
#define SWRESET 0x01u
#define SLPOUT  0x11u
#define NORON   0x13u
#define INVON   0x21u
#define DISPOFF 0x28u
#define DISPON  0x29u
#define CASET   0x2Au
#define RASET   0x2Bu
#define RAMWR   0x2Cu
#define MADCTL  0x36u
#define COLMOD  0x3Au

/* Panel mounting as stock: rows and columns flipped. IPS panel: inversion on. */
#define MADCTL_RT950 0xC0u

#define DATA_PORT GPIOD

/* One byte on the bus: WR low, data on PD8-PD15, WR high (the panel latches on the rising edge).
 * Each step is read back so the writes are not merged; nops stretch WR low to about 120 ns and high to about
 * 200 ns at 240 MHz, well inside the 8080 limits and close to stock's timing. */
#define NOP10 "nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n"
static inline void bus_byte(uint8_t b)
{
    DATA_PORT->clr = 1u << 0; /* WR low */
    (void)DATA_PORT->odt;
    DATA_PORT->scr = ((uint32_t)b << 8) | ((uint32_t)(uint8_t)~b << 24);
    (void)DATA_PORT->odt;
    __asm volatile(NOP10 NOP10);
    DATA_PORT->scr = 1u << 0; /* WR high */
    (void)DATA_PORT->odt;
    __asm volatile(NOP10 NOP10 NOP10 NOP10);
}

static void cmd(uint8_t c)
{
    pin_clr(PIN_LCD_DC);
    pin_clr(PIN_LCD_CS);
    bus_byte(c);
    pin_set(PIN_LCD_CS);
    pin_set(PIN_LCD_DC);
}

static void data(const uint8_t *d, uint32_t n)
{
    pin_clr(PIN_LCD_CS);
    while (n--) {
        bus_byte(*d++);
    }
    pin_set(PIN_LCD_CS);
}

static void cmd_data(uint8_t c, const uint8_t *d, uint32_t n)
{
    cmd(c);
    if (n) {
        data(d, n);
    }
}

static uint32_t window(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    if (x >= LCD_W || y >= LCD_H || w == 0 || h == 0) {
        return 0;
    }
    uint16_t x1 = (uint16_t)((x + w > LCD_W ? LCD_W : x + w) - 1u);
    uint16_t y1 = (uint16_t)((y + h > LCD_H ? LCD_H : y + h) - 1u);
    uint8_t ca[4] = {(uint8_t)(x >> 8), (uint8_t)x, (uint8_t)(x1 >> 8), (uint8_t)x1};
    uint8_t ra[4] = {(uint8_t)(y >> 8), (uint8_t)y, (uint8_t)(y1 >> 8), (uint8_t)y1};
    cmd_data(CASET, ca, 4);
    cmd_data(RASET, ra, 4);
    cmd(RAMWR);
    return (uint32_t)(x1 - x + 1u) * (uint32_t)(y1 - y + 1u);
}

void lcd_begin(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    window(x, y, w, h);
    pin_clr(PIN_LCD_CS);
}

void lcd_pixels(const uint16_t *px, uint32_t n)
{
    while (n--) {
        uint16_t c = *px++;
        bus_byte((uint8_t)(c >> 8));
        bus_byte((uint8_t)c);
    }
}

void lcd_end(void) { pin_set(PIN_LCD_CS); }

/* Backlight on PC6. Full brightness: the pin held high, nothing switching. Dimmer: TMR3 channel 1 (remapped to
 * PC6, IOMUX TMR3_GMUX_0011) as PWM at 20 kHz, above hearing, so no audio tone from the LED current. */
#define BL_PWM_HZ 20000u
#define BL_TOP    (TMR_HZ / BL_PWM_HZ) /* 12000 counts: 0.01 % steps */

void lcd_backlight(unsigned pct)
{
    static bool pwm;
    if (pct >= 100u || pct == 0u) {
        pin_output(PIN_LIGHT_LCD, pct != 0u); /* the pin itself, the timer let go */
        if (pwm) {
            tmr_counter_enable(TMR3, FALSE);
            pwm = false;
        }
        return;
    }
    if (!pwm) {
        crm_periph_clock_enable(CRM_TMR3_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
        gpio_pin_remap_config(TMR3_GMUX_0011, TRUE); /* CH1 on PC6; CH2-4 (PC7-PC9) stay plain pins */
        tmr_counter_enable(TMR3, FALSE);
        tmr_base_init(TMR3, BL_TOP - 1u, 0u);
        tmr_cnt_dir_set(TMR3, TMR_COUNT_UP);
        tmr_output_config_type o;
        tmr_output_default_para_init(&o);
        o.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_A; /* high while the count is below the compare value */
        o.oc_output_state = TRUE;
        o.oc_polarity = TMR_OUTPUT_ACTIVE_HIGH;
        tmr_output_channel_config(TMR3, TMR_SELECT_CHANNEL_1, &o);
        tmr_output_channel_buffer_enable(TMR3, TMR_SELECT_CHANNEL_1, TRUE);
    }
    tmr_channel_value_set(TMR3, TMR_SELECT_CHANNEL_1, BL_TOP * pct / 100u);
    if (!pwm) {
        tmr_counter_enable(TMR3, TRUE);
        pin_mode(PIN_LIGHT_LCD, PIN_CFG_AF_PP); /* the timer drives the pin from now */
        pwm = true;
    }
}

void lcd_on(bool on) { cmd(on ? DISPON : DISPOFF); }

void lcd_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    uint32_t n = window(x, y, w, h);
    uint8_t hi = (uint8_t)(color >> 8), lo = (uint8_t)color;
    pin_clr(PIN_LCD_CS);
    while (n--) {
        bus_byte(hi);
        bus_byte(lo);
    }
    pin_set(PIN_LCD_CS);
}

uint16_t lcd_text(uint16_t x, uint16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (scale == 0) {
        scale = 1;
    }
    uint16_t cw = (uint16_t)(8u * scale), chh = (uint16_t)(16u * scale);
    uint32_t len = 0;
    while (s[len] && x + (len + 1u) * cw <= LCD_W) {
        len++;
    }
    if (len == 0) {
        return x;
    }
    window(x, y, (uint16_t)(len * cw), chh);
    uint8_t fh = (uint8_t)(fg >> 8), fl = (uint8_t)fg, bh = (uint8_t)(bg >> 8), bl = (uint8_t)bg;
    pin_clr(PIN_LCD_CS);
    for (uint16_t row = 0; row < chh; row++) {
        for (uint32_t i = 0; i < len; i++) {
            uint8_t c = (uint8_t)s[i];
            uint8_t bits = (c >= 32 && c < 127) ? font8x16[c - 32][row / scale] : 0;
            for (uint8_t px = 0; px < 8; px++) {
                bool on = bits & (0x80u >> px);
                for (uint8_t k = 0; k < scale; k++) {
                    bus_byte(on ? fh : bh);
                    bus_byte(on ? fl : bl);
                }
            }
        }
    }
    pin_set(PIN_LCD_CS);
    return (uint16_t)(x + len * cw);
}

/* lcd_init() also runs before the scheduler (the start-up error screen, src/platform/memsetup.c): busy-wait then. */
static void wait_ms(uint32_t ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        vTaskDelay(pdMS_TO_TICKS(ms));
    } else {
        delay_us(ms * 1000u);
    }
}

void lcd_init(uint16_t bg)
{
    pin_mode(PIN_LCD_WR, PIN_CFG_OUT_PP_FAST);
    pin_set(PIN_LCD_WR);
    pin_mode(PIN_LCD_CS, PIN_CFG_OUT_PP_FAST);
    pin_set(PIN_LCD_CS);
    pin_mode(PIN_LCD_DC, PIN_CFG_OUT_PP_FAST);
    pin_set(PIN_LCD_DC);
    pin_output(PIN_LCD_RST, true);
    for (uint8_t n = 8; n < 16; n++) {
        pin_mode(PIN(GPIOD, n), PIN_CFG_OUT_PP_FAST);
    }

    wait_ms(1);
    pin_clr(PIN_LCD_RST);
    wait_ms(10);
    pin_set(PIN_LCD_RST);
    wait_ms(120);
    cmd(SWRESET);
    wait_ms(150);
    cmd(SLPOUT);
    wait_ms(120);
    const uint8_t colmod = 0x55, madctl = MADCTL_RT950;
    cmd_data(COLMOD, &colmod, 1);
    cmd_data(MADCTL, &madctl, 1);
    cmd(INVON);
    cmd(NORON);
    lcd_fill(0, 0, LCD_W, LCD_H, bg);
    lcd_on(true);
}
