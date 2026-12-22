/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* ST7789V display (240 x 320 portrait, RGB565) on the bit-banged 8080 8-bit bus, and 8x16 text. */
#ifndef POC_LCD_H
#define POC_LCD_H

#include <stdbool.h>
#include <stdint.h>

#define LCD_W 240u
#define LCD_H 320u

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
#define C_BLACK  0x0000u
#define C_WHITE  0xFFFFu
#define C_RED    0xF800u
#define C_GREEN  0x07E0u
#define C_BLUE   0x001Fu
#define C_YELLOW 0xFFE0u
#define C_CYAN   0x07FFu
#define C_GRAY   0x8410u
#define C_DARK   0x2104u

/* Start-up (about 400 ms, sleeps with vTaskDelay: call from a task), screen cleared to `bg`, then on. */
void lcd_init(uint16_t bg);
void lcd_backlight(unsigned pct); /* 0 off, 1-99 dimmed (PWM), 100 full */
/* Pixel streaming: a window, then w*h pixels row by row, then end. */
void lcd_begin(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
void lcd_pixels(const uint16_t *px, uint32_t n);
void lcd_end(void);
void lcd_on(bool on);
void lcd_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
/* Text at (x, y), font 8x16 times `scale`; clipped at the right edge. Returns the x after the last character. */
uint16_t lcd_text(uint16_t x, uint16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale);

#endif
