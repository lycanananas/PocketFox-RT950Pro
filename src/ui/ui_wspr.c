/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The WSPR app's screen and keys. */
#include "ui_int.h"

/* ---- WSPR ---- */
/* WSPR's waterfall: 1390-1610 Hz (its decoder's spectrogram) of the period so far, newest on top, a line per three
 * rows (1 s), `lines` pixels from text row r0; its scale on the row under it. */
static void wspr_waterfall(int r0, int height, bool force)
{
    enum { AGG = 3, X0 = 5, W = 230 };
    static const uint8_t lv[16] = {0, 4, 8, 12, 16, 20, 24, 28, 34, 40, 48, 56, 68, 84, 106, 134}; /* 0.5 dB, as FT8 */
    static uint16_t drawn = UINT16_MAX;
    uint16_t nr = wspr_wf_rows(), top = nr / AGG;
    int ra = r0 + (height + CH - 1) / CH; /* the scale's row */
    if (force || !rc[ra].valid) {
        lcd_fill(0, (uint16_t)(ra * CH), LCD_W, CH, C_BLACK);
        for (int f = 1400; f <= 1600; f += 50) { /* each label centred on its frequency */
            char t[6];
            snprintf(t, sizeof t, "%d", f);
            int x = X0 + (f - (int)WSPR_WF_LO_HZ) * W / (int)(WSPR_WF_HI_HZ - WSPR_WF_LO_HZ);
            lcd_fill((uint16_t)x, (uint16_t)(ra * CH), 1, 3, C_GRAY);
            x -= 2 * CW;
            lcd_text((uint16_t)(x < 0 ? 0 : x > (int)LCD_W - 4 * CW ? (int)LCD_W - 4 * CW : x), (uint16_t)(ra * CH + 2),
                     t, C_GRAY, C_BLACK, 1);
        }
        rc[ra].valid = true;
    }
    if (!force && top == drawn) {
        return;
    }
    static uint16_t px[LCD_W] UI_RAM2;
    static uint8_t v[W] UI_RAM2, m[W] UI_RAM2;
    for (int l = 0; l < height; l++) {
        bool any = false;
        memset(m, 0, sizeof m);
        if (top > (uint16_t)l) {
            uint32_t g = (uint32_t)(top - 1u - (uint16_t)l);
            for (uint32_t a = 0; a < AGG; a++) {
                if (wspr_wf_row(g * AGG + a, v, W)) {
                    any = true;
                    for (int x = 0; x < W; x++) {
                        m[x] = v[x] > m[x] ? v[x] : m[x];
                    }
                }
            }
        }
        for (int x = 0; x < (int)LCD_W; x++) {
            int c = x - X0;
            unsigned g = 0;
            if (any && c >= 0 && c < W) {
                while (g < 15u && m[c] >= lv[g + 1u]) {
                    g++;
                }
            }
            px[x] = any && c >= 0 && c < W ? pal[g] : C_BLACK;
        }
        lcd_begin(0, (uint16_t)(r0 * CH + l), LCD_W, 1);
        lcd_pixels(px, LCD_W);
        lcd_end();
    }
    for (int r = r0; r < ra; r++) {
        rc[r].valid = true;
    }
    drawn = top;
}

void ui_wspr_screen(void)
{
    wspr_stat_t s = wspr_stats();
    if (toast_on()) {
        row(1, toast_text, C_CY, C_DARK);
    } else {
        row(1, " WSPR  receive only (beta)", C_YELLOW, C_DARK);
    }
    uint64_t now = utc_ms();
    uint32_t pos = (uint32_t)(now % WSPR_PERIOD_MS) / 1000u;
    if (s.decoding) {
        row(2, " Decoding", C_CY, C_BLACK);
    } else if (pos < 114u) {
        rowf(2, C_WHITE, C_BLACK, " Receiving  decode in %lus", (unsigned long)(114u - pos));
    } else {
        rowf(2, C_WHITE, C_BLACK, " Next period in %lus", (unsigned long)(120u - pos));
    }
    if (s.last_period != INT32_MIN) {
        char hms[9];
        utc_hms((uint64_t)s.last_period * WSPR_PERIOD_MS, hms);
        rowf(3, C_GRAY, C_BLACK, " %.5s  %u decoded", hms, s.last_dec);
    } else {
        row(3, " No period decoded yet", C_GRAY, C_BLACK);
    }
    wspr_waterfall(4, 64, scr_drawn != SC_WSPR);
    row(9, " UTC   dB   Hz Message", C_GRAY, C_DARK);
    /* newest first */
    uint32_t n = wspr_msg_count();
    for (int r = 10; r < 17; r++) {
        uint32_t k = (uint32_t)(r - 10);
        wspr_msg_t m;
        if (k < n && wspr_msg_get(n - 1u - k, &m)) {
            char hms[9];
            utc_hms((uint64_t)m.period * WSPR_PERIOD_MS, hms);
            rowf(r, C_WHITE, C_BLACK, " %.2s%.2s %3d %4u %.15s", hms, hms + 3, m.snr, m.hz, m.text);
        } else {
            row(r, "", C_WHITE, C_BLACK);
        }
    }
}

void ui_wspr_key(const key_ev_t *e)
{
    if (e->key == K_BACK) {
        go(SC_HOME);
    } else if (e->key == K_ABC || e->key == K_STAR) {
        int b = band_step(cfg.band, e->key == K_ABC ? 1 : -1);
        radio_set_band(b);
        band_save = b;
        char t[COLS + 1];
        char f[14];
        snprintf(t, sizeof t, "%s %s", band_name(b), freq_mhz(band_dial(b), 4, f, sizeof f));
        toast(t);
    }
}


/* ---- what ui.c does for WSPR (ui_app_t) ---- */
static const help_t help_wspr[] = {{"ABC *", "band up / down"}, {"BACK", "Home"}};

static uint32_t wspr_hz(void) { return band_dial(cfg.band); }

static void wspr_title(char *t, size_t n)
{
    char f[14];
    snprintf(t, n, "WSPR %6s", freq_mhz(band_dial(cfg.band), 3, f, sizeof f)); /* the frequency says the band */
}

static void wspr_idle(int r) { row(r, " Receive only  A/B/C band", C_GRAY, C_DGRAY); }

const ui_app_t ui_wspr = {.screen = SC_WSPR, .name = "WSPR", .help = HELP(help_wspr), .menu = ML_MAIN,
                          .log_mode = QLOG_FT8, .hz = wspr_hz, .title = wspr_title, .idle = wspr_idle};
