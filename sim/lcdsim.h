/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The display for the simulators: a frame buffer behind the firmware's lcd.h, saved as PPM. */
#ifndef LCDSIM_H
#define LCDSIM_H
#include "lcd.h"

#include <stdio.h>

extern const uint8_t font8x16[95][16];

/* ---- display ---- */
static uint16_t fb[LCD_H][LCD_W];
static uint16_t win_x, win_y, win_w, win_h, win_i;

void lcd_init(uint16_t bg) { lcd_fill(0, 0, LCD_W, LCD_H, bg); }
void lcd_backlight(unsigned pct) { (void)pct; }
void lcd_on(bool on) { (void)on; }
void lcd_begin(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    win_x = x;
    win_y = y;
    win_w = w;
    win_h = h;
    win_i = 0;
}
void lcd_pixels(const uint16_t *px, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++, win_i++) {
        uint32_t x = win_x + win_i % win_w, y = win_y + win_i / win_w;
        if (x < LCD_W && y < LCD_H) {
            fb[y][x] = px[i];
        }
    }
}
void lcd_end(void) {}
void lcd_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    for (uint32_t j = y; j < (uint32_t)y + h && j < LCD_H; j++) {
        for (uint32_t i = x; i < (uint32_t)x + w && i < LCD_W; i++) {
            fb[j][i] = color;
        }
    }
}
uint16_t lcd_text(uint16_t x, uint16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (!scale) {
        scale = 1;
    }
    uint16_t cw = 8u * scale;
    for (; *s && x + cw <= LCD_W; s++, x += cw) {
        uint8_t c = (uint8_t)*s;
        for (int r = 0; r < 16 * scale; r++) {
            uint8_t bits = (c >= 32 && c < 127) ? font8x16[c - 32][r / scale] : 0;
            for (int p = 0; p < 8 * scale; p++) {
                if (y + r < LCD_H) {
                    fb[y + r][x + p] = (bits & (0x80u >> (p / scale))) ? fg : bg;
                }
            }
        }
    }
    return x;
}

static void save(const char *dir, const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return;
    }
    fprintf(f, "P6 %u %u 255\n", LCD_W, LCD_H);
    for (uint32_t y = 0; y < LCD_H; y++) {
        for (uint32_t x = 0; x < LCD_W; x++) {
            uint16_t c = fb[y][x];
            uint8_t px[3] = {(uint8_t)((c >> 8) & 0xF8), (uint8_t)((c >> 3) & 0xFC), (uint8_t)((c << 3) & 0xF8)};
            fwrite(px, 1, 3, f);
        }
    }
    fclose(f);
}

#endif
