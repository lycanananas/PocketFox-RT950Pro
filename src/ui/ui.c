/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* GUI: 240 x 320, 8x16 text = 30 x 20 cells. Rows are cached and drawn only when
 * they change; the waterfall is drawn when a new line arrives. */
#include "apps.h"
#include "battery.h"
#include "bandplan.h"
#include "ui.h"
#include "gps.h"
#include "app.h"
#include "keys.h"
#include "console.h"
#include "cwdec.h"
#include "cwrx.h"
#include "wsprtx.h"
#include "fmradio.h"
#include "fmtone.h"
#include "fmmem.h"
#include "bandplan.h"
#include "lcd.h"
#include "logo.h"
#include "textedit.h"
#include "qlog.h"
#include "qso.h"
#include "radio.h"
#include "ftxradio.h"
#include "rx.h"
#include "wsprrx.h"

#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COLS 30
#define ROWS 20
#define CW   8
#define CH   16

#define C_HEAD   RGB(16, 40, 96)
#define C_SEL    RGB(50, 50, 90)
#define C_DGRAY  RGB(25, 25, 25)
#define C_CHIP   RGB(200, 200, 200)
#define C_ORANGE RGB(255, 140, 0)
#define C_LGREEN RGB(0, 220, 0)
#define C_LRED   RGB(255, 60, 60)
#define C_TXDARK RGB(170, 20, 20)
#define C_RXBAR  RGB(0, 90, 160)
#define C_DECWIN RGB(70, 40, 0)
#define C_CY     RGB(0, 210, 230)

typedef enum { SC_RX = 0, SC_WF, SC_QSO, SC_DETAIL, SC_MENU, SC_STATUS, SC_HELP, SC_ABOUT, SC_CLOCK, SC_LOG, SC_LOGD,
               SC_HOME, SC_HFRX, SC_WSPR, SC_FM } screen_t;

static const uint16_t pal[16] = {
    RGB(0, 0, 0),      RGB(0, 0, 40),     RGB(0, 0, 80),     RGB(0, 20, 120),  RGB(0, 50, 160),  RGB(0, 90, 190),
    RGB(0, 130, 210),  RGB(0, 170, 200),  RGB(40, 200, 160), RGB(100, 220, 100), RGB(170, 230, 40), RGB(230, 230, 0),
    RGB(255, 190, 0),  RGB(255, 130, 0),  RGB(255, 60, 0),   RGB(255, 255, 255),
};

static screen_t scr = SC_HOME, scr_drawn = (screen_t)-1;

/* ---- row cache ---- */
static struct {
    char t[COLS + 1];
    uint16_t fg, bg;
    uint8_t seg0, segn; /* a part in its own colour: columns seg0..seg0+segn-1 */
    uint16_t segfg;
    bool chip; /* the part is a key name, drawn as a key chip */
    bool valid;
} rc[ROWS];

static void row_invalidate_all(void)
{
    for (int i = 0; i < ROWS; i++) {
        rc[i].valid = false;
    }
}

/* Text row, padded to the full width; columns seg0..seg0+segn-1 in segfg. */
static void row_any(int r, const char *s, uint16_t fg, uint16_t bg, int seg0, int segn, uint16_t segfg, bool chip)
{
    char t[COLS + 1];
    size_t n = strlen(s);
    if (n > COLS) {
        n = COLS;
    }
    memcpy(t, s, n);
    memset(t + n, ' ', COLS - n);
    t[COLS] = 0;
    if (seg0 < 0 || seg0 >= (int)COLS || segn <= 0) {
        seg0 = segn = 0;
    } else if (seg0 + segn > (int)COLS) {
        segn = (int)COLS - seg0;
    }
    if (rc[r].valid && rc[r].fg == fg && rc[r].bg == bg && rc[r].seg0 == seg0 && rc[r].segn == segn &&
        (!segn || (rc[r].segfg == segfg && rc[r].chip == chip)) && !memcmp(rc[r].t, t, COLS)) {
        return;
    }
    lcd_text(0, (uint16_t)(r * CH), t, fg, bg, 1);
    if (segn) {
        char g[COLS + 1];
        memcpy(g, t + seg0, (size_t)segn);
        g[segn] = 0;
        if (chip) { /* as in the key lines: a light box, black letters */
            uint16_t x = (uint16_t)(seg0 * CW), y = (uint16_t)(r * CH);
            lcd_fill(x, (uint16_t)(y + 1u), (uint16_t)(segn * CW + 4), CH - 2, C_CHIP);
            lcd_text((uint16_t)(x + 2u), y, g, C_BLACK, C_CHIP, 1);
        } else {
            lcd_text((uint16_t)(seg0 * CW), (uint16_t)(r * CH), g, segfg, bg, 1);
        }
    }
    memcpy(rc[r].t, t, COLS + 1);
    rc[r].fg = fg;
    rc[r].bg = bg;
    rc[r].seg0 = (uint8_t)seg0;
    rc[r].segn = (uint8_t)segn;
    rc[r].segfg = segfg;
    rc[r].chip = chip;
    rc[r].valid = true;
}

static void row_seg(int r, const char *s, uint16_t fg, uint16_t bg, int seg0, int segn, uint16_t segfg)
{
    row_any(r, s, fg, bg, seg0, segn, segfg, false);
}

/* Text row with a key name (columns k0..k0+kn-1) drawn as a key chip. */
static void row_key(int r, const char *s, uint16_t fg, uint16_t bg, int k0, int kn)
{
    row_any(r, s, fg, bg, k0, kn, C_BLACK, true);
}

static void row(int r, const char *s, uint16_t fg, uint16_t bg) { row_seg(r, s, fg, bg, 0, 0, 0); }

/* Row owned by graphics: mark it so text redraws it later. */
static void row_gfx(int r) { rc[r].valid = false; }

static void rowf(int r, uint16_t fg, uint16_t bg, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void rowf(int r, uint16_t fg, uint16_t bg, const char *fmt, ...)
{
    char b[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    row(r, b, fg, bg);
}

static bool hf_app(void); /* the HF receiver or CW runs (the radio's HF receiver mode) */

/* ---- pieces ---- */
static void header(void)
{
    char clk[10]; /* "hh:mm:ssZ": UTC */
    utc_hms(utc_ms(), clk);
    strcat(clk, "Z");
    uint32_t dial = band_dial(cfg.band);
    char t[COLS + 1];
    if (hf_app()) {
        hfrx_t h = radio_hfrx_get();
        char k[12];
        hfrx_format_khz(h.hz, k, sizeof k);
        snprintf(t, sizeof t, "%s %s", k, hfrx_mode_name(h.mode));
    } else if (apps_running() < 0) {
        snprintf(t, sizeof t, "Home"); /* nothing runs */
    } else if (apps_running() == APP_FM) {
        uint32_t hz = cfg.fm.vfo[cfg.fm.active & 1].hz;
        snprintf(t, sizeof t, "FM %c %lu.%04lu", 'A' + (cfg.fm.active & 1), (unsigned long)(hz / 1000000u),
                 (unsigned long)(hz / 100u % 10000u));
    } else {
        /* the mode that runs, so FT4 (the same receive screen as FT8) is told apart; 13 columns: "FT4 C1 28.180",
         * "WSPR 28.124" (the frequency says the band) */
        const char *m = apps_running() == APP_FT4 ? "FT4" : apps_running() == APP_WSPR ? "WSPR" : "FT8";
        if (band_custom(cfg.band) && strlen(m) == 3u) {
            snprintf(t, sizeof t, "%s C%d %2lu.%03lu", m, cfg.band - BAND_QRG + 1, (unsigned long)(dial / 1000000u),
                     (unsigned long)(dial / 1000u % 1000u));
        } else {
            snprintf(t, sizeof t, "%s %2lu.%03lu", m, (unsigned long)(dial / 1000000u),
                     (unsigned long)(dial / 1000u % 1000u));
        }
    }
    /* one text row, then the TX tag and the clock over it in their colours: drawn as segments */
    static char last[64];
    static uint16_t last_clk_col;
    static bool last_tx;
    bool tx = radio_status().state == RS_TX;
    uint16_t cc = utc_valid() ? C_LGREEN : C_YELLOW;
    /* battery: read every 5 s, not while transmitting (the pack sags under load) */
    static TickType_t bat_t;
    if (!tx && (bat_t == 0 || xTaskGetTickCount() - bat_t >= pdMS_TO_TICKS(5000))) {
        battery_read_mv();
        bat_t = xTaskGetTickCount();
    }
    uint8_t pct = battery_pct(battery_mv());
    uint16_t bc = pct > 40u ? C_LGREEN : pct > 15u ? C_YELLOW : C_LRED;
    char bat[8]; /* 4 columns: " 85%" or "7.9V" */
    if (cfg.bat_volts) {
        unsigned dv = (battery_mv() + 50u) / 100u; /* 0.1 V */
        if (dv < 100u) {
            snprintf(bat, sizeof bat, "%u.%uV", dv / 10u, dv % 10u);
        } else {
            snprintf(bat, sizeof bat, "%3uV", dv / 10u);
        }
    } else {
        snprintf(bat, sizeof bat, "%3u%%", pct);
    }
    char full[64];
    snprintf(full, sizeof full, "%-13s%-2s%s%s", t, tx ? "TX" : "", bat, clk);
    if (rc[0].valid && !strcmp(last, full) && last_clk_col == cc && last_tx == tx) {
        return;
    }
    char seg[COLS + 1];
    snprintf(seg, sizeof seg, "%-13s", t);
    lcd_text(0, 0, seg, C_WHITE, C_HEAD, 1);
    lcd_text(13 * CW, 0, tx ? "TX" : "  ", C_WHITE, tx ? C_RED : C_HEAD, 1);
    lcd_text(15 * CW, 0, " ", C_WHITE, C_HEAD, 1);
    lcd_text(16 * CW, 0, bat, bc, C_HEAD, 1);
    lcd_text(20 * CW, 0, " ", C_WHITE, C_HEAD, 1);
    lcd_text(21 * CW, 0, clk, cc, C_HEAD, 1);
    strcpy(last, full);
    last_clk_col = cc;
    last_tx = tx;
    rc[0].valid = true;
}

/* Signal level from the receiver's dBuV (50 ohm: dBm = dBuV - 107), as dBm or S units (HF: S9 = -73 dBm, 6 dB
 * per S unit). */
/* S units as IARU Region 1 / ITU for HF: S9 = -73 dBm (50 uV at 50 ohm), 6 dB per unit. */
static int s_units(int dbm)
{
    int s = 9 - (-73 - dbm + 5) / 6;
    return s < 0 ? 0 : s;
}

static void sig_text(char *b, size_t n, uint8_t dbuv)
{
    int dbm = (int)dbuv - 107;
    if (!cfg.sig_s) {
        snprintf(b, n, "%ddBm", dbm);
    } else if (dbm > -73) {
        snprintf(b, n, "S9+%d", dbm + 73);
    } else {
        snprintf(b, n, "S%d", s_units(dbm));
    }
}

/* Colour of the band noise level (the receiver's signal with no FT8 on it is mostly noise): S3 or less quiet,
 * S4-S5 fair, S6-S7 noisy, S8 and up loud (weak stations lost). */
static uint16_t sig_colour(uint8_t dbuv)
{
    int dbm = (int)dbuv - 107, s = dbm > -73 ? 9 : s_units(dbm);
    return s <= 3 ? C_LGREEN : s <= 5 ? C_YELLOW : s <= 7 ? C_ORANGE : C_LRED;
}

static int chx(int i) { return 5 + i * 230 / (int)RX_WF_CH; }

static void progress(int r)
{
    static int last_x = -1;
    static bool last_tx;
    bool tx = radio_status().state == RS_TX;
    uint32_t pos = (uint32_t)(utc_ms() % RX_SLOT_MS);
    int x = 4 + (int)(232u * pos / RX_SLOT_MS);
    if (rc[r].valid && x == last_x && tx == last_tx) {
        return;
    }
    uint16_t y = (uint16_t)(r * CH);
    if (!rc[r].valid) {
        lcd_fill(0, y, LCD_W, CH, C_BLACK);
    }
    int sig = (int)(232 * 0.84f);
    lcd_fill(4, (uint16_t)(y + 4), (uint16_t)sig, 8, tx ? C_TXDARK : C_RXBAR);
    lcd_fill((uint16_t)(4 + sig), (uint16_t)(y + 4), (uint16_t)(232 - sig), 8, C_DECWIN);
    lcd_fill(0, (uint16_t)(y + 2), 4, 12, C_BLACK);
    lcd_fill(236, (uint16_t)(y + 2), 4, 12, C_BLACK);
    lcd_fill(4, (uint16_t)(y + 2), 232, 2, C_BLACK);
    lcd_fill(4, (uint16_t)(y + 12), 232, 2, C_BLACK);
    lcd_fill((uint16_t)x, (uint16_t)(y + 2), 2, 12, C_WHITE);
    last_x = x;
    last_tx = tx;
    rc[r].valid = true;
}

/* Waterfall: `lines` screen lines of `lh` px from y0, each the max of `agg` history lines, newest on top; the
 * channels lo .. lo + nch - 1 across the screen (all of them: 0, RX_WF_CH). */
static void waterfall(uint16_t y0, int lines, int lh, int agg, int cursor, bool force, int lo, int nch)
{
    static uint32_t drawn_n[2];
    static int drawn_cursor[2] = {-2, -2}, drawn_lo[2] = {-1, -1}, drawn_nch[2];
    int id = agg > 1 ? 0 : 1;
    uint32_t n = rx_wf_count();
    uint32_t newest = n ? n - 1u : 0u;
    /* aggregated lines move every `agg` history lines */
    uint32_t top = newest / (uint32_t)agg;
    if (!force && drawn_n[id] == top + 1u && drawn_cursor[id] == cursor && drawn_lo[id] == lo && drawn_nch[id] == nch) {
        return;
    }
    static uint16_t px[LCD_W];
    uint8_t v[RX_WF_CH], mx[RX_WF_CH];
    for (int l = 0; l < lines; l++) {
        memset(mx, 0, sizeof mx);
        bool any = false;
        if (top >= (uint32_t)l) {
            uint32_t g = top - (uint32_t)l;
            for (int a = 0; a < agg; a++) {
                if (rx_wf_line(g * (uint32_t)agg + (uint32_t)a, v)) {
                    any = true;
                    for (uint32_t c = 0; c < RX_WF_CH; c++) {
                        if (v[c] > mx[c]) {
                            mx[c] = v[c];
                        }
                    }
                }
            }
        }
        for (int x = 0; x < 5; x++) {
            px[x] = C_BLACK;
        }
        for (int x = 5; x < 235; x++) {
            px[x] = any ? pal[mx[lo + (x - 5) * nch / 230]] : C_BLACK;
        }
        for (int x = 235; x < (int)LCD_W; x++) {
            px[x] = C_BLACK;
        }
        if (cursor >= lo && cursor < lo + nch) {
            px[5 + (cursor - lo) * 230 / nch] = C_WHITE;
        }
        lcd_begin(0, (uint16_t)(y0 + l * lh), LCD_W, (uint16_t)lh);
        for (int k = 0; k < lh; k++) {
            lcd_pixels(px, LCD_W);
        }
        lcd_end();
    }
    drawn_n[id] = top + 1u;
    drawn_cursor[id] = cursor;
    drawn_lo[id] = lo;
    drawn_nch[id] = nch;
}

static int hz_ch(uint16_t hz) { return hz < RX_HZ_MIN ? 0 : (int)((hz - RX_HZ_MIN) / 25u); }

static void axis(int r, int rec_ch, int tx_ch)
{
    static int last_rec = -9, last_tx = -9;
    if (rc[r].valid && rec_ch == last_rec && tx_ch == last_tx) {
        return;
    }
    uint16_t y = (uint16_t)(r * CH);
    lcd_text(0, y, "200   900    1600   2300  3000", C_GRAY, C_BLACK, 1);
    lcd_fill(0, y, LCD_W, 2, C_BLACK);
    if (rec_ch >= 0) {
        lcd_fill((uint16_t)chx(rec_ch), y, (uint16_t)(chx(rec_ch + 2) - chx(rec_ch)), 2, C_CY);
    }
    if (tx_ch >= 0) {
        lcd_fill((uint16_t)chx(tx_ch), y, (uint16_t)(chx(tx_ch + 2) - chx(tx_ch)), 2, C_RED);
    }
    last_rec = rec_ch;
    last_tx = tx_ch;
    rc[r].valid = true;
}

typedef struct {
    const char *key, *label;
} chip_t;

/* One line of key chips at row r. */
static void chip_row(int r, const chip_t *c, int n)
{
    static const chip_t *last[ROWS];
    static int last_n[ROWS];
    if (rc[r].valid && last[r] == c && last_n[r] == n) {
        return;
    }
    uint16_t y = (uint16_t)(r * CH);
    lcd_fill(0, y, LCD_W, CH, C_DARK);
    uint16_t x = 2;
    for (int i = 0; i < n; i++) {
        uint16_t w = (uint16_t)(strlen(c[i].key) * CW + 4u);
        lcd_fill(x, (uint16_t)(y + 1), w, CH - 2, C_CHIP);
        lcd_text((uint16_t)(x + 2), y, c[i].key, C_BLACK, C_CHIP, 1);
        x = (uint16_t)(x + w + 3u);
        x = lcd_text(x, y, c[i].label, C_WHITE, C_DARK, 1);
        x = (uint16_t)(x + 6u);
    }
    last[r] = c;
    last_n[r] = n;
    rc[r].valid = true;
}

/* The two key lines at the bottom (rows 18 and 19). */
#define CHIPS(a, b) chips2(a, (int)(sizeof a / sizeof a[0]), b, (int)(sizeof b / sizeof b[0]))
static void chips2(const chip_t *a, int na, const chip_t *b, int nb)
{
    chip_row(18, a, na);
    chip_row(19, b, nb);
}

static const char *parity_name(int p) { return p ? "2nd" : "1st"; }

/* TX status (row 17): what goes out next and when, so a reply that waits for its slot never looks like TX off. */
static void txbar(void)
{
    const int r = 17;
    radio_status_t rs = radio_status();
    qso_t q = qso_get();
    char b[48];
    int32_t tune_left = radio_tune_left_ms();
    /* 2 s in every 6 the TX line says how to stop: it is on every screen, the key hints are not */
    bool hint = (utc_ms() / 2000u) % 3u == 0u;
    if (apps_running() == APP_FM) {
        fm_stat_t f = fm_stat();
        if (f.tx) {
            snprintf(b, sizeof b, " TX %lu.%04lu  %lus  release PTT", (unsigned long)(f.tx_hz / 1000000u),
                     (unsigned long)(f.tx_hz / 100u % 10000u), (unsigned long)(f.tx_ms / 1000u));
            row(r, b, C_WHITE, C_RED);
        } else {
            snprintf(b, sizeof b, " PTT talks on VFO %c", 'A' + (cfg.fm.active & 1));
            row(r, b, C_GRAY, C_DGRAY);
        }
    } else if (tune_left >= 0) {
        snprintf(b, sizeof b, " TUNE %lds  any key stops", (long)((tune_left + 999) / 1000));
        row(r, b, C_WHITE, C_RED);
    } else if (rs.state == RS_TX) {
        /* the message ends 13.1 s (FT4 5.5 s) into the slot */
        int32_t left = ((rx_ft4() ? 5540 : 13140) - (int32_t)(utc_ms() % RX_SLOT_MS) + 999) / 1000;
        char cnt[8];
        snprintf(cnt, sizeof cnt, " %ds", (int)(left < 0 ? 0 : left > 99 ? 99 : left));
        /* a long message (compound calls) gives way to the countdown */
        if (hint) {
            snprintf(b, sizeof b, " PTT  stops TX ;%s left", cnt);
            row_key(r, b, C_WHITE, C_RED, 1, 3);
        } else {
            snprintf(b, sizeof b, " TX %.*s%s", COLS - 4 - (int)strlen(cnt), rs.tx_text, cnt);
            row(r, b, C_WHITE, C_RED);
        }
    } else if (rs.state == RS_CAL) {
        row(r, " Calibrating frequency", C_BLACK, C_CY);
    } else if (q.active && q.tx_enabled) {
        uint32_t w = ftxradio_tx_wait_ms(q.parity);
        char when[12];
        if (w == 0) {
            snprintf(when, sizeof when, "now");
        } else {
            snprintf(when, sizeof when, "in %lus", (unsigned long)((w + 999u) / 1000u));
        }
        if (hint) {
            snprintf(b, sizeof b, " PTT  stops TX ; TX %s", when);
        } else if (q.cq) {
            snprintf(b, sizeof b, " CQ %s, %u Hz", when, q.hz);
        } else {
            snprintf(b, sizeof b, " %s msg %u %s", q.dx, q.step, when);
        }
        if (hint) {
            row_key(r, b, C_BLACK, C_YELLOW, 1, 3);
        } else {
            row(r, b, C_BLACK, C_YELLOW);
        }
    } else if (apps_running() == APP_WSPR) {
        row(r, cfg.wspr_tx_pct ? " 0 TX %  A/B/C band  PTT stop" : " Receive only  0 TX  A/B/C", C_GRAY, C_DGRAY);
    } else if (hf_app()) {
        if (rs.err && (radio_hfrx_err() || apps_running() == APP_CW)) {
            snprintf(b, sizeof b, " %s", rs.err);
            row(r, b, C_LRED, C_DGRAY);
        } else if (apps_running() == APP_CW) {
            row(r, " 1 CQ  2 Call  3 5NN  4 73", C_GRAY, C_DGRAY);
        } else {
            row(r, " Receive only", C_GRAY, C_DGRAY);
        }
    } else if (apps_running() < 0) {
        row(r, " Nothing runs: open an app", C_GRAY, C_DGRAY);
    } else if (q.active && !q.done) {
        snprintf(b, sizeof b, " TX off (%s, msg %u)", q.cq ? "CQ" : q.dx, q.step);
        row(r, b, C_GRAY, C_DGRAY);
    } else if (rs.err) {
        snprintf(b, sizeof b, " %s", rs.err);
        row(r, b, C_LRED, C_DGRAY);
    } else {
        row(r, " TX off", C_GRAY, C_DGRAY);
    }
}

/* ---- message list ---- */
#define LIST_MAX 40
typedef struct {
    uint32_t seq;   /* message, or UINT32_MAX for a slot separator */
    int32_t slot;
} line_t;
static line_t lines[LIST_MAX];
static int nlines;
static int sel = -1;            /* selected line, -1 none (follow the newest) */
static uint32_t sel_seq = UINT32_MAX;
static rx_msg_t detail;

/* List filter (key 0): everything or CQs only. Ours and those to us always show in the CQ view too: they need an
 * answer. */
typedef enum { LF_ALL = 0, LF_CQ, LF_COUNT } list_filter_t;
static list_filter_t lfilter = LF_ALL;

static bool shown(const rx_msg_t *m)
{
    switch (lfilter) {
    case LF_CQ:
        return (m->flags & (MSG_CQ | MSG_TOME | MSG_MINE)) != 0;
    default:
        return true;
    }
}

static void build_lines(void)
{
    uint32_t n = rx_msg_count();
    uint32_t first = n > RX_MSGS ? n - RX_MSGS : 0u;
    static line_t tmp[RX_MSGS * 2];
    int k = 0;
    int32_t last_slot = INT32_MIN;
    rx_msg_t m;
    for (uint32_t s = first; s < n; s++) {
        if (!rx_msg_get(s, &m) || !shown(&m)) {
            continue;
        }
        if (m.slot != last_slot) {
            tmp[k].seq = UINT32_MAX;
            tmp[k].slot = m.slot;
            k++;
            last_slot = m.slot;
        }
        tmp[k].seq = s;
        tmp[k].slot = m.slot;
        k++;
    }
    int from = k > LIST_MAX ? k - LIST_MAX : 0;
    nlines = k - from;
    memcpy(lines, tmp + from, (size_t)nlines * sizeof lines[0]);
    sel = -1;
    if (sel_seq != UINT32_MAX) {
        for (int i = 0; i < nlines; i++) {
            if (lines[i].seq == sel_seq) {
                sel = i;
            }
        }
        if (sel < 0) {
            sel_seq = UINT32_MAX;
        }
    }
}

static uint16_t msg_color(const rx_msg_t *m)
{
    if (m->flags & MSG_MINE) {
        return C_YELLOW;
    }
    if (m->flags & MSG_TOME) {
        return C_LRED;
    }
    if (m->flags & MSG_CQ) {
        return C_LGREEN;
    }
    return C_WHITE;
}

static void draw_list(int r0, int nrows)
{
    build_lines();
    int first;
    if (sel < 0) {
        first = nlines > nrows ? nlines - nrows : 0;
    } else {
        static int view = 0;
        if (sel < view) {
            view = sel;
        }
        if (sel >= view + nrows) {
            view = sel - nrows + 1;
        }
        if (view > nlines - nrows) {
            view = nlines > nrows ? nlines - nrows : 0;
        }
        first = view;
    }
    for (int i = 0; i < nrows; i++) {
        int li = first + i;
        int r = r0 + i;
        if (li >= nlines) {
            if (li == nlines) {
                static const char *const fn[LF_COUNT] = {"", "[CQ only] "};
                rowf(r, C_GRAY, C_BLACK, "--- listening %s%s", fn[lfilter], utc_valid() ? "" : "(time not set)");
            } else {
                row(r, "", C_WHITE, C_BLACK);
            }
            continue;
        }
        if (lines[li].seq == UINT32_MAX) {
            char hms[9];
            utc_hms((uint64_t)lines[li].slot * RX_SLOT_MS, hms);
            rowf(r, C_GRAY, C_BLACK, "--- %sZ ----------------", hms);
            continue;
        }
        rx_msg_t m;
        if (!rx_msg_get(lines[li].seq, &m)) {
            row(r, "", C_WHITE, C_BLACK);
            continue;
        }
        uint16_t bg = li == sel ? C_SEL : C_BLACK;
        if (m.flags & MSG_MINE) {
            rowf(r, C_YELLOW, bg, " TX%5u %s", m.hz, m.text);
        } else {
            rowf(r, msg_color(&m), bg, "%+03d%5u %s", m.snr, m.hz, m.text);
        }
    }
}

static void list_move(int d)
{
    build_lines();
    if (nlines == 0) {
        return;
    }
    int i = sel < 0 ? nlines : sel;
    do {
        i += d;
    } while (i >= 0 && i < nlines && lines[i].seq == UINT32_MAX);
    if (i < 0 || i >= nlines) {
        if (d > 0) {
            sel = -1; /* past the newest: follow again */
            sel_seq = UINT32_MAX;
        }
        return;
    }
    sel = i;
    sel_seq = lines[i].seq;
}

/* A tuning step as shown everywhere: "10 Hz", "500 Hz", "1k", "6.25k", "12.5k", "25k". */
static void step_text(uint32_t hz, char *b, size_t n)
{
    if (hz < 1000u) {
        snprintf(b, n, "%lu Hz", (unsigned long)hz);
    } else if (hz % 1000u == 0) {
        snprintf(b, n, "%luk", (unsigned long)(hz / 1000u));
    } else if (hz % 100u == 0) {
        snprintf(b, n, "%lu.%luk", (unsigned long)(hz / 1000u), (unsigned long)(hz % 1000u / 100u));
    } else {
        snprintf(b, n, "%lu.%02luk", (unsigned long)(hz / 1000u), (unsigned long)(hz % 1000u / 10u));
    }
}

/* ---- menu ---- */
/* Two levels: the essentials, then Advanced. Items are named by menu_item_t; the lists give their order. */
typedef enum {
    MI_CALL, MI_GRID, MI_BAND, MI_QRG, MI_POWER, MI_FT8, MI_DISP, MI_ADV, MI_CLOCK, MI_ABOUT,
    MI_TXHZ, MI_CQ, MI_PICK, MI_AUTOCQ, MI_TOT, MI_AUTOSEQ, MI_CAL, MI_SIG, MI_LIGHT, MI_BATT, MI_UART,
    MI_TUNE, MI_GPS, MI_CQSLOT, MI_AGC, MI_RX, MI_DRIFT, MI_REGION, MI_CUST1, MI_CUST2, MI_CUST3, MI_CUST4,
    MI_CW, MI_CWPITCH, MI_CWFILT, MI_CWWPM, MI_CWWEIGHT, MI_CWKEYER, MI_CWSIDE,
    MI_FM, MI_FMSQL, MI_FMSHIFT, MI_FMTTX, MI_FMTRX, MI_FMWIDE, MI_FMSTEP, MI_FMMIC, MI_CWTOT, MI_FMTOT, MI_COUNT
} menu_item_t;
static const char *const menu_names[MI_COUNT] = {
    "Callsign", "Locator", "Frequency", "Custom freqs", "TX power", "FT8 / FT4", "General", "Advanced", "Clock",
    "About",
    "TX freq", "CQ type", "Pick caller", "After QSO", "Idle stop", "Auto reply", "Calibration", "Signal",
    "Backlight", "Battery", "Console log", "Tune signal", "GPS", "CQ slot", "RX gain",
    "Chip preference", "Drift fix", "Region", "Custom 1", "Custom 2", "Custom 3", "Custom 4",
    "CW", "Pitch", "Filter", "Speed", "Weight", "Paddle", "Sidetone",
    "FM", "Squelch", "Shift", "Sub-tone TX", "Sub-tone RX", "Width", "Step", "Mic gain", "TOT", "TOT"};
/* One line under the title for the selected item: what it does (30 columns). */
static const char *const menu_hints[MI_COUNT] = {
    " Your callsign (sent on air)",    " Your 4-char locator (JO90)",  " Band preset or Custom 1-4",
    " Your own dial frequencies",      " TX power, all modes",         " Frequency, CQ, replies",
    " Clock, GPS, tune, display",      " Receiver, calibration, gain", " Set the time by hand (UTC)",
    " Version, license, credits",
    " Our offset above the dial, Hz", " What your CQ call says",      " Who to answer when many call",
    " What to do when a QSO ends",     " TX off after this idle time", " Send the next message itself",
    " Hold side key 1 to calibrate",  " Signal level: dBm or S units",
    " Display backlight",              " Top line: percent or voltage",
    " Decodes on the cable console",   " Steady carrier, 30 s at most",
    " Clock (and locator) from GPS",   " Your CQ's slot; side key 2",   " Chip's AGC, or fixed per slot",
    " Which chip receives (HF)", " Si4732 drift out, in decoder",
    " Band plan: where TX is legal",   " Dial, kHz",                   " Dial, kHz; 0: not used",
    " Dial, kHz; 0: not used",         " Dial, kHz; 0: not used",
    " Speed, paddle, filter, pitch",   " Tone a station is heard at",  " Receive filter; waterfall too",
    " Keyer speed, words a minute",    " Dit length, 50 % standard",   " Off: cable console stays on",
    " Your key heard while sending",
    " Squelch, sub-tones, shift, step", " 0 open .. 9 (selected VFO)",  " Repeater offset (selected VFO)",
    " Sent with your voice: CTCSS/DCS", " Squelch opens only with it",  " Channel width (selected VFO)",
    " Knob step (selected VFO)",       " Microphone level 1-9",
    " Longest single transmission",    " Longest single transmission"};
/* More about the selected item, at the bottom of the screen when the list leaves room (30 columns). */
static const char *const rx_help[] = {
    " Si4732 (SSB): one sideband,",
    " more sensitive; its clock",
    " drifts after each of our TX.",
    " BK4829 (DSB): both sidebands,",
    " 2-3 dB more noise, steady.",
    " For 18-30 MHz; 2 m and 70 cm",
    " always receive on the BK4829.",
};
#define RX_HELP_ROWS (int)(sizeof rx_help / sizeof rx_help[0])
static void fm_item_value(int i, char *b, size_t n);
static void fm_item_change(int i, int d);
static int menu_back = -1; /* a mode's settings opened from its screen (quick_menu): BACK goes back there */
/* Menu levels: the essentials, then the groups (one level deep). */
typedef enum { ML_MAIN = 0, ML_CUSTOM, ML_FT8, ML_CW, ML_GEN, ML_ADV, ML_FM, ML_COUNT } menu_level_t;
static const uint8_t menu_main[] = {MI_CALL, MI_GRID, MI_REGION, MI_POWER, MI_FT8,
                                    MI_CW,   MI_FM,   MI_DISP,   MI_ADV,   MI_ABOUT};
static const uint8_t menu_fm[] = {MI_FMSQL, MI_FMSHIFT, MI_FMTTX, MI_FMTRX, MI_FMWIDE, MI_FMSTEP, MI_FMMIC, MI_FMTOT};
static const uint8_t menu_cw[] = {MI_CWWPM, MI_CWKEYER, MI_CWSIDE, MI_CWFILT, MI_CWPITCH, MI_CWWEIGHT, MI_CWTOT};
static const uint8_t menu_custom[] = {MI_CUST1, MI_CUST2, MI_CUST3, MI_CUST4};
static const uint8_t menu_ft8[] = {MI_BAND, MI_QRG, MI_TXHZ, MI_CQ, MI_CQSLOT, MI_PICK, MI_AUTOCQ, MI_AUTOSEQ, MI_TOT};
static const uint8_t menu_gen[] = {MI_CLOCK, MI_GPS, MI_TUNE, MI_SIG, MI_BATT, MI_LIGHT};
static const uint8_t menu_adv[] = {MI_RX, MI_DRIFT, MI_CAL, MI_AGC, MI_UART};
static const struct {
    const uint8_t *items;
    uint8_t n;
    uint8_t parent; /* the level BACK goes to */
    uint8_t opener; /* the item there that opens it */
    const char *title;
} menus[ML_COUNT] = {
    {menu_main, sizeof menu_main, ML_MAIN, MI_CALL, " Settings"},
    {menu_custom, sizeof menu_custom, ML_FT8, MI_QRG, " FT8 / FT4 > Custom freqs"},
    {menu_ft8, sizeof menu_ft8, ML_MAIN, MI_FT8, " Settings > FT8 / FT4"},
    {menu_cw, sizeof menu_cw, ML_MAIN, MI_CW, " Settings > CW"},
    {menu_gen, sizeof menu_gen, ML_MAIN, MI_DISP, " Settings > General"},
    {menu_adv, sizeof menu_adv, ML_MAIN, MI_ADV, " Settings > Advanced"},
    {menu_fm, sizeof menu_fm, ML_MAIN, MI_FM, " Settings > FM"},
};
#define MENU_ROWS 14 /* rows 3..16 */
static int menu_top;
static char qrg_buf[6]; /* a Custom frequency in kHz while it is edited */
static char txt_buf[12]; /* the callsign or locator while it is edited: cfg changes only on OK */
static int menu_lvl;      /* menu_level_t */
static int menu_pos;      /* position in the current list */
static int menu_sel;      /* the item there (menu_item_t) */
static bool menu_dirty;
/* The frequency chosen in the menu takes effect when the menu is left (leave_menu), not while scrolling: every
 * change retunes the receiver and may start a calibration (relay, a short key). A Custom frequency edited takes
 * effect at once (and is the one chosen). */
static int menu_band = -1;      /* -1: unchanged */
static int band_save = -1;      /* save the settings once the radio has taken this band */
static int shown_band(void) { return menu_band >= 0 ? menu_band : cfg.band; }
static uint32_t shown_dial(void) { return band_dial(shown_band()); }
static void toast(const char *t);
static int custom_of(int item) { return item >= MI_CUST1 && item <= MI_CUST4 ? item - MI_CUST1 : -1; }
static int edit_pos = -1; /* text edit cursor (callsign / grid / Custom kHz), -1 not editing */
/* RAM2 (PocketFox runs only with 224 KB, src/platform/mem.h): editor state, zeroed at start */
#define UI_RAM2 __attribute__((section(".ram2")))
static tedit_t menu_te UI_RAM2; /* that field's editor (textedit.h: the same keys as every text field) */
static const char call_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/";
static const char grid_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

static const uint8_t *menu_list(int *n)
{
    *n = menus[menu_lvl].n;
    return menus[menu_lvl].items;
}

static void menu_goto(int lvl, int pos)
{
    menu_lvl = lvl;
    int n;
    const uint8_t *l = menu_list(&n);
    menu_pos = pos < 0 ? 0 : pos >= n ? n - 1 : pos;
    menu_sel = l[menu_pos];
    menu_top = 0;
}

static int list_index(const uint8_t *l, int n, int item)
{
    for (int i = 0; i < n; i++) {
        if (l[i] == item) {
            return i;
        }
    }
    return 0;
}

static void menu_value(int i, char *b, size_t n)
{
    switch (i) {
    case MI_BAND:
        snprintf(b, n, "%s %lu.%03lu", band_name(shown_band()), (unsigned long)(shown_dial() / 1000000u),
                 (unsigned long)(shown_dial() / 1000u % 1000u));
        break;
    case MI_CUST1:
    case MI_CUST2:
    case MI_CUST3:
    case MI_CUST4: {
        uint32_t hz = band_dial(BAND_QRG + custom_of(i));
        if (edit_pos >= 0 && menu_sel == i) {
            snprintf(b, n, "%s kHz", qrg_buf);
        } else if (hz) {
            snprintf(b, n, "%lu kHz%s", (unsigned long)(hz / 1000u), !dial_tx_ok(hz) ? " (RX)" : "");
        } else {
            snprintf(b, n, "not used");
        }
        break;
    }
    case MI_ABOUT: {
        /* the full build version, so a dev build is never mistaken for a release; "-dirty" shortened to "*" to fit
         * the 16-character value column ("v0.9.1-def306d*") */
        static const char dirty[] = "-dirty";
        size_t l = strlen(FW_VERSION);
        bool d = l >= sizeof dirty - 1 && strcmp(FW_VERSION + l - (sizeof dirty - 1), dirty) == 0;
        snprintf(b, n, "v%.*s%s", (int)(d ? l - (sizeof dirty - 1) : l), FW_VERSION, d ? "*" : "");
        break;
    }
    case MI_CALL:
    case MI_GRID:
        snprintf(b, n, "%s", edit_pos >= 0 && menu_sel == i ? txt_buf : i == MI_CALL ? cfg.call : cfg.grid);
        break;
    case MI_POWER:
        snprintf(b, n, "%s", power_names[cfg.power]);
        break;
    case MI_TXHZ:
        if (cfg.tx_hz) {
            snprintf(b, n, "%u Hz", cfg.tx_hz);
        } else {
            snprintf(b, n, "auto (free spot)");
        }
        break;
    case MI_CQ:
        snprintf(b, n, "%s", cq_names[cfg.cq_type]);
        break;
    case MI_CQSLOT:
        snprintf(b, n, "%s", cfg.cq_slot == 1 ? "1st (even)" : cfg.cq_slot == 2 ? "2nd (odd)" : "the next one");
        break;
    case MI_PICK:
        snprintf(b, n, "%s", pick_names[cfg.cq_pick < PICK_TYPES ? cfg.cq_pick : 0]);
        break;
    case MI_AUTOCQ:
        snprintf(b, n, "%s", cfg.auto_cq ? "call CQ again" : "stop");
        break;
    case MI_TOT:
        if (cfg.tot_min) {
            snprintf(b, n, "%u min", cfg.tot_min);
        } else {
            snprintf(b, n, "off");
        }
        break;
    case MI_AUTOSEQ:
        snprintf(b, n, "%s", cfg.auto_seq ? "on" : "off");
        break;
    case MI_CAL:
        if (cfg.cal_auto == CAL_OFF || cfg.cal_auto == CAL_START) {
            snprintf(b, n, "%s", cfg.cal_auto == CAL_OFF ? "off" : "start");
        } else {
            snprintf(b, n, "%s min", cfg.cal_auto == CAL_15 ? "15" : cfg.cal_auto == CAL_30 ? "30" : "60");
        }
        break;
    case MI_AGC:
        snprintf(b, n, "%s", cfg.agc == AGC_CHIP ? "chip's AGC" : "per slot");
        break;
    case MI_RX:
        snprintf(b, n, "%s", cfg.rx == RX_BK4829 ? "BK4829 (DSB)" : "Si4732 (SSB)");
        break;
    case MI_REGION:
        snprintf(b, n, "IARU %d", settings_region() + 1);
        break;
    case MI_DRIFT:
        snprintf(b, n, "%s", cfg.drift == DRIFT_LINE ? "line" : cfg.drift == DRIFT_PIECE ? "piecewise"
                             : cfg.drift == DRIFT_OFF ? "off" : "Costas");
        break;
    case MI_CWPITCH:
        snprintf(b, n, "%d Hz", cw_pitch_hz());
        break;
    case MI_CWFILT:
        snprintf(b, n, "%s", cw_filter_names[cfg.cw_filter < CWF_TYPES ? cfg.cw_filter : 0]);
        break;
    case MI_CWWPM:
    case MI_CWWEIGHT: {
        int wpm, weight;
        bool busy;
        const char *e;
        radio_cw_get(&wpm, &weight, &busy, &e);
        snprintf(b, n, i == MI_CWWPM ? "%d WPM" : "%d %%", i == MI_CWWPM ? wpm : weight);
        break;
    }
    case MI_CWKEYER:
        snprintf(b, n, "%s", cw_keyer_names[cfg.cw_keyer % CWK_TYPES]);
        break;
    case MI_CWSIDE:
        snprintf(b, n, "%s", sidetone_names[cfg.sidetone % ST_TYPES]);
        break;
    case MI_CWTOT:
    case MI_FMTOT: {
        unsigned s = tx_tot_s[i == MI_CWTOT ? tx_tot_index(cfg.cw_tot, 1) : tx_tot_index(cfg.fm_tot, 3)];
        snprintf(b, n, s < 60u ? "%u s" : "%u min", s < 60u ? s : s / 60u);
        break;
    }
    case MI_FMSQL:
    case MI_FMSHIFT:
    case MI_FMTTX:
    case MI_FMTRX:
    case MI_FMWIDE:
    case MI_FMSTEP:
    case MI_FMMIC:
        fm_item_value(i, b, n);
        break;
    case MI_QRG:
    case MI_FT8:
    case MI_CW:
    case MI_FM:
    case MI_DISP:
    case MI_ADV:
        snprintf(b, n, ">");
        break;
    case MI_CLOCK: {
        char hms[9];
        utc_hms(utc_ms(), hms);
        snprintf(b, n, "%sZ", hms);
        break;
    }
    case MI_SIG:
        snprintf(b, n, "%s", cfg.sig_s ? "S units" : "dBm");
        break;
    case MI_GPS:
        snprintf(b, n, "%s", gps_mode_names[cfg.gps < GPS_MODES ? cfg.gps : 0]);
        break;
    case MI_LIGHT:
        snprintf(b, n, "%s", cfg.backlight ? "on" : "off");
        break;
    case MI_BATT:
        snprintf(b, n, "%s", cfg.bat_volts ? "voltage" : "percent");
        break;
    case MI_UART:
        snprintf(b, n, "%s", cfg.uart_log ? "on" : "off");
        break;
    case MI_TUNE:
        snprintf(b, n, "%s", band_tx_ok(cfg.band) ? "OK: send" : "(RX only)");
        break;
    default:
        b[0] = 0;
    }
}

/* CW pitch (50 Hz steps, 400-800) or filter (cycles); the CW receiver retunes at once. */
static void cw_change(bool pitch, int d)
{
    if (pitch) {
        int p = cw_pitch_hz() + d * 50;
        p = p < CW_PITCH_MIN ? CW_PITCH_MIN : p > CW_PITCH_MAX ? CW_PITCH_MAX : p;
        cfg.cw_pitch10 = (uint8_t)(p / 10);
    } else {
        cfg.cw_filter = (uint8_t)(((cfg.cw_filter < CWF_TYPES ? cfg.cw_filter : 0) + CWF_TYPES + d) % CWF_TYPES);
    }
    radio_cw_rx_changed();
}

static void menu_change(int i, int d)
{
    switch (i) {
    case MI_BAND:
        menu_band = band_step(shown_band(), d);
        break;
    case MI_POWER:
        cfg.power = (uint8_t)((cfg.power + PWR_LEVELS + d) % PWR_LEVELS);
        break;
    case MI_TXHZ: {
        int hz = cfg.tx_hz ? cfg.tx_hz : 0;
        hz += d * 25;
        if (hz < 200) {
            hz = d > 0 ? 200 : 0;
        }
        if (hz > 2400) {
            hz = 2400;
        }
        cfg.tx_hz = (uint16_t)hz;
        if (hz) {
            qso_set_hz((uint16_t)hz);
        }
        break;
    }
    case MI_CQ:
        cfg.cq_type = (uint8_t)((cfg.cq_type + CQ_TYPES + d) % CQ_TYPES);
        break;
    case MI_CQSLOT:
        cfg.cq_slot = (uint8_t)((cfg.cq_slot + 3 + d) % 3);
        if (cfg.cq_slot) {
            qso_set_parity(cfg.cq_slot - 1); /* a CQ being called moves now */
        }
        break;
    case MI_PICK:
        cfg.cq_pick = (uint8_t)((cfg.cq_pick + PICK_TYPES + d) % PICK_TYPES);
        break;
    case MI_AUTOCQ:
        cfg.auto_cq ^= 1u;
        break;
    case MI_TOT: {
        static const uint8_t tot[] = {0, 2, 4, 6, 10, 15, 30};
        int k = 0;
        for (int j = 0; j < (int)sizeof tot; j++) {
            if (tot[j] == cfg.tot_min) {
                k = j;
            }
        }
        k = (k + (int)sizeof tot + d) % (int)sizeof tot;
        cfg.tot_min = tot[k];
        break;
    }
    case MI_AUTOSEQ:
        cfg.auto_seq ^= 1u;
        break;
    case MI_CAL: {
        static const uint8_t cal[] = {CAL_OFF, CAL_START, CAL_15, CAL_30, CAL_60}; /* menu order */
        int k = 0;
        for (int j = 0; j < (int)sizeof cal; j++) {
            if (cal[j] == cfg.cal_auto) {
                k = j;
            }
        }
        k = (k + (int)sizeof cal + d) % (int)sizeof cal;
        cfg.cal_auto = cal[k];
        break;
    }
    case MI_AGC:
        cfg.agc = (uint8_t)((cfg.agc + AGC_TYPES + d) % AGC_TYPES);
        break;
    case MI_RX:
        cfg.rx = (uint8_t)((cfg.rx + RX_CHIPS + d) % RX_CHIPS); /* the radio task retunes within 10 ms */
        break;
    case MI_DRIFT:
        cfg.drift = (uint8_t)((cfg.drift + DRIFT_TYPES + d) % DRIFT_TYPES); /* from the next slot's decode */
        break;
    case MI_REGION:
        cfg.region = (uint8_t)((settings_region() + REGIONS + d) % REGIONS); /* the next TX checks it */
        break;
    case MI_CWPITCH:
    case MI_CWFILT:
        cw_change(i == MI_CWPITCH, d);
        break;
    case MI_CWWPM:
    case MI_CWWEIGHT: {
        int wpm, weight;
        bool busy;
        const char *e;
        radio_cw_get(&wpm, &weight, &busy, &e);
        if (i == MI_CWWPM) {
            radio_cw_speed(wpm + d, 0);
        } else {
            radio_cw_speed(0, weight + 5 * d);
        }
        break;
    }
    case MI_CWKEYER:
        cfg.cw_keyer = (uint8_t)((cfg.cw_keyer % CWK_TYPES + CWK_TYPES + d) % CWK_TYPES);
        break;
    case MI_FMSQL:
    case MI_FMSHIFT:
    case MI_FMTTX:
    case MI_FMTRX:
    case MI_FMWIDE:
    case MI_FMSTEP:
    case MI_FMMIC:
        fm_item_change(i, d);
        break;
    case MI_CWTOT:
    case MI_FMTOT: {
        uint8_t *v = i == MI_CWTOT ? &cfg.cw_tot : &cfg.fm_tot;
        int k = tx_tot_index(*v, i == MI_CWTOT ? 1 : 3);
        *v = (uint8_t)((k + TX_TOTS + d) % TX_TOTS + 1);
        break;
    }
    case MI_CWSIDE: {
        static const uint8_t st[] = {ST_OFF, ST_LOW, ST_MID, ST_HIGH}; /* menu order */
        int k = 0;
        for (int j = 0; j < (int)sizeof st; j++) {
            if (st[j] == cfg.sidetone) {
                k = j;
            }
        }
        cfg.sidetone = st[(k + (int)sizeof st + d) % (int)sizeof st];
        break;
    }
    case MI_SIG:
        cfg.sig_s ^= 1u;
        break;
    case MI_GPS:
        cfg.gps = (uint8_t)((cfg.gps % GPS_MODES + GPS_MODES + d) % GPS_MODES);
        break;
    case MI_LIGHT:
        cfg.backlight ^= 1u;
        lcd_backlight(cfg.backlight);
        break;
    case MI_BATT:
        cfg.bat_volts ^= 1u;
        break;
    case MI_UART:
        cfg.uart_log ^= 1u;
        break;
    default:
        return;
    }
    menu_dirty = true;
}

static const char digit_chars[] = "0123456789";

static char *edit_buf(int i, size_t *cap, const char **set)
{
    if (custom_of(i) >= 0) {
        *cap = 5;
        *set = digit_chars;
        return qrg_buf;
    }
    if (i == MI_CALL) {
        *cap = CALL_MAX;
        *set = call_chars;
        snprintf(txt_buf, sizeof txt_buf, "%s", cfg.call);
        return txt_buf;
    }
    *cap = 6;
    *set = grid_chars;
    snprintf(txt_buf, sizeof txt_buf, "%s", cfg.grid);
    return txt_buf;
}

/* the keys every text field shares (textedit.h); false: not one of them */
static bool tedit_key(tedit_t *t, const key_ev_t *e)
{
    if (e->key <= K_9) {
        tedit_digit(t, e->key - K_0, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));
    } else if (e->key == K_KNOB) {
        tedit_turn(t, e->value);
    } else if (e->key == K_UP || e->key == K_DOWN) {
        tedit_turn(t, e->key == K_UP ? 1 : -1);
    } else if (e->key == K_LEFT) {
        tedit_left(t);
    } else if (e->key == K_RIGHT) {
        tedit_right(t);
    } else if (e->key == K_STAR) {
        tedit_del(t);
    } else {
        return false;
    }
    return true;
}

static void edit_start(void)
{
    size_t cap;
    const char *set;
    char *s = edit_buf(menu_sel, &cap, &set);
    /* text: the cursor after it, to add or delete; a frequency (fixed digits): on its first digit, to overwrite */
    tedit_start(&menu_te, s, cap, set, custom_of(menu_sel) >= 0 ? 0 : cap);
    edit_pos = menu_te.pos;
}

static void edit_key(const key_ev_t *e)
{
    char *s = menu_te.s;
    if (tedit_key(&menu_te, e)) {
        edit_pos = menu_te.pos;
    } else if (e->key == K_BACK) {
        edit_pos = -1; /* nothing changes */
    } else if (e->key == K_MENU) {
        /* trim spaces */
        size_t w = 0;
        for (size_t r = 0; s[r]; r++) {
            if (s[r] != ' ') {
                s[w++] = s[r];
            }
        }
        s[w] = 0;
        if (menu_sel == MI_GRID && s[0] && !locator_norm(s)) {
            toast("Locator: like JO90 or JO90AB");
            return; /* still typing */
        }
        edit_pos = -1;
        menu_dirty = true;
        if (menu_sel == MI_CALL) {
            snprintf(cfg.call, sizeof cfg.call, "%s", txt_buf);
        } else if (menu_sel == MI_GRID) {
            snprintf(cfg.grid, sizeof cfg.grid, "%.6s", txt_buf);
        }
        int c = custom_of(menu_sel);
        if (c >= 0) {
            unsigned long khz = strtoul(qrg_buf, NULL, 10);
            if (khz == 0 && c > 0) {
                /* not used any more: never the one in use (or chosen) */
                if (shown_band() == BAND_QRG + c || !radio_set_custom(c, 0, false)) {
                    toast("In use: choose another first");
                }
            } else {
                if (khz < QRG_MIN_HZ / 1000u) {
                    khz = QRG_MIN_HZ / 1000u;
                }
                if (khz > QRG_MAX_HZ / 1000u) {
                    khz = QRG_MAX_HZ / 1000u;
                }
                radio_set_custom(c, (uint32_t)khz * 1000u, false);
                menu_band = BAND_QRG + c; /* the frequency just typed: the one chosen, from leaving the menu */
            }
        }
    }
}

/* ---- screens ---- */
static const chip_t ch_rx1[LF_COUNT][2] = {
    {{"0", "Filter: All"}, {"*", "Call CQ"}},
    {{"0", "Filter: CQ"}, {"*", "Call CQ"}},
};
static const chip_t ch_rx2[] = {{"OK", "Reply"}, {"OK long", "Menu"}, {"#", "Help"}};
static const chip_t ch_tx1[] = {{"PTT", "Stop TX"}, {"0", "Filter"}};
static const chip_t ch_wf1[] = {{"knob", "Move"}, {"OK", "TX freq here"}};
static const chip_t ch_back[] = {{"BACK", "Back"}, {"#", "Help"}};
static const chip_t ch_qso1[] = {{"UD", "Message"}, {"OK", "TX on"}};
static const chip_t ch_qso1_on[] = {{"UD", "Message"}, {"OK", "TX off"}};
static const chip_t ch_list2[] = {{"BACK", "List"}, {"#", "Help"}};
static const chip_t ch_det1[] = {{"OK", "Reply"}};
static const chip_t ch_menu1[] = {{"UD", "Choose"}, {"LR", "Value"}};
static const chip_t ch_menu2[] = {{"OK", "Open/change"}, {"BACK", "Back"}};
static const chip_t ch_edit1[] = {{"0-9", "Letters"}, {"UD", "Char"}, {"LR", "Move"}};
static const chip_t ch_edit2[] = {{"*", "Delete"}, {"OK", "Done"}, {"BACK", "Cancel"}};
static const chip_t ch_stat1[] = {{"OK", "Calibrate"}};
static const chip_t ch_clk1[] = {{"UD", "Choose"}, {"OK", "Set/change"}};
static const chip_t ch_clke1[] = {{"0-9", "Digits"}, {"UD", "Digit"}, {"LR", "Move"}};
static const chip_t ch_clke2[] = {{"OK", "Start clock"}, {"BACK", "Cancel"}};
static const chip_t ch_help[] = {{"BACK", "Close"}};
static const chip_t ch_log1[] = {{"UD", "Choose"}, {"OK", "Details"}, {"0", "Add"}};
static const chip_t ch_log2[] = {{"*", "Delete all"}, {"BACK", "Back"}};
static const chip_t ch_logd1[] = {{"UD", "Newer/older"}, {"*", "Delete"}};
static const chip_t ch_logx1[] = {{"OK", "Delete it"}};
static const chip_t ch_logx2[] = {{"BACK", "Keep it"}};
static const chip_t ch_logd2[] = {{"BACK", "List"}, {"#", "Help"}};
static const chip_t ch_logc1[] = {{"OK", "Delete all"}};
static const chip_t ch_logc2[] = {{"BACK", "Keep them"}};

/* A short note on row 1 of the receive screen (band changed, reply refused...). */
static char toast_text[COLS + 1];
static TickType_t toast_until;

static void toast(const char *t)
{
    snprintf(toast_text, sizeof toast_text, " %s", t);
    toast_until = xTaskGetTickCount() + pdMS_TO_TICKS(2500);
}

static bool toast_on(void) { return toast_text[0] && (int32_t)(toast_until - xTaskGetTickCount()) > 0; }

static int wf_cursor = 52; /* channel */
static screen_t wf_from = SC_RX;

static void screen_rx(void)
{
    rx_stat_t s = rx_stats();
    radio_status_t rs = radio_status();
    qso_t q = qso_get();
    char cal[16];
    if (radio_cal_here(cfg.band)) {
        snprintf(cal, sizeof cal, "Cal %+dHz", bandcal[cfg.band].hz);
    } else {
        snprintf(cal, sizeof cal, "Cal --");
    }
    if (toast_on()) {
        row(1, toast_text, C_CY, C_BLACK);
    } else if (rs.state == RS_TX || (q.active && !q.cq && q.dx[0])) {
        char r2[8] = "--";
        if (q.have_rcvd) {
            snprintf(r2, sizeof r2, "%+d", q.rpt_rcvd);
        }
        char t[48];
        snprintf(t, sizeof t, "QSO %s msg %u  %+d/%s dB", q.dx, q.step, q.rpt_sent, r2);
        if (strlen(t) > COLS) { /* long callsigns */
            snprintf(t, sizeof t, "QSO %s msg %u %+d/%s", q.dx, q.step, q.rpt_sent, r2);
        }
        row(1, t, C_YELLOW, C_BLACK);
    } else if (band_dial(cfg.band) < QRG_TX_MIN_HZ && (utc_ms() / 4000u) % 2u) {
        row(1, "RX only below 18 MHz", C_LRED, C_BLACK);
    } else if (band_custom(cfg.band) && !band_tx_ok(cfg.band) && (utc_ms() / 4000u) % 2u) {
        row(1, band_dial(cfg.band) < QRG_TESTED_HZ ? "<24 MHz untested, RX only" : "RX only: not an amateur band", C_ORANGE,
            C_BLACK);
    } else if (band_custom(cfg.band) && band_dial(cfg.band) < QRG_TESTED_HZ && (utc_ms() / 4000u) % 2u) {
        row(1, "<24 MHz untested (HW 12/10 m)", C_ORANGE, C_BLACK);
    } else {
        char sig[12], t[64];
        sig_text(sig, sizeof sig, rs.rssi);
        snprintf(t, sizeof t, "%s %s  clk %+.1fs", sig, cal, (double)s.dt_med_ms / 1000.0);
        row_seg(1, t, C_GRAY, C_BLACK, 0, (int)strlen(sig), sig_colour(rs.rssi));
    }
    progress(2);
    waterfall(3 * CH, 24, 2, 4, -1, scr_drawn != SC_RX, 0, (int)RX_WF_CH);
    int tx_ch = q.active && q.tx_enabled ? hz_ch(q.hz) : -1;
    uint16_t fr = rx_free_hz(q.active ? q.parity : (utc_slot() + 1) & 1);
    axis(6, fr ? hz_ch(fr) : -1, tx_ch);
    draw_list(7, 10);
    if (rs.state == RS_TX || (q.active && q.tx_enabled)) {
        CHIPS(ch_tx1, ch_rx2);
    } else {
        chips2(ch_rx1[lfilter], 2, ch_rx2, (int)(sizeof ch_rx2 / sizeof ch_rx2[0]));
    }
}

static void screen_wf(void)
{
    qso_t q = qso_get();
    uint16_t fr = rx_free_hz(q.active ? q.parity : (utc_slot() + 1) & 1);
    rowf(1, C_GRAY, C_BLACK, "cursor %u Hz  free: %u", RX_HZ_MIN + (unsigned)wf_cursor * 25u, fr);
    waterfall(2 * CH, (int)RX_WF_LINES, 2, 1, wf_cursor, scr_drawn != SC_WF, 0, (int)RX_WF_CH);
    for (int r = 2; r < 15; r++) {
        row_gfx(r);
    }
    int tx_ch = cfg.tx_hz ? hz_ch(cfg.tx_hz) : (q.active ? hz_ch(q.hz) : -1);
    axis(15, fr ? hz_ch(fr) : -1, tx_ch);
    char hms[9];
    utc_hms(utc_ms(), hms);
    rowf(16, C_GRAY, C_BLACK, "%sZ now, 16 s shown", hms);
    CHIPS(ch_wf1, ch_back);
}

static void screen_qso(void)
{
    qso_t q = qso_get();
    if (q.cq || !q.dx[0]) {
        rowf(1, C_YELLOW, C_DARK, " Calling %s", cq_names[cfg.cq_type]);
    } else {
        rowf(1, C_YELLOW, C_DARK, " QSO with %s  %s", q.dx, q.dx_grid);
    }
    row(2, "", C_WHITE, C_BLACK);
    for (int i = 1; i <= 6; i++) {
        char t[36];
        qso_text((uint8_t)i, t);
        bool cur = q.step == i;
        uint16_t bg = cur ? C_SEL : C_BLACK;
        bool usable = i == 6 || q.dx[0];
        rowf(2 + i, cur ? C_YELLOW : (usable ? C_WHITE : C_GRAY), bg, "%c%d %s", cur ? '>' : ' ', i,
             usable ? t : "-");
    }
    row(9, "", C_WHITE, C_BLACK);
    char rpt[24];
    if (q.have_rcvd) {
        snprintf(rpt, sizeof rpt, "sent %+d  got %+d", q.rpt_sent, q.rpt_rcvd);
    } else {
        snprintf(rpt, sizeof rpt, "sent %+d  got --", q.rpt_sent);
    }
    rowf(10, C_WHITE, C_BLACK, " report   %s", q.dx[0] ? rpt : "-");
    rowf(11, C_WHITE, C_BLACK, " TX freq  %u Hz %s", q.hz, cfg.tx_hz ? "(fixed)" : "(auto)");
    rowf(12, C_WHITE, C_BLACK, " slot     %s (%s)", parity_name(q.parity), q.parity ? "odd" : "even");
    rowf(13, C_WHITE, C_BLACK, " auto     reply %s, CQ %s", cfg.auto_seq ? "on" : "off", cfg.auto_cq ? "again" : "once");
    if (q.from_cq && q.callers > 1) {
        rowf(14, C_WHITE, C_BLACK, " pick     %s, %u called", pick_names[cfg.cq_pick < PICK_TYPES ? cfg.cq_pick : 0],
             q.callers);
    } else {
        rowf(14, C_WHITE, C_BLACK, " pick     %s", pick_names[cfg.cq_pick < PICK_TYPES ? cfg.cq_pick : 0]);
    }
    int32_t tl = qso_tot_left_s();
    if (q.tot_hit) {
        row(15, " timeout  TX stopped", C_ORANGE, C_BLACK);
    } else if (tl >= 0) {
        rowf(15, C_WHITE, C_BLACK, " timeout  %ld:%02ld  sent x%u", (long)(tl / 60), (long)(tl % 60), q.repeats);
    } else {
        rowf(15, C_WHITE, C_BLACK, " timeout  %s  sent x%u", cfg.tot_min ? "idle" : "off", q.repeats);
    }
    if (q.last_dx[0]) {
        rowf(16, C_LGREEN, C_BLACK, " last QSO %s%s", q.last_dx, q.done && !q.cq ? " (73)" : "");
    } else {
        row(16, "", C_LGREEN, C_BLACK);
    }
    if (q.tx_enabled) {
        CHIPS(ch_qso1_on, ch_list2);
    } else {
        CHIPS(ch_qso1, ch_list2);
    }
}

static void screen_detail(void)
{
    const rx_msg_t *m = &detail;
    row(1, " Message", C_YELLOW, C_DARK);
    row(2, "", C_WHITE, C_BLACK);
    rowf(3, msg_color(m), C_BLACK, " %s", m->text);
    char w[4][14];
    int n = 0;
    {
        const char *t = m->text;
        while (*t && n < 4) {
            while (*t == ' ') {
                t++;
            }
            int k = 0;
            while (*t && *t != ' ') {
                if (k < 13) {
                    w[n][k++] = *t;
                }
                t++;
            }
            w[n][k] = 0;
            if (k) {
                n++;
            }
        }
    }
    const char *call = "", *grid = "";
    if (m->flags & MSG_CQ) {
        int ci = (n >= 3 && strlen(w[1]) <= 4 && !strpbrk(w[1], "0123456789")) ? 2 : 1;
        call = ci < n ? w[ci] : "";
        grid = ci + 1 < n ? w[ci + 1] : "";
    } else if (n >= 2) {
        call = w[1];
        grid = n >= 3 ? w[2] : "";
    }
    row(4, (m->flags & MSG_TOME) ? " to me" : "", C_LRED, C_BLACK);
    char hms[9];
    utc_hms((uint64_t)m->slot * RX_SLOT_MS, hms);
    rowf(6, C_WHITE, C_BLACK, " time     %sZ", hms);
    rowf(7, C_WHITE, C_BLACK, " SNR      %+d dB", m->snr);
    rowf(8, C_WHITE, C_BLACK, " time off %+.1f s", (double)m->dt10 / 10.0);
    rowf(9, C_WHITE, C_BLACK, " audio    %u Hz", m->hz);
    uint32_t rf = band_dial(cfg.band) + m->hz;
    rowf(10, C_WHITE, C_BLACK, " freq     %lu.%06lu", (unsigned long)(rf / 1000000u), (unsigned long)(rf % 1000000u));
    rowf(11, C_WHITE, C_BLACK, " call     %s", call);
    int km, az;
    if (strlen(grid) == 4 && grid_dist(cfg.grid, grid, &km, &az)) {
        rowf(12, C_WHITE, C_BLACK, " locator  %s", grid);
        rowf(13, C_WHITE, C_BLACK, " distance %d km, %d deg", km, az);
    } else {
        row(12, " locator  -", C_WHITE, C_BLACK);
        row(13, "", C_WHITE, C_BLACK);
    }
    rowf(14, C_WHITE, C_BLACK, " sync     %u", m->score);
    for (int r = 15; r < 17; r++) {
        row(r, "", C_WHITE, C_BLACK);
    }
    row(2, "", C_WHITE, C_BLACK);
    row(5, "", C_WHITE, C_BLACK);
    CHIPS(ch_det1, ch_list2);
}

static void screen_menu(void)
{
    row(1, menus[menu_lvl].title, C_YELLOW, C_DARK);
    int c = custom_of(menu_sel);
    uint32_t chz = c >= 0 ? (edit_pos >= 0 ? (uint32_t)strtoul(qrg_buf, NULL, 10) * 1000u : band_dial(BAND_QRG + c)) : 0;
    if ((menu_sel == MI_BAND && shown_dial() < QRG_TX_MIN_HZ) || (chz && chz < QRG_TX_MIN_HZ)) {
        row(2, " RX only below 18 MHz", C_LRED, C_BLACK);
    } else if (chz && edit_pos < 0 && chz < QRG_TESTED_HZ) {
        row(2, " Below 24 MHz: untested", C_ORANGE, C_BLACK);
    } else if (chz && edit_pos < 0 && !dial_tx_ok(chz)) {
        row(2, " RX only: TX in ham bands only", C_ORANGE, C_BLACK);
    } else if (c >= 0 && edit_pos >= 0) {
        row(2, c ? " 1.8-30 MHz; 0: not used" : " 1.8-30 MHz, TX 18-30 MHz", C_GRAY, C_BLACK);
    } else {
        row(2, menu_hints[menu_sel], C_GRAY, C_BLACK);
    }
    int n;
    const uint8_t *l = menu_list(&n);
    if (menu_pos < menu_top) {
        menu_top = menu_pos;
    }
    if (menu_pos >= menu_top + MENU_ROWS) {
        menu_top = menu_pos - MENU_ROWS + 1;
    }
    for (int r = 0; r < MENU_ROWS; r++) {
        int k = menu_top + r;
        if (k >= n) {
            int h = r - (MENU_ROWS - RX_HELP_ROWS); /* the receiver's longer description, bottom rows */
            bool help = menu_sel == MI_RX && h >= 0 && n - menu_top < MENU_ROWS - RX_HELP_ROWS;
            row(3 + r, help ? rx_help[h] : "", C_GRAY, C_BLACK);
            continue;
        }
        int i = l[k];
        char v[24];
        menu_value(i, v, sizeof v);
        bool s = k == menu_pos;
        uint16_t bg = s ? C_SEL : C_BLACK;
        if (s && edit_pos >= 0) {
            char t[40];
            snprintf(t, sizeof t, " %-12s %s", menu_names[i], v);
            row(3 + r, t, C_YELLOW, bg);
            /* cursor: the edited character underlined by a bar */
            lcd_fill((uint16_t)((14 + edit_pos) * CW), (uint16_t)((3 + r) * CH + 14), CW, 2, C_YELLOW);
            rc[3 + r].valid = false;
        } else {
            rowf(3 + r, s ? C_CY : C_WHITE, bg, " %-12s %s", menu_names[i], v);
        }
    }
    if (edit_pos >= 0) {
        CHIPS(ch_edit1, ch_edit2);
    } else {
        CHIPS(ch_menu1, ch_menu2);
    }
}

/* ---- clock ---- */
/* Set by hand: date and time digits "YYYYMMDDhhmmss", shown "YYYY-MM-DD hh:mm:ss". The clock starts from them when
 * OK is pressed, so the seconds can be set a little ahead and OK pressed on the second. */
static int clk_sel;           /* 0 set the time, 1 follow signals */
static int clk_edit = -1;     /* digit being edited, -1 not editing */
static char clk_buf[15];
static char clk_date0[9];     /* the date digits it started with: changed means the date was set */
static tedit_t clk_te UI_RAM2; /* typed like every text field (textedit.h), a fixed layout */
static bool clk_date_edited;
static TickType_t clk_err_until;

static int clk_col(int d) { return 2 + d + (d >= 4) + (d >= 6) + (d >= 8) + (d >= 10) + (d >= 12); }

/* days since 1970-01-01 of a civil date (Gregorian) */
static int32_t days_civil(int y, int m, int d)
{
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int32_t z, int *y, int *m, int *d)
{
    z += 719468;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static void clk_begin(void)
{
    uint64_t now = utc_ms();
    int y, m, d;
    if (utc_date_known()) {
        civil_from_days((int32_t)(now / 86400000u), &y, &m, &d);
    } else {
        /* no date yet: the build date as a start (only the time counts unless the date is changed) */
        static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
        const char *bd = __DATE__; /* "Mmm dd yyyy" */
        m = 1;
        for (int i = 0; i < 12; i++) {
            if (!strncmp(bd, mon + 3 * i, 3)) {
                m = i + 1;
            }
        }
        d = atoi(bd + 4);
        y = atoi(bd + 7);
    }
    uint32_t s = (uint32_t)((now / 1000u) % 86400u);
    char t[24];
    snprintf(t, sizeof t, "%04d%02d%02d%02lu%02lu%02lu", y, m, d, (unsigned long)(s / 3600u),
             (unsigned long)(s / 60u % 60u), (unsigned long)(s % 60u));
    memcpy(clk_buf, t, 14);
    clk_buf[14] = 0;
    clk_date_edited = false;
    memcpy(clk_date0, clk_buf, 8);
    clk_date0[8] = 0;
    tedit_start(&clk_te, clk_buf, 14, digit_chars, 8); /* on the hours */
    clk_te.fixed = true;
    clk_edit = clk_te.pos;
}

static int clk_num(int at, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        v = v * 10 + (clk_buf[at + i] - '0');
    }
    return v;
}

/* Start the clock from the digits: false if they are not a valid date and time. */
static bool clk_apply(void)
{
    int y = clk_num(0, 4), mo = clk_num(4, 2), d = clk_num(6, 2);
    int h = clk_num(8, 2), mi = clk_num(10, 2), se = clk_num(12, 2);
    static const uint8_t mdays[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    /* from 2021: the clock counts a date as known only after 2020-09-13 (utc_set) */
    if (h > 23 || mi > 59 || se > 59 || y < 2021 || mo < 1 || mo > 12 || d < 1 || d > mdays[mo - 1] ||
        (mo == 2 && d == 29 && !leap)) {
        return false;
    }
    uint64_t ms = ((uint64_t)h * 3600u + (uint64_t)mi * 60u + (uint64_t)se) * 1000u;
    if (utc_date_known() || clk_date_edited) {
        ms += (uint64_t)days_civil(y, mo, d) * 86400000u;
    }
    utc_set_manual(ms);
    return true;
}

static void clk_key(const key_ev_t *e, int d)
{
    if (clk_edit < 0) {
        if (d) {
            clk_sel = clk_sel ? 0 : 1;
        } else if (e->key == K_MENU || ((e->key == K_LEFT || e->key == K_RIGHT) && clk_sel == 1)) {
            if (clk_sel == 0) {
                clk_begin();
            } else {
                cfg.time_auto ^= 1u;
                menu_dirty = true;
            }
        } else if (e->key == K_BACK || e->key == K_LEFT) {
            scr = SC_MENU;
        }
        return;
    }
    (void)d;
    if (tedit_key(&clk_te, e)) {
        clk_edit = clk_te.pos < 14 ? clk_te.pos : 13;
        clk_date_edited = memcmp(clk_buf, clk_date0, 8) != 0;
    } else if (e->key == K_MENU) {
        if (clk_apply()) {
            clk_edit = -1;
        } else {
            clk_err_until = xTaskGetTickCount() + pdMS_TO_TICKS(2500);
        }
    } else if (e->key == K_BACK) {
        clk_edit = -1;
    }
}

static void screen_clock(void)
{
    row(1, " Clock (UTC)", C_YELLOW, C_DARK);
    row(2, "", C_WHITE, C_BLACK);
    /* the time, big */
    static char last[12];
    char t[12];
    utc_hms(utc_ms(), t);
    strcat(t, "Z");
    if (!rc[3].valid || strcmp(t, last) != 0) {
        lcd_text((uint16_t)((LCD_W - 9u * CW * 2u) / 2u), 3 * CH, t, utc_valid() ? C_LGREEN : C_YELLOW, C_BLACK, 2);
        strcpy(last, t);
        rc[3].valid = true;
        rc[4].valid = true;
    }
    row(5, "", C_WHITE, C_BLACK);
    if (utc_date_known()) {
        int y, m, d;
        civil_from_days((int32_t)(utc_ms() / 86400000u), &y, &m, &d);
        rowf(6, C_WHITE, C_BLACK, " Date     %04d-%02d-%02d", y, m, d);
    } else {
        row(6, " Date     not set", C_GRAY, C_BLACK);
    }
    rowf(7, C_WHITE, C_BLACK, " Set by   %s", utc_source_name());
    rx_stat_t st = rx_stats();
    rowf(8, C_WHITE, C_BLACK, " Signals  %+.1f s off", (double)st.dt_med_ms / 1000.0);
    gps_status_t gs = gps_status();
    if (!gs.on) {
        row(9, " GPS      off (menu GPS)", C_GRAY, C_BLACK);
    } else if (gs.fix) {
        rowf(9, C_LGREEN, C_BLACK, " GPS      %u sats, %s", gs.sats, gs.grid);
    } else {
        row(9, gs.heard ? " GPS      searching..." : " GPS      no data", C_YELLOW, C_BLACK);
    }
    rowf(10, clk_sel == 0 && clk_edit < 0 ? C_CY : C_WHITE, clk_sel == 0 && clk_edit < 0 ? C_SEL : C_BLACK,
         " Set the time    OK");
    rowf(11, clk_sel == 1 ? C_CY : C_WHITE, clk_sel == 1 && clk_edit < 0 ? C_SEL : C_BLACK, " Follow signals  %s",
         cfg.time_auto ? "on" : "off");
    row(12, "", C_WHITE, C_BLACK);
    if (clk_edit >= 0) {
        char b[COLS + 1];
        snprintf(b, sizeof b, "  %.4s-%.2s-%.2s %.2s:%.2s:%.2s", clk_buf, clk_buf + 4, clk_buf + 6, clk_buf + 8,
                 clk_buf + 10, clk_buf + 12);
        row(13, b, C_YELLOW, C_SEL);
        lcd_fill((uint16_t)(clk_col(clk_edit) * CW), (uint16_t)(13 * CH + 14), CW, 2, C_YELLOW);
        rc[13].valid = false;
        if ((int32_t)(clk_err_until - xTaskGetTickCount()) > 0) {
            row(14, " Not a valid date or time", C_LRED, C_BLACK);
        } else {
            row(14, " Clock starts when you", C_ORANGE, C_BLACK);
        }
        row(15, " press OK.", C_ORANGE, C_BLACK);
    } else {
        row(13, "", C_WHITE, C_BLACK);
        row(14, cfg.time_auto ? " Signals keep it in step." : " Signals do not change it.", C_GRAY, C_BLACK);
        row(15, "", C_WHITE, C_BLACK);
    }
    row(16, "", C_WHITE, C_BLACK);
    if (clk_edit >= 0) {
        CHIPS(ch_clke1, ch_clke2);
    } else {
        CHIPS(ch_clk1, ch_back);
    }
}

static void go(screen_t s);
static void quick_menu(int pos);

/* ---- QSO log (menu, QSO log): the list newest first, one QSO in full, deleting the whole log ----
 * Read from flash for every redraw (qlog_get scans the ring), so it redraws only when something changed. */
static int log_n, log_sel, log_top; /* QSOs held; the selected and the top row, 0 = the newest */
static bool log_confirm, log_dirty, log_del_one;
static bool log_add; /* the form for a QSO by hand is open (log_add_open) */
static void screen_log_add(void);
#define LOG_ROWS 14 /* list rows 3..16 */

static screen_t log_from = SC_MENU; /* where BACK goes from the list */

static void log_open(screen_t from)
{
    log_from = from;
    log_n = (int)qlog_count();
    log_sel = log_top = 0;
    log_confirm = log_del_one = log_add = false;
    log_dirty = true;
    go(SC_LOG);
}

/* i = 0 the newest */
static bool log_rec(int i, qlog_rec_t *r) { return i >= 0 && i < log_n && qlog_get((uint32_t)(log_n - 1 - i), r); }

static const char *band_of(uint32_t hz)
{
    const char *n = bandplan_name(hz);
    return n ? n : "-";
}

static void log_date(uint32_t t, char d[11], char hm[9])
{
    int y, m, dd;
    civil_from_days((int32_t)(t / 86400u), &y, &m, &dd);
    snprintf(d, 11, "%04d-%02d-%02d", y, m, dd);
    utc_hms((uint64_t)t * 1000u, hm);
}

static void screen_log(void)
{
    if (!log_dirty && scr_drawn == SC_LOG) {
        return;
    }
    log_dirty = false;
    if (log_add) {
        screen_log_add();
        return;
    }
    rowf(1, C_YELLOW, C_DARK, " QSO log  %d QSO%s", log_n, log_n == 1 ? "" : "s");
    if (log_confirm) {
        row(2, "", C_WHITE, C_BLACK);
        rowf(3, C_LRED, C_BLACK, " Delete all %d QSOs?", log_n);
        row(4, " They cannot be brought back.", C_WHITE, C_BLACK);
        row(5, " Download them first with the", C_GRAY, C_BLACK);
        row(6, " Workbench (ADIF) if you need", C_GRAY, C_BLACK);
        row(7, " them.", C_GRAY, C_BLACK);
        for (int r = 8; r < 17; r++) {
            row(r, "", C_WHITE, C_BLACK);
        }
        CHIPS(ch_logc1, ch_logc2);
        return;
    }
    row(2, " Date  UTC   Call       Band", C_GRAY, C_BLACK);
    for (int k = 0; k < LOG_ROWS; k++) {
        int i = log_top + k;
        qlog_rec_t q;
        char t[COLS + 1] = "";
        if (log_rec(i, &q)) {
            char d[11], hm[9];
            if (q.flags & QLOG_F_TIME) {
                log_date(q.t_on, d, hm);
                hm[5] = 0;
            } else {
                snprintf(d, sizeof d, "#%lu", (unsigned long)q.seq % 100000u);
                hm[0] = 0;
            }
            q.call[sizeof q.call - 1] = 0;
            snprintf(t, sizeof t, " %-5.5s %-5s %-10.10s %s", (q.flags & QLOG_F_TIME) ? d + 5 : d, hm, q.call,
                     band_of(q.dial));
        } else if (i == 0) {
            snprintf(t, sizeof t, " No QSOs yet. 0: add one.");
        }
        uint16_t bg = (i == log_sel && log_n) ? C_SEL : C_BLACK;
        row(3 + k, t, i == log_sel && log_n ? C_CY : C_WHITE, bg);
    }
    CHIPS(ch_log1, ch_log2);
}

static void screen_logd(void)
{
    if (!log_dirty && scr_drawn == SC_LOGD) {
        return;
    }
    log_dirty = false;
    qlog_rec_t q;
    if (!log_rec(log_sel, &q)) {
        go(SC_LOG);
        return;
    }
    q.call[sizeof q.call - 1] = q.grid[sizeof q.grid - 1] = q.my_call[sizeof q.my_call - 1] = 0;
    char grid[9] = "";
    memcpy(grid, q.grid, sizeof q.grid - 1);
    rowf(1, C_YELLOW, C_DARK, " QSO %d of %d  (no. %lu)", log_sel + 1, log_n, (unsigned long)q.seq);
    if (log_del_one) {
        rowf(3, C_LRED, C_BLACK, " Delete QSO with %s?", q.call);
        row(4, " It cannot be brought back.", C_WHITE, C_BLACK);
        for (int r = 5; r < 17; r++) {
            row(r, "", C_WHITE, C_BLACK);
        }
        row(2, "", C_WHITE, C_BLACK);
        CHIPS(ch_logx1, ch_logx2);
        return;
    }
    rowf(3, C_CY, C_BLACK, " %s", q.call);
    int km, az;
    if (grid[0] && cfg.grid[0] && grid_dist(cfg.grid, grid, &km, &az)) {
        rowf(4, C_WHITE, C_BLACK, " Locator  %s %d km %d deg", grid, km, az);
    } else {
        rowf(4, C_WHITE, C_BLACK, " Locator  %s", grid[0] ? grid : "-");
    }
    if (q.flags & QLOG_F_TIME) {
        char d[11], hm[9], d2[11], hm2[9];
        log_date(q.t_on, d, hm);
        log_date(q.t_off, d2, hm2);
        rowf(5, C_WHITE, C_BLACK, " Date     %s", d);
        rowf(6, C_WHITE, C_BLACK, " Time     %sZ-%.5sZ", hm, hm2);
    } else {
        row(5, " Date     unknown", C_GRAY, C_BLACK);
        row(6, " Time     (clock was not set)", C_GRAY, C_BLACK);
    }
    rowf(7, C_WHITE, C_BLACK, " Band     %s  %lu.%03lu MHz", band_of(q.dial), (unsigned long)(q.dial / 1000000u),
         (unsigned long)(q.dial / 1000u % 1000u));
    if (qlog_digital(q.mode) && !(q.flags & QLOG_F_HAND)) {
        rowf(8, C_WHITE, C_BLACK, " TX freq  %u Hz", q.tx_hz);
    } else {
        row(8, q.flags & QLOG_F_HAND ? " Entered by hand" : "", C_GRAY, C_BLACK);
    }
    char rs[8], rr[8];
    const char *unit = qlog_digital(q.mode) ? " dB" : "";
    qlog_report(&q, false, rs);
    qlog_report(&q, true, rr);
    rowf(9, C_WHITE, C_BLACK, " Sent     %s%s", rs[0] ? rs : "-", rs[0] ? unit : "");
    rowf(10, C_WHITE, C_BLACK, " Received %s%s", rr[0] ? rr : "-", rr[0] ? unit : "");
    rowf(11, C_WHITE, C_BLACK, " Mode     %s", qlog_mode_name(q.mode));
    rowf(12, C_GRAY, C_BLACK, " Me       %s %.4s", q.my_call, q.my_grid);
    for (int r = 13; r < 17; r++) {
        row(r, "", C_WHITE, C_BLACK);
    }
    row(2, "", C_WHITE, C_BLACK);
    CHIPS(ch_logd1, ch_logd2);
}

/* A QSO entered by hand (0 on the list): a form of fields, each typed like every text field (textedit.h). */
enum { LA_CALL, LA_MODE, LA_FREQ, LA_SENT, LA_RCVD, LA_GRID, LA_TIME, LA_SAVE, LA_N };
static int la_sel;            /* its selected row */
static bool la_editing;       /* the selected field is being typed */
static tedit_t la_te UI_RAM2;
static uint8_t la_mode;
static char la_call[12] UI_RAM2, la_freq[8] UI_RAM2, la_sent[5] UI_RAM2, la_rcvd[5] UI_RAM2, la_grid[7] UI_RAM2,
    la_time[13] UI_RAM2; /* kHz; "YYYYMMDDhhmm" */
static const char report_chars[] = "-+0123456789";
static const char *const la_names[LA_N] = {"Call", "Mode", "Freq kHz", "Sent", "Received", "Locator", "UTC", ""};

/* the app on screen last gives the mode and frequency to start from */
static void log_add_open(void)
{
    uint32_t hz = band_dial(cfg.band);
    la_mode = rx_ft4() ? QLOG_FT4 : QLOG_FT8;
    int a = apps_running();
    if (a == APP_FM) {
        la_mode = QLOG_FM;
        hz = cfg.fm.vfo[cfg.fm.active & 1].hz;
    } else if (a == APP_CW || a == APP_HFRX) {
        la_mode = a == APP_CW ? QLOG_CW : QLOG_SSB;
        hz = radio_hfrx_get().hz;
    }
    snprintf(la_freq, sizeof la_freq, "%lu", (unsigned long)(hz / 1000u));
    snprintf(la_sent, sizeof la_sent, "%s", qlog_default_report(la_mode));
    snprintf(la_rcvd, sizeof la_rcvd, "%s", qlog_default_report(la_mode));
    la_call[0] = la_grid[0] = la_time[0] = 0;
    if (utc_date_known()) {
        uint32_t t = (uint32_t)(utc_ms() / 1000u);
        char d[11], hm[9];
        log_date(t, d, hm);
        snprintf(la_time, sizeof la_time, "%.4s%.2s%.2s%.2s%.2s", d, d + 5, d + 8, hm, hm + 3);
    }
    la_sel = LA_CALL;
    la_editing = false;
    log_add = true;
}

static char *la_field(int f, size_t *cap, const char **set)
{
    switch (f) {
    case LA_CALL:
        *cap = sizeof la_call - 1u, *set = call_chars;
        return la_call;
    case LA_FREQ:
        *cap = sizeof la_freq - 1u, *set = digit_chars;
        return la_freq;
    case LA_SENT:
    case LA_RCVD:
        *cap = 3, *set = report_chars;
        return f == LA_SENT ? la_sent : la_rcvd;
    case LA_GRID:
        *cap = sizeof la_grid - 1u, *set = grid_chars;
        return la_grid;
    case LA_TIME:
        *cap = sizeof la_time - 1u, *set = digit_chars;
        return la_time;
    default:
        *cap = 0, *set = "";
        return NULL;
    }
}

/* the form into a record and the log; false (and a toast) if something is not right */
static bool log_add_save(void)
{
    qlog_rec_t r;
    uint32_t t = 0;
    if (la_time[0]) {
        int y, mo, d, h, mi;
        static const uint8_t mdays[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (strlen(la_time) != 12 || sscanf(la_time, "%4d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi) != 5 || y < 2000 ||
            mo < 1 || mo > 12 || d < 1 || d > mdays[mo - 1] || h > 23 || mi > 59) {
            toast("UTC: YYYY MM DD hh mm");
            la_sel = LA_TIME;
            return false;
        }
        t = (uint32_t)days_civil(y, mo, d) * 86400u + (uint32_t)(h * 3600 + mi * 60);
    }
    unsigned long khz = strtoul(la_freq, NULL, 10);
    if (!la_call[0]) {
        toast("Type the call");
        la_sel = LA_CALL;
        return false;
    }
    if (!cfg.call[0]) {
        toast("Set your callsign first");
        return false;
    }
    if (khz < 100u) {
        toast("Frequency in kHz");
        la_sel = LA_FREQ;
        return false;
    }
    qlog_hand(&r, la_mode, (uint32_t)khz * 1000u, t, cfg.call, cfg.grid);
    if (!qlog_set_report(&r, false, la_sent) || !qlog_set_report(&r, true, la_rcvd)) {
        toast(qlog_digital(la_mode) ? "Report: dB, -50 to +49" : "Report: RST (599) or RS");
        la_sel = qlog_set_report(&r, false, la_sent) ? LA_RCVD : LA_SENT;
        return false;
    }
    snprintf(r.call, sizeof r.call, "%s", la_call);
    snprintf(r.grid, sizeof r.grid, "%s", la_grid);
    if (!qlog_add(&r)) {
        toast("Log write failed");
        return false;
    }
    toast("QSO added");
    return true;
}

static void log_add_key(const key_ev_t *e, int d)
{
    if (la_editing) {
        if (tedit_key(&la_te, e)) {
            return;
        }
        if (e->key == K_MENU || e->key == K_BACK) {
            size_t w = 0; /* no spaces */
            for (size_t r = 0; la_te.s[r]; r++) {
                if (la_te.s[r] != ' ') {
                    la_te.s[w++] = la_te.s[r];
                }
            }
            la_te.s[w] = 0;
            la_editing = false;
        }
        return;
    }
    if (d) {
        la_sel = (la_sel + LA_N + d) % LA_N;
    } else if (la_sel == LA_MODE && (e->key == K_LEFT || e->key == K_RIGHT || e->key == K_MENU)) {
        const char *old = qlog_default_report(la_mode);
        la_mode = (uint8_t)((la_mode + (e->key == K_LEFT ? QLOG_MODES - 1 : 1)) % QLOG_MODES);
        /* reports still as the mode began them follow the new mode */
        if (!strcmp(la_sent, old)) {
            snprintf(la_sent, sizeof la_sent, "%s", qlog_default_report(la_mode));
        }
        if (!strcmp(la_rcvd, old)) {
            snprintf(la_rcvd, sizeof la_rcvd, "%s", qlog_default_report(la_mode));
        }
    } else if (e->key == K_MENU && la_sel == LA_SAVE) {
        if (log_add_save()) {
            log_add = false;
            log_n = (int)qlog_count();
            log_sel = log_top = 0;
        }
    } else if (e->key == K_MENU) {
        size_t cap;
        const char *set;
        char *f = la_field(la_sel, &cap, &set);
        tedit_start(&la_te, f, cap, set, cap);
        la_te.fixed = la_sel == LA_TIME && strlen(f) == cap;
        if (la_te.fixed) {
            la_te.pos = 8; /* the time: hours */
        }
        la_editing = true;
    } else if (e->key == K_BACK) {
        log_add = false;
    }
}

static const chip_t ch_la1[] = {{"UD", "Choose"}, {"OK", "Edit/Save"}};
static const chip_t ch_la2[] = {{"LR", "Mode"}, {"BACK", "Cancel"}};

static void screen_log_add(void)
{
    rowf(1, C_YELLOW, C_DARK, " Add a QSO");
    row(2, qlog_digital(la_mode) ? " Reports in dB, e.g. -12" : " Reports RST, e.g. 599 or 59", C_GRAY, C_BLACK);
    for (int f = 0; f < LA_N; f++) {
        char v[24] = "";
        size_t cap;
        const char *set;
        const char *b = la_field(f, &cap, &set);
        if (f == LA_MODE) {
            snprintf(v, sizeof v, "< %s >", qlog_mode_name(la_mode));
        } else if (f == LA_TIME && !(la_editing && la_sel == f)) {
            if (strlen(la_time) == 12) {
                snprintf(v, sizeof v, "%.4s-%.2s-%.2s %.2s:%.2s", la_time, la_time + 4, la_time + 6, la_time + 8,
                         la_time + 10);
            } else {
                snprintf(v, sizeof v, "%s", la_time[0] ? la_time : "unknown");
            }
        } else if (b) {
            snprintf(v, sizeof v, "%s", b);
        }
        bool s = f == la_sel;
        int r = 3 + f + (f == LA_SAVE);
        if (f == LA_SAVE) {
            /* our side, as it goes into the record: read only (Settings: Callsign, Locator) */
            rowf(r - 1, C_GRAY, C_BLACK, " %-10s %s %.4s", "My call", cfg.call[0] ? cfg.call : "-", cfg.grid);
            row(r, "      Save the QSO", s ? C_CY : C_LGREEN, s ? C_SEL : C_BLACK);
        } else if (s && la_editing) {
            rowf(r, C_YELLOW, C_SEL, " %-10s %s", la_names[f], v);
            lcd_fill((uint16_t)((12 + la_te.pos) * CW), (uint16_t)(r * CH + 14), CW, 2, C_YELLOW);
            rc[r].valid = false;
        } else {
            rowf(r, s ? C_CY : C_WHITE, s ? C_SEL : C_BLACK, " %-10s %s", la_names[f], v);
        }
    }
    for (int r = 3 + LA_N + 1; r < 17; r++) {
        row(r, "", C_WHITE, C_BLACK);
    }
    if (la_editing) {
        CHIPS(ch_edit1, ch_edit2);
    } else {
        CHIPS(ch_la1, ch_la2);
    }
}

static void log_key(const key_ev_t *e, int d)
{
    log_dirty = true;
    if (scr == SC_LOG && log_add) {
        log_add_key(e, d);
        return;
    }
    if (scr == SC_LOGD && log_del_one) {
        if (e->key == K_MENU) {
            qlog_rec_t q;
            bool ok = log_rec(log_sel, &q) && qlog_delete(q.seq);
            log_del_one = false;
            log_n = (int)qlog_count();
            if (log_sel >= log_n) {
                log_sel = log_n - 1;
            }
            if (log_top > log_sel) {
                log_top = log_sel < 0 ? 0 : log_sel;
            }
            if (log_sel < 0) {
                log_sel = 0;
            }
            toast(ok ? "QSO deleted" : "Delete failed");
            go(SC_LOG);
        } else if (e->key == K_BACK) {
            log_del_one = false;
        }
        return;
    }
    if (scr == SC_LOGD) {
        if (e->key == K_STAR) {
            log_del_one = true;
        } else if (d) {
            log_sel += d > 0 ? 1 : -1; /* down: older */
            log_sel = log_sel < 0 ? 0 : log_sel >= log_n ? log_n - 1 : log_sel;
        } else if (e->key == K_BACK || e->key == K_LEFT) {
            go(SC_LOG);
        }
        return;
    }
    if (log_confirm) {
        if (e->key == K_MENU) {
            bool ok = qlog_clear();
            log_confirm = false;
            log_n = (int)qlog_count();
            log_sel = log_top = 0;
            toast(ok ? "QSO log deleted" : "Delete failed");
        } else if (e->key == K_BACK) {
            log_confirm = false;
        }
        return;
    }
    if (d && log_n) {
        log_sel += d;
        log_sel = log_sel < 0 ? 0 : log_sel >= log_n ? log_n - 1 : log_sel;
        if (log_sel < log_top) {
            log_top = log_sel;
        } else if (log_sel >= log_top + LOG_ROWS) {
            log_top = log_sel - LOG_ROWS + 1;
        }
    } else if ((e->key == K_MENU || e->key == K_RIGHT) && log_n) {
        log_del_one = false;
        go(SC_LOGD);
    } else if (e->key == K_STAR && log_n) {
        log_confirm = true;
    } else if (e->key == K_0) {
        log_add_open();
    } else if (e->key == K_BACK || e->key == K_LEFT) {
        go(log_from);
    }
}

static void screen_status(void)
{
    row(1, " Status", C_YELLOW, C_DARK);
    row(2, " Frequency calibration", C_WHITE, C_BLACK);
    /* the bands that calibrate (from 18 MHz): 17-10 m, and the Custom frequency in use (or Custom 1) */
    const uint8_t cal_rows[] = {0, 1, 2, 3, (uint8_t)(band_custom(cfg.band) ? cfg.band : BAND_QRG)};
    for (int k = 0; k < (int)sizeof cal_rows; k++) {
        int b = cal_rows[k];
        uint32_t dial = band_dial(b);
        if (radio_cal_here(b)) {
            uint32_t s = bandcal[b].when_s;
            rowf(3 + k, C_WHITE, C_BLACK, " %-8s %2lu.%03lu %+5dHz %02lu:%02lu", band_name(b),
                 (unsigned long)(dial / 1000000u), (unsigned long)(dial / 1000u % 1000u), bandcal[b].hz,
                 (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u));
        } else {
            rowf(3 + k, C_GRAY, C_BLACK, " %-8s %2lu.%03lu   --", band_name(b), (unsigned long)(dial / 1000000u),
                 (unsigned long)(dial / 1000u % 1000u));
        }
    }
    rx_stat_t s = rx_stats();
    radio_status_t rs = radio_status();
    rowf(8, C_WHITE, C_BLACK, " Clock    %s, off %+.1f s", utc_date_known() ? "set" : utc_valid() ? "synced" : "NOT SET",
         (double)s.dt_med_ms / 1000.0);
    rowf(9, C_WHITE, C_BLACK, " Decoded  %u of %u, %u ms", s.last_dec, s.last_cands, s.last_ms);
    char sig[12];
    sig_text(sig, sizeof sig, rs.rssi);
    char t10[64];
    snprintf(t10, sizeof t10, " Signal   %s, audio %u", sig, s.adc_rms);
    row_seg(10, t10, C_WHITE, C_BLACK, 10, (int)strlen(sig), sig_colour(rs.rssi));
    rowf(11, C_WHITE, C_BLACK, " clip %u gap %lu err %lu late %lu", s.adc_clip, (unsigned long)s.lost,
         (unsigned long)s.stream_err, (unsigned long)s.late);
    if (rs.tx_slot != INT32_MIN) {
        char hms[9];
        utc_hms((uint64_t)rs.tx_slot * RX_SLOT_MS, hms);
        rowf(12, C_WHITE, C_BLACK, " TX last  %sZ %lu.%lus", hms, (unsigned long)(rs.tx_ms / 1000u),
             (unsigned long)(rs.tx_ms / 100u % 10u));
    } else {
        row(12, " TX last  -", C_WHITE, C_BLACK);
    }
    rowf(13, C_WHITE, C_BLACK, " Cal err  %+ld %+ld %+ld Hz", (long)rs.cal_hz[0], (long)rs.cal_hz[1], (long)rs.cal_hz[2]);
    rowf(14, C_WHITE, C_BLACK, " Memory   %u free, min %u", (unsigned)xPortGetFreeHeapSize(),
         (unsigned)xPortGetMinimumEverFreeHeapSize());
    uint16_t mv = battery_mv();
    rowf(15, C_WHITE, C_BLACK, " Battery  %u.%02u V, %u%%", mv / 1000u, mv % 1000u / 10u, battery_pct(mv));
    rowf(16, rs.err ? C_LRED : C_GRAY, C_BLACK, " %s", rs.err ? rs.err : "no errors");
    CHIPS(ch_stat1, ch_back);
}

/* Help: the keys of the screen it was opened from, then the keys that work everywhere. */
static screen_t help_from = SC_RX;

typedef struct {
    const char *key, *what;
} help_t;

static const help_t help_rx[] = {
    {"UP DN", "select (knob too)"}, {"OK", "reply to the selected"}, {"RIGHT", "message details"},
    {"LEFT", "QSO screen"},         {"*", "call CQ"},                {"0", "filter: all / CQ"},
    {"A/B/C", "next band"},         {"BACK", "unselect, Home"},          {"1 / 3", "TX freq: pick / auto"},
};
static const help_t help_wf[] = {
    {"knob", "move the cursor"}, {"UP DN", "move it faster"}, {"OK", "TX freq at the cursor"},
    {"BACK", "back"},
};
static const help_t help_qso[] = {
    {"UP DN", "choose next message"}, {"OK", "TX on / off"}, {"BACK", "back to the list"},
    {"1 / 3", "TX freq: pick / auto"},
};
static const help_t help_det[] = {{"OK", "reply to this station"}, {"BACK", "back to the list"}};
static const help_t help_menu[] = {
    {"UP DN", "choose (knob too)"}, {"OK", "open, change, edit"}, {"LT RT", "previous / next value"},
    {"BACK", "back, exit (saved)"},
};
static const help_t help_stat[] = {{"OK", "calibrate now"}, {"BACK", "back"}};
static const help_t help_log[] = {
    {"UP DN", "choose (knob too)"}, {"OK RT", "the QSO in full"}, {"0", "add a QSO by hand"},
    {"*", "delete all (asks)"}, {"BACK", "back"},
};
static const help_t help_logd[] = {{"UP DN", "newer / older QSO"}, {"*", "delete it (asks)"}, {"BACK", "the list"}};
static const help_t help_clock[] = {
    {"UP DN", "choose; digit up/down"}, {"OK", "edit; start the clock"}, {"LT RT", "move between digits"},
    {"BACK", "back; cancel"},
};
static const help_t help_home[] = {
    {"knob LR", "choose a tile"}, {"UP DN", "row up / down"}, {"OK", "open it"}, {"1-9", "open that tile"},
};
static const help_t help_hf[] = {
    {"knob", "tune (UP DN too)"}, {"LT RT", "step"},           {"OK", "AM / USB / LSB"},
    {"ABC *", "band up / down"},  {"0-9", "kHz, OK: go there"}, {"BACK", "Home"},
};
static const help_t help_cw[] = {
    {"knob", "tune"},           {"LT RT", "step"},           {"UP DN", "RIT"},
    {"*", "zero on a signal"},  {"OK", "CW settings"},       {"1-4", "send a message"},
    {"5", "clear the text"},    {"0 0-9", "kHz, OK: go there"}, {"ABC", "next ham band"},
};
static const help_t help_wspr[] = {{"0", "TX share of periods"}, {"ABC *", "band up / down"}, {"BACK", "Home"}};
static const help_t help_fm[] = {
    {"PTT", "talk"},           {"knob", "tune / memory"},       {"LT RT", "VFO on / mute / off"},
    {"ABC", "VFO A / B"},      {"1-9", "MHz, then kHz"},        {"0", "VFO B: 10m / 70cm"},
    {"V/M", "memory / VFO"},   {"*", "store; memory: delete"}, {"OK", "FM settings"},
};
static const help_t help_all[] = {
    {"PTT", "TX off (stop, cancel)"}, {"OK long", "this mode's settings"}, {"V/M", "status"}, {"#", "this help"},
    {"Side1/2", "cal. (hold) / CQ slot"},
};

static void screen_help(void)
{
    static const char *const names[] = {"Receive", "Waterfall", "QSO",  "Message",     "Menu", "Status", "Help",
                                        "About",   "Clock",     "QSO log", "QSO",      "Home", "HF receiver",
                                        "WSPR",    "FM"};
    _Static_assert(sizeof names / sizeof names[0] == SC_FM + 1, "a name for every screen");
    const help_t *h = help_rx;
    int n = (int)(sizeof help_rx / sizeof help_rx[0]);
    switch (help_from) {
    case SC_WF:
        h = help_wf, n = (int)(sizeof help_wf / sizeof help_wf[0]);
        break;
    case SC_QSO:
        h = help_qso, n = (int)(sizeof help_qso / sizeof help_qso[0]);
        break;
    case SC_DETAIL:
        h = help_det, n = (int)(sizeof help_det / sizeof help_det[0]);
        break;
    case SC_MENU:
        h = help_menu, n = (int)(sizeof help_menu / sizeof help_menu[0]);
        break;
    case SC_STATUS:
        h = help_stat, n = (int)(sizeof help_stat / sizeof help_stat[0]);
        break;
    case SC_CLOCK:
        h = help_clock, n = (int)(sizeof help_clock / sizeof help_clock[0]);
        break;
    case SC_LOG:
        h = help_log, n = (int)(sizeof help_log / sizeof help_log[0]);
        break;
    case SC_LOGD:
        h = help_logd, n = (int)(sizeof help_logd / sizeof help_logd[0]);
        break;
    case SC_HOME:
        h = help_home, n = (int)(sizeof help_home / sizeof help_home[0]);
        break;
    case SC_HFRX:
        if (apps_running() == APP_CW) {
            h = help_cw, n = (int)(sizeof help_cw / sizeof help_cw[0]);
        } else {
            h = help_hf, n = (int)(sizeof help_hf / sizeof help_hf[0]);
        }
        break;
    case SC_WSPR:
        h = help_wspr, n = (int)(sizeof help_wspr / sizeof help_wspr[0]);
        break;
    case SC_FM:
        h = help_fm, n = (int)(sizeof help_fm / sizeof help_fm[0]);
        break;
    default:
        break;
    }
    rowf(1, C_YELLOW, C_DARK, " Keys: %s screen",
         help_from == SC_HFRX && apps_running() == APP_CW ? "CW" : names[help_from]);
    int r = 2;
    for (int i = 0; i < n; i++) {
        rowf(r++, C_WHITE, C_BLACK, " %-7s %s", h[i].key, h[i].what);
    }
    row(r++, " Everywhere", C_CY, C_BLACK);
    for (int i = 0; i < (int)(sizeof help_all / sizeof help_all[0]); i++) {
        rowf(r++, C_WHITE, C_BLACK, " %-7s %s", help_all[i].key, help_all[i].what);
    }
    while (r < 17) {
        row(r++, "", C_WHITE, C_BLACK);
    }
    chip_row(18, ch_help, 1);
    row(19, "", C_WHITE, C_DARK);
}

/* Logo at (x, y), each pixel `scale` x `scale`; index 0 in `bg`. */
static void draw_logo(uint16_t x, uint16_t y, uint8_t scale, uint16_t bg)
{
    lcd_begin(x, y, (uint16_t)(LOGO_W * scale), (uint16_t)(LOGO_H * scale));
    for (uint32_t r = 0; r < LOGO_H; r++) {
        for (uint8_t sy = 0; sy < scale; sy++) {
            for (uint32_t c = 0; c < LOGO_W; c++) {
                uint32_t n = r * LOGO_W + c;
                uint8_t b = logo_px[n / 2u];
                uint8_t i = (n & 1u) ? (uint8_t)(b >> 4) : (uint8_t)(b & 15u);
                uint16_t px = i ? logo_pal[i] : bg;
                for (uint8_t sx = 0; sx < scale; sx++) {
                    lcd_pixels(&px, 1);
                }
            }
        }
    }
    lcd_end();
}

static void center(uint16_t y, const char *t, uint16_t fg, uint16_t bg, uint8_t scale)
{
    uint16_t w = (uint16_t)(strlen(t) * CW * scale);
    lcd_text((uint16_t)((LCD_W - w) / 2u), y, t, fg, bg, scale);
}

/* Boot splash: logo, name, version (a moment, before the first screen). */
static void splash(void)
{
    lcd_fill(0, 0, LCD_W, LCD_H, C_HEAD);
    draw_logo((LCD_W - LOGO_W * 5u) / 2u, 50, 5, C_HEAD);
    center(200, "PocketFox", C_ORANGE, C_HEAD, 2);
    center(234, "FT8 for RT-950 Pro", C_WHITE, C_HEAD, 1);
    char v[40];
    snprintf(v, sizeof v, "v%s", FW_VERSION);
    center(256, v, C_GRAY, C_HEAD, 1);
    center(290, cfg.call[0] ? cfg.call : "set your callsign", C_YELLOW, C_HEAD, 1);
}

static void screen_about(void)
{
    if (scr_drawn != SC_ABOUT) {
        draw_logo((LCD_W - LOGO_W * 3u) / 2u, CH + 12u, 3, C_BLACK);
        for (int r = 1; r < 7; r++) {
            row_gfx(r);
        }
    }
    static const char *const t[] = {
        " PocketFox-RT950Pro",
        " by Lycanananas / SQ5FOX",
        " vibed with Claude",
        " github.com/lycanananas/",
        "   PocketFox-RT950Pro",
        " GPL-3.0. ft8_lib, FreeRTOS:",
        " MIT. Font Terminus: GPL",
    };
    rowf(7, C_ORANGE, C_BLACK, " v%s", FW_VERSION);
    for (int i = 0; i < 9; i++) {
        row(8 + i, i < (int)(sizeof t / sizeof t[0]) ? t[i] : "", i <= 1 ? C_WHITE : C_GRAY, C_BLACK);
    }
    chip_row(18, ch_help, 1);
    row(19, "", C_WHITE, C_DARK);
}

/* ---- Home: the app tiles (src/core/apps.h), 3 x 3 ---- */
#define HOME_Y0  20  /* the grid: rows 1-16 */
#define HOME_TW  80
#define HOME_TH  83
static int home_sel;           /* cell 0-8 */
static int home_ask = -1;      /* app_id_t asked about ("Switch to X?"), or -1 */
static screen_t about_from = SC_MENU;
static const chip_t ch_home1[] = {{"knob", "Choose"}, {"OK", "Open"}};
static const chip_t ch_home2[] = {{"1-9", "Open that tile"}};
static const chip_t ch_ask[] = {{"OK", "Switch"}, {"BACK", "Stay"}};

/* Settings: three sliders; Log: a page of lines; About: an "i" in a frame. 40 x 30 at (x, y). */
static void home_icon(uint16_t x, uint16_t y, int app, uint16_t fg, uint16_t bg)
{
    if (app == APP_LOG) {
        lcd_fill((uint16_t)(x + 8), y, 24, 30, fg);
        lcd_fill((uint16_t)(x + 10), (uint16_t)(y + 2), 20, 26, bg);
        for (int i = 0; i < 4; i++) {
            lcd_fill((uint16_t)(x + 13), (uint16_t)(y + 7 + i * 5), i == 3 ? 8 : 14, 2, fg);
        }
    } else if (app == APP_SETTINGS) {
        static const uint8_t knob[3] = {8, 26, 16};
        for (int i = 0; i < 3; i++) {
            uint16_t ly = (uint16_t)(y + 4 + i * 11);
            lcd_fill(x, (uint16_t)(ly + 2), 40, 2, fg);
            lcd_fill((uint16_t)(x + knob[i]), ly, 6, 6, fg);
        }
    } else {
        lcd_fill((uint16_t)(x + 5), y, 30, 30, fg);
        lcd_fill((uint16_t)(x + 7), (uint16_t)(y + 2), 26, 26, bg);
        lcd_text((uint16_t)(x + 12), (uint16_t)(y - 1), "i", fg, bg, 2);
    }
}

/* the running app's frequency (its tile's green strip) */
static uint32_t run_hz(void) { return hf_app() ? radio_hfrx_get().hz : band_dial(cfg.band); }

static void home_tile(int cell)
{
    uint16_t x = (uint16_t)(cell % 3 * HOME_TW + 3), y = (uint16_t)(HOME_Y0 + cell / 3 * HOME_TH + 3);
    uint16_t w = HOME_TW - 6, h = HOME_TH - 6;
    int a = home_grid[cell];
    bool on = cell == home_sel;
    lcd_fill((uint16_t)(x - 3), (uint16_t)(y - 3), HOME_TW, HOME_TH, C_BLACK);
    if (a < 0) {
        if (on) {
            lcd_fill(x, y, w, h, C_DGRAY);
        }
        return;
    }
    const app_info_t *ai = &app_info[a];
    uint16_t bg = on ? C_SEL : C_DGRAY;
    lcd_fill(x, y, w, h, on ? C_CY : bg);
    lcd_fill((uint16_t)(x + 2), (uint16_t)(y + 2), (uint16_t)(w - 4), (uint16_t)(h - 4), bg);
    uint16_t fg = ai->ready ? C_WHITE : C_GRAY;
    uint16_t cx = (uint16_t)(x + w / 2u);
    if (ai->mode) {
        /* big letters; "HF receiver": a big "HF" over a small "receiver" */
        const char *sp = strchr(ai->label, ' ');
        if (sp) {
            char l1[8];
            snprintf(l1, sizeof l1, "%.*s", (int)(sp - ai->label), ai->label);
            lcd_text((uint16_t)(cx - strlen(l1) * CW), (uint16_t)(y + 6), l1, fg, bg, 2);
            lcd_text((uint16_t)(cx - strlen(sp + 1) * CW / 2u), (uint16_t)(y + 38), sp + 1, fg, bg, 1);
        } else {
            /* 4 letters reach the corner's digit: a little lower */
            uint16_t ly = (uint16_t)(y + (strlen(ai->label) > 3u ? 20 : 12));
            lcd_text((uint16_t)(cx - strlen(ai->label) * CW), ly, ai->label, fg, bg, 2);
        }
    } else {
        home_icon((uint16_t)(cx - 20), (uint16_t)(y + 10), a, fg, bg);
        lcd_text((uint16_t)(cx - strlen(ai->label) * CW / 2u), (uint16_t)(y + 46), ai->label, fg, bg, 1);
    }
    /* the key that opens it (1-9), small in the top left corner */
    char k[2] = {(char)('1' + cell), 0};
    lcd_text((uint16_t)(x + 3), (uint16_t)(y + 3), k, C_CY, bg, 1);
    if (a == apps_running()) {
        /* running: a green strip with what it does (FT8: the dial) */
        char t[12];
        uint32_t dial = run_hz();
        snprintf(t, sizeof t, "%2lu.%03lu", (unsigned long)(dial / 1000000u), (unsigned long)(dial / 1000u % 1000u));
        bool tx = radio_status().state == RS_TX;
        lcd_fill((uint16_t)(x + 2), (uint16_t)(y + h - 20), (uint16_t)(w - 4), 18, tx ? C_TXDARK : RGB(0, 110, 0));
        lcd_text((uint16_t)(cx - strlen(t) * CW / 2u), (uint16_t)(y + h - 19), t, C_WHITE,
                 tx ? C_TXDARK : RGB(0, 110, 0), 1);
    } else if (ai->mode && !ai->ready) {
        lcd_text((uint16_t)(cx - 5u * CW / 2u), (uint16_t)(y + h - 19), "later", C_GRAY, bg, 1);
    }
}

static void screen_home(void)
{
    static int drawn_sel = -1, drawn_ask = -2, drawn_run = -2;
    static uint32_t drawn_dial;
    static bool drawn_tx;
    bool tx = radio_status().state == RS_TX;
    uint32_t dial = run_hz();
    bool all = scr_drawn != SC_HOME || drawn_ask != home_ask || drawn_run != apps_running();
    if (home_ask >= 0) {
        if (all) {
            for (int r = 1; r < 17; r++) {
                row_gfx(r);
            }
            lcd_fill(0, CH, LCD_W, 16 * CH, C_BLACK);
            lcd_fill(10, 6 * CH, LCD_W - 20, 5 * CH, C_CY);
            lcd_fill(12, 6 * CH + 2, LCD_W - 24, 5 * CH - 4, C_DARK);
            char t[COLS + 1];
            snprintf(t, sizeof t, "Switch to %s?", app_info[home_ask].label);
            center(7 * CH, t, C_WHITE, C_DARK, 1);
            snprintf(t, sizeof t, "%s will stop.", apps_running() >= 0 ? app_info[apps_running()].label : "");
            center(9 * CH, t, C_YELLOW, C_DARK, 1);
        }
        chips2(ch_ask, 2, ch_home2, 0);
    } else {
        if (all) {
            for (int r = 1; r < 17; r++) {
                row_gfx(r);
            }
            lcd_fill(0, CH, LCD_W, HOME_Y0 - CH, C_BLACK);
            for (int c = 0; c < HOME_CELLS; c++) {
                home_tile(c);
            }
        } else {
            if (drawn_sel != home_sel) {
                home_tile(drawn_sel);
                home_tile(home_sel);
            }
            if (apps_running() >= 0 && (dial != drawn_dial || tx != drawn_tx)) {
                for (int c = 0; c < HOME_CELLS; c++) {
                    if (home_grid[c] == apps_running()) {
                        home_tile(c);
                    }
                }
            }
        }
        chip_row(18, ch_home1, 2);
        static bool drawn_toast;
        if (toast_on()) {
            row(19, toast_text, C_CY, C_DARK); /* the grid covers row 1, where other screens show it */
            drawn_toast = true;
        } else {
            if (drawn_toast) {
                row_gfx(19);
                drawn_toast = false;
            }
            chip_row(19, ch_home2, 1);
        }
    }
    drawn_sel = home_sel;
    drawn_ask = home_ask;
    drawn_run = apps_running();
    drawn_dial = dial;
    drawn_tx = tx;
}

/* ---- HF receiver (src/radio/hfrx.h): the Si4732 alone, AM / USB / LSB; FT8 stops while it runs ---- */
static char hf_entry[6]; /* kHz typed, "" when not typing */
static const chip_t ch_hf1[] = {{"knob", "Tune"}, {"LR", "Step"}, {"OK", "Mode"}};
static const chip_t ch_hf2[] = {{"ABC", "Band"}, {"0-9", "kHz"}, {"BACK", "Home"}}; /* # (help) as everywhere */
static const chip_t ch_hf_entry1[] = {{"OK", "Go there"}, {"*", "Delete"}};
static const chip_t ch_hf_entry2[] = {{"0-9", "kHz, 150-30000"}, {"BACK", "Cancel"}};
static const chip_t ch_cw1[] = {{"knob", "Tune"}, {"LR", "Step"}, {"UD", "RIT"}, {"*", "Zero"}};
static const chip_t ch_cw2[] = {{"OK", "Setup"}, {"#", "Help"}, {"BACK", "Home"}};

static bool hf_app(void) { return apps_running() == APP_HFRX || apps_running() == APP_CW; }

static int ftx_mode_of(int app) { return app == APP_FT4 ? BAND_FT4 : app == APP_WSPR ? BAND_WSPR : BAND_FT8; }
static bool ftx_app(int app) { return app == APP_FT8 || app == APP_FT4 || app == APP_WSPR; }

/* The apps' last state into the settings (saved a little later: state_poll) */
static TickType_t state_at; /* when it last changed, 0: saved */

static void state_keep(void)
{
    int a = apps_running();
    bool changed = false;
    if (ftx_app(a) && !radio_band_pending() && cfg.mode_band[ftx_mode_of(a)] != cfg.band) {
        cfg.mode_band[ftx_mode_of(a)] = cfg.band;
        changed = true;
    }
    if (a == APP_HFRX || a == APP_CW) {
        hfrx_t h = radio_hfrx_get(), *c = a == APP_CW ? &cfg.hf_cw : &cfg.hf_rx;
        if ((h.mode == HFRX_CW) == (a == APP_CW) && memcmp(&h, c, sizeof h)) {
            *c = h;
            changed = true;
        }
    }
    if (changed) {
        state_at = xTaskGetTickCount() | 1u;
    }
}

/* Saved 5 s after the last change (tuning with the knob is not a flash write per step), never while keyed */
static void state_poll(void)
{
    /* the paddle has the console's pins while the CW app runs with a keyer chosen */
    bool paddle = apps_running() == APP_CW && cfg.cw_keyer != CWK_OFF;
    if (paddle != console_pins_lent()) {
        console_lend_pins(paddle);
    }
    if (apps_running() == APP_WSPR) {
        wsprtx_poll();
    }
    state_keep();
    if (state_at && xTaskGetTickCount() - state_at >= pdMS_TO_TICKS(5000) && !radio_busy() && scr != SC_MENU) {
        state_at = 0;
        settings_save();
    }
}

/* Only the UI task switches apps (the console asks it: ui_open_app). Each app comes back as it was left. */
void ui_run_app(int id)
{
    int was = apps_running();
    state_keep(); /* the old app's state */
    apps_switch(id);
    int now = apps_running();
    if (now == was) {
        return;
    }
    qso_halt(); /* no QSO, CW message or tuning carrier goes on into another app (FT8 <-> FT4: other slots) */
    if (was == APP_WSPR) {
        wspr_rx_stop();
    }
    if (was == APP_CW) {
        cwrx_stop();
    }
    rx_wf_floor_band(0, 0); /* the whole band; the CW screen narrows it to its window */
    if (ftx_app(now)) {
        /* the digital modes share the receive path: its mode, the presets' frequencies, the band last used */
        band_set_mode(ftx_mode_of(now));
        rx_set_ft4(now == APP_FT4);
        if (now == APP_WSPR) {
            wspr_rx_start();
        }
        radio_set_band(cfg.mode_band[ftx_mode_of(now)]);
        radio_mode(RM_FTX);
    } else if (now == APP_HFRX || now == APP_CW) {
        bool cw = now == APP_CW;
        hfrx_t h = cw ? cfg.hf_cw : cfg.hf_rx;
        if (!h.hz) {
            h = hfrx_default();
            if (cw) {
                hfrx_set_mode(&h, HFRX_CW);
                h.hz = 28050000u; /* 10 m: where we may transmit */
            }
        }
        if (cw && bandplan_hf_find(h.hz, (region_t)settings_region()) < 0) {
            h.hz = bandplan_cw_start(HB_10M, (region_t)settings_region()); /* CW: amateur bands only */
        }
        radio_hfrx_set(&h);
        radio_mode(RM_HF);
        if (cw) {
            cwrx_start();
        }
    } else if (now == APP_FM) {
        for (int v = 0; v < 2; v++) {
            int b = fm_band_of(cfg.fm.vfo[v].hz);
            if (v == 0 ? b != FMB_2M : b != FMB_70CM && b != FMB_10M) {
                fm_vfo_default(v); /* never used: its first frequency */
            }
        }
        fm_changed();
        radio_mode(RM_FM);
    } else {
        radio_mode(RM_IDLE);
    }
}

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

static void screen_wspr(void)
{
    wspr_stat_t s = wspr_stats();
    if (toast_on()) {
        row(1, toast_text, C_CY, C_DARK);
    } else {
        if (cfg.wspr_tx_pct) {
            rowf(1, C_YELLOW, C_DARK, " WSPR  TX %u %% of periods", cfg.wspr_tx_pct);
        } else {
            row(1, " WSPR  2-minute periods", C_YELLOW, C_DARK);
        }
    }
    uint64_t now = utc_ms();
    uint32_t pos = (uint32_t)(now % WSPR_PERIOD_MS) / 1000u;
    wsprtx_stat_t ts = wsprtx_stats();
    if (radio_status().state == RS_TX) {
        rowf(2, C_WHITE, C_RED, " Transmitting  %lus left", (unsigned long)(pos < 112u ? 112u - pos : 0u));
    } else if (ts.next >= 0) {
        rowf(2, C_BLACK, C_YELLOW, " TX in the next period: %lus", (unsigned long)(120u - pos));
    } else if (cfg.wspr_tx_pct && ts.why) {
        rowf(2, C_LRED, C_BLACK, " No TX: %.21s", ts.why);
    } else if (s.decoding) {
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

static const uint8_t wspr_pcts[] = {0, 10, 20, 33, 50};

static void wspr_pct_step(int d)
{
    int k = 0;
    for (int j = 0; j < (int)sizeof wspr_pcts; j++) {
        if (wspr_pcts[j] == cfg.wspr_tx_pct) {
            k = j;
        }
    }
    cfg.wspr_tx_pct = wspr_pcts[(k + (int)sizeof wspr_pcts + d) % (int)sizeof wspr_pcts];
}

static void wspr_key(const key_ev_t *e)
{
    if (e->key == K_0) {
        wspr_pct_step(1);
        if (!cfg.wspr_tx_pct) {
            radio_halt(); /* one waiting does not go out */
        }
        settings_save();
        char t[COLS + 1];
        snprintf(t, sizeof t, cfg.wspr_tx_pct ? "WSPR TX %u %% of periods" : "WSPR receive only", cfg.wspr_tx_pct);
        toast(t);
    } else if (e->key == K_BACK) {
        go(SC_HOME);
    } else if (e->key == K_ABC || e->key == K_STAR) {
        int b = band_step(cfg.band, e->key == K_ABC ? 1 : -1);
        radio_set_band(b);
        band_save = b;
        char t[COLS + 1];
        snprintf(t, sizeof t, "%s %lu.%04lu", band_name(b), (unsigned long)(band_dial(b) / 1000000u),
                 (unsigned long)(band_dial(b) / 100u % 10000u));
        toast(t);
    }
}

/* ---- FM ---- */
static int8_t fm_mem[2] = {-1, -1}; /* memory shown on the VFO, -1: VFO mode */
/* the memory V/M left for VFO mode, and its band: * stores back to it (load, V/M, change tones or shift, store back);
 * a new frequency forgets it */
static int8_t fm_last[2] = {-1, -1}, fm_last_b[2] = {-1, -1};
static bool fm_del_ask; /* * in memory mode: delete the memory shown? (OK yes, BACK no) */

int ui_fm_mem(int v) { return v == 0 || v == 1 ? fm_mem[v] + 1 : 0; }
void ui_fm_mem_set(int v, int m)
{
    if ((v == 0 || v == 1) && m >= 0 && m <= FMMEM_PER_BAND) {
        fm_mem[v] = (int8_t)(m - 1);
    }
}
static int8_t fm_store = -1;         /* storing the selected VFO: the slot chosen, -1 not storing */
/* Then its name, typed like every text field (textedit.h). fm_naming: the name being typed (false: still choosing
 * the memory). */
static bool fm_naming;
static char fm_name[FMMEM_NAME + 1];
static tedit_t fm_te UI_RAM2;
static const char fm_name_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.";
static char fm_entry[8];             /* digits typed */

static fm_vfo_cfg_t *fm_sel(void) { return &cfg.fm.vfo[cfg.fm.active & 1]; }

static void fm_touch(void)
{
    fm_changed();
    state_at = xTaskGetTickCount() | 1u;
}

static void fm_hz_text(uint32_t hz, char *b, size_t n)
{
    if (hz % 1000u) {
        snprintf(b, n, "%lu.%05lu", (unsigned long)(hz / 1000000u), (unsigned long)(hz / 10u % 100000u));
    } else {
        snprintf(b, n, "%lu.%03lu", (unsigned long)(hz / 1000000u), (unsigned long)(hz / 1000u % 1000u));
    }
}

/* the usual offsets of the VFO's band, in the order Shift steps through */
static int32_t fm_shift_step(const fm_vfo_cfg_t *c, int d)
{
    static const int32_t s10[] = {0, -100000, 100000};
    static const int32_t s2[] = {0, -600000, 600000};
    static const int32_t s70[] = {0, -7600000, 7600000, -5000000, 5000000, -1600000, 1600000};
    int b = fm_band_of(c->hz);
    const int32_t *l = b == FMB_10M ? s10 : b == FMB_2M ? s2 : s70;
    int n = b == FMB_10M ? 3 : b == FMB_2M ? 3 : 7, k = 0;
    for (int j = 0; j < n; j++) {
        if (l[j] == c->shift_hz) {
            k = j;
        }
    }
    return l[((k + d) % n + n) % n];
}

static void fm_set_hz(fm_vfo_cfg_t *c, uint32_t hz)
{
    int v = cfg.fm.active & 1;
    fm_mem[v] = -1;
    fm_last[v] = -1; /* a new frequency: a new channel, * stores it in a free memory */
    c->hz = hz;
    c->shift_hz = fm_shift_dflt(hz, settings_region()); /* the band plan's repeater offset (Settings > FM > Shift) */
}

/* a sub-tone on the FM screen: "88.5 Hz" (CTCSS), "DCS 023N", nothing when none */
static void fm_tone_short(uint16_t t, char *b, size_t n)
{
    char x[12];
    fm_tone_name(t, x, sizeof x);
    if (!t) {
        b[0] = 0;
    } else if (t & FM_DCS) {
        snprintf(b, n, "DCS %s", x + 1);
    } else {
        snprintf(b, n, "%s Hz", x);
    }
}

/* a sub-tone in full (the menu): "CTCSS 88.5", "DCS 023N", "Off" */
static void fm_tone_long(uint16_t t, char *b, size_t n)
{
    char x[12];
    fm_tone_name(t, x, sizeof x);
    if (!t) {
        snprintf(b, n, "Off");
    } else if (t & FM_DCS) {
        snprintf(b, n, "DCS %s", x + 1);
    } else {
        snprintf(b, n, "CTCSS %s", x);
    }
}

static void fm_item_value(int i, char *b, size_t n)
{
    const fm_vfo_cfg_t *c = fm_sel();
    switch (i) {
    case MI_FMSQL:
        snprintf(b, n, c->squelch ? "%u" : "Open", c->squelch);
        break;
    case MI_FMSHIFT:
        if (c->shift_hz) {
            snprintf(b, n, "%c%ld.%03ld MHz", c->shift_hz < 0 ? '-' : '+', labs(c->shift_hz) / 1000000L,
                     labs(c->shift_hz) / 1000L % 1000L);
        } else {
            snprintf(b, n, "Simplex");
        }
        break;
    case MI_FMTTX:
    case MI_FMTRX:
        fm_tone_long(i == MI_FMTTX ? c->tone_tx : c->tone_rx, b, n);
        break;
    case MI_FMWIDE:
        snprintf(b, n, c->wide ? "Wide (25k)" : "Narrow (12.5k)");
        break;
    case MI_FMSTEP:
        step_text(fm_steps[c->step % FM_STEPS], b, n);
        break;
    case MI_FMMIC:
        snprintf(b, n, "%u", cfg.fm.mic ? cfg.fm.mic : 8u);
        break;
    }
}

static void fm_item_change(int i, int d)
{
    fm_vfo_cfg_t *c = fm_sel();
    switch (i) {
    case MI_FMSQL:
        c->squelch = (uint8_t)((c->squelch + 10 + d) % 10);
        break;
    case MI_FMSHIFT:
        c->shift_hz = fm_shift_step(c, d);
        break;
    case MI_FMTTX:
        c->tone_tx = fm_tone_step(c->tone_tx, d);
        break;
    case MI_FMTRX:
        c->tone_rx = fm_tone_step(c->tone_rx, d);
        break;
    case MI_FMWIDE:
        c->wide ^= 1u;
        break;
    case MI_FMSTEP:
        c->step = (uint8_t)((c->step + FM_STEPS + d) % FM_STEPS);
        break;
    case MI_FMMIC: {
        int g = (cfg.fm.mic ? cfg.fm.mic : 8) + d;
        cfg.fm.mic = (uint8_t)(g < 1 ? 9 : g > 9 ? 1 : g);
        break;
    }
    }
    fm_changed();
}

static const chip_t ch_fm1[] = {{"PTT", "Talk"}, {"knob", "Tune"}, {"ABC", "A/B"}};
static const chip_t ch_fm2[] = {{"OK", "Setup"}, {"V/M", "Memory"}, {"BACK", "Home"}};
static const chip_t ch_fm_entry1[] = {{"0-9", "MHz"}, {"OK", "Go there"}};
static const chip_t ch_fm_entry2[] = {{"*", "Delete"}, {"BACK", "Cancel"}};
static const chip_t ch_fm_store1[] = {{"knob", "Memory"}, {"OK", "Name"}, {"0", "Delete"}};
static const chip_t ch_fm_del1[] = {{"OK", "Delete it"}};
static const chip_t ch_fm_store2[] = {{"BACK", "Cancel"}};
static const chip_t ch_fm_name1[] = {{"0-9", "Letters"}, {"UD", "Char"}, {"LR", "Move"}};
static const chip_t ch_fm_name2[] = {{"*", "Delete"}, {"OK", "Store"}, {"BACK", "Back"}};

static void fm_vfo_rows(int v, int r0, const fm_stat_t *s, bool all)
{
    static char drawn[2][40];
    const fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
    bool is_sel = (cfg.fm.active & 1) == v, tx = s->tx && is_sel;
    int b = fm_band_of(c->hz);
    static const char *const stn[FMV_STATES] = {"", "Mute", "Off"};
    char m[8] = "VFO", name[FMMEM_NAME + 1] = "", fq[16]; /* VFO mode, or the memory (M01-M16) */
    fm_hz_text(c->hz, fq, sizeof fq);
    if (fm_mem[v] >= 0) {
        fm_mem_t mm;
        snprintf(m, sizeof m, "M%02d", fm_mem[v] + 1);
        if (fmmem_get(b, fm_mem[v], &mm) && mm.name[0]) {
            snprintf(name, sizeof name, "%.*s", FMMEM_NAME, mm.name);
        }
    }
    /* header: VFO, band, memory, channel width (name and kHz, as in Settings > FM), state. The selected VFO stands
     * out: a yellow header and a yellow bar down its left edge (screen_fm); the other one is grey. */
    rowf(r0, is_sel ? C_BLACK : C_GRAY, is_sel ? C_YELLOW : C_DGRAY, " %c %-4s %-3s %-12s %s", 'A' + v,
         b >= 0 ? fm_bands[b].name : "?", m, c->wide ? "Wide 25k" : "Narrow 12.5k",
         tx ? "TX" : s->heard == v ? "RX" : stn[c->state % FMV_STATES]);
    /* big (rows r0+1, r0+2): a memory's name, or the receive frequency */
    char f[24];
    if (is_sel && fm_entry[0]) {
        snprintf(f, sizeof f, "%s_", fm_entry);
    } else {
        snprintf(f, sizeof f, "%s", name[0] ? name : fq);
    }
    uint16_t fg = tx ? C_LRED : c->state == FMV_OFF || !is_sel ? C_GRAY : fm_entry[0] ? C_YELLOW : C_WHITE;
    char key[40];
    snprintf(key, sizeof key, "%s%x", f, fg);
    if (all || strcmp(key, drawn[v]) || !rc[r0 + 1].valid) {
        row_gfx(r0 + 1);
        row_gfx(r0 + 2);
        lcd_fill(0, (uint16_t)((r0 + 1) * CH), LCD_W, 2 * CH, C_BLACK);
        lcd_text(10, (uint16_t)((r0 + 1) * CH), f, fg, C_BLACK, 2);
        snprintf(drawn[v], sizeof drawn[v], "%s", key);
        rc[r0 + 1].valid = rc[r0 + 2].valid = true;
    }
    /* RX and TX, the same two lines always: the frequency, the squelch (RX) or the offset (TX), each one's
     * sub-tone */
    char tf[16], off[12] = "", t1[16], t2[16];
    fm_hz_text((uint32_t)((int32_t)c->hz + c->shift_hz), tf, sizeof tf);
    long sh = c->shift_hz;
    if (sh && (labs(sh) % 1000000L == 0)) {
        snprintf(off, sizeof off, "%+ldM", sh / 1000000L);
    } else if (sh && labs(sh) >= 1000000L) {
        snprintf(off, sizeof off, "%c%ld.%ldM", sh < 0 ? '-' : '+', labs(sh) / 1000000L, labs(sh) / 100000L % 10L);
    } else if (sh) {
        snprintf(off, sizeof off, "%+ldk", sh / 1000L);
    }
    fm_tone_short(c->tone_rx, t1, sizeof t1);
    fm_tone_short(c->tone_tx, t2, sizeof t2);
    uint16_t tc = is_sel ? C_WHITE : C_GRAY;
    char sq[8];
    snprintf(sq, sizeof sq, "SQL %u", c->squelch);
    rowf(r0 + 3, tc, C_BLACK, " RX %-8s %-5s %s", fq, sq, t1);
    rowf(r0 + 4, tc, C_BLACK, " TX %-8s %-5s %s", tf, off, t2);
    /* the signal: S units (VHF / UHF: S9 = -93 dBm, 6 dB per unit) and dBm, a bar S1 (-141 dBm) to S9+40 (-53)
     * under the text, green while the squelch is open; the scale on the next row */
    int dbm = s->dbm[v];
    char sig[32];
    if (!s->ant[v]) {
        snprintf(sig, sizeof sig, c->state == FMV_OFF ? " Off" : " No antenna (B on 10m)");
    } else if (dbm > -93) {
        snprintf(sig, sizeof sig, " S9+%d  %d dBm%s", dbm + 93, dbm, s->open[v] ? "  open" : "");
    } else {
        int su = dbm < -141 ? 0 : (dbm + 141) / 6 + 1;
        snprintf(sig, sizeof sig, " S%d  %d dBm%s", su, dbm, s->open[v] ? "  open" : "");
    }
    row(r0 + 5, sig, s->open[v] ? C_LGREEN : C_WHITE, C_BLACK);
    int w = !s->ant[v] || dbm < -141 ? 0 : dbm > -53 ? 232 : (dbm + 141) * 232 / 88;
    lcd_fill(4, (uint16_t)((r0 + 5) * CH + 13), (uint16_t)w, 3, s->open[v] ? C_LGREEN : C_CY);
    lcd_fill((uint16_t)(4 + w), (uint16_t)((r0 + 5) * CH + 13), (uint16_t)(232 - w), 3, C_DGRAY);
    /* S1 S3 S5 S7 S9 +20 +40 under their places on the bar */
    if (all || !rc[r0 + 6].valid) {
        static const struct {
            int dbm;
            const char *t;
        } tick[] = {{-141, "1"}, {-129, "3"}, {-117, "5"}, {-105, "7"}, {-93, "9"}, {-73, "+20"}, {-53, "+40"}};
        lcd_fill(0, (uint16_t)((r0 + 6) * CH), LCD_W, CH, C_BLACK);
        for (unsigned k = 0; k < sizeof tick / sizeof tick[0]; k++) {
            int x = 4 + (tick[k].dbm + 141) * 232 / 88;
            lcd_fill((uint16_t)x, (uint16_t)((r0 + 6) * CH), 1, 3, C_GRAY);
            int tw = (int)strlen(tick[k].t) * (int)CW, lx = x - tw / 2;
            lx = lx < 8 ? 8 : lx + tw > (int)LCD_W ? (int)LCD_W - tw : lx;
            lcd_text((uint16_t)lx, (uint16_t)((r0 + 6) * CH + 1), tick[k].t, C_GRAY, C_BLACK, 1);
        }
        lcd_text(0, (uint16_t)((r0 + 6) * CH + 1), "S", C_GRAY, C_BLACK, 1);
        row_gfx(r0 + 6);
        rc[r0 + 6].valid = true;
    }
}

static void screen_fm(void)
{
    fm_stat_t s = fm_stat();
    bool all = scr_drawn != SC_FM;
    if (toast_on()) {
        row(1, toast_text, C_CY, C_DARK);
    } else {
        rowf(1, C_YELLOW, C_DARK, " FM  TX power %s  Mic %u", power_names[cfg.power % PWR_LEVELS],
             cfg.fm.mic ? cfg.fm.mic : 8u);
    }
    fm_vfo_rows(0, 2, &s, all);
    fm_vfo_rows(1, 9, &s, all);
    for (int v = 0; v < 2; v++) { /* the selected VFO's bar over the rows just drawn: header to signal, not the scale */
        lcd_fill(0, (uint16_t)((2 + 7 * v) * CH), 4, 6 * CH, (cfg.fm.active & 1) == v ? C_YELLOW : C_BLACK);
    }
    int sr = 16; /* the status row */
    if (fm_del_ask) {
        int v = cfg.fm.active & 1;
        fm_mem_t m;
        char nm[FMMEM_NAME + 1] = "";
        if (fm_mem[v] >= 0 && fmmem_get(fm_band_of(fm_sel()->hz), fm_mem[v], &m)) {
            snprintf(nm, sizeof nm, "%.*s", FMMEM_NAME, m.name);
        }
        rowf(sr, C_BLACK, C_ORANGE, " Delete M%02d %s?", fm_mem[v] + 1, nm);
    } else if (fm_store >= 0) {
        int b = fm_band_of(fm_sel()->hz);
        fm_mem_t m;
        char f[16] = "empty";
        if (fmmem_get(b, fm_store, &m)) {
            fm_hz_text(m.hz, f, sizeof f);
        }
        if (fm_naming) {
            rowf(sr, C_BLACK, C_YELLOW, " Name for M%02d: %s", fm_store + 1, fm_name);
            /* cursor: the letter it is on underlined, as in the menu */
            lcd_fill((uint16_t)((15 + fm_te.pos) * CW), (uint16_t)(sr * CH + 14), CW, 2, C_BLACK);
            rc[sr].valid = false;
        } else {
            rowf(sr, C_BLACK, C_YELLOW, " Store to %s M%02d (%s)", b >= 0 ? fm_bands[b].name : "", fm_store + 1, f);
        }
    } else if (s.err) {
        rowf(sr, C_LRED, C_BLACK, " %.29s", s.err);
    } else {
        row(sr, " Side 1 monitor  side 2 SQL", C_GRAY, C_BLACK);
    }
    if (fm_del_ask) {
        CHIPS(ch_fm_del1, ch_fm_store2);
    } else if (fm_store >= 0 && fm_naming) {
        CHIPS(ch_fm_name1, ch_fm_name2);
    } else if (fm_store >= 0) {
        CHIPS(ch_fm_store1, ch_fm_store2);
    } else if (fm_entry[0]) {
        CHIPS(ch_fm_entry1, ch_fm_entry2);
    } else {
        CHIPS(ch_fm1, ch_fm2);
    }
}

/* the digits typed as MHz: 10 m two digits before the point (2...), 2 m / 70 cm three */
static uint32_t fm_entry_hz(void)
{
    int mhz_digits = fm_entry[0] == '2' ? 2 : 3;
    uint32_t hz = 0;
    for (int k = 0; k < mhz_digits + 5; k++) {
        char ch = k < (int)strlen(fm_entry) ? fm_entry[k] : '0';
        hz = hz * 10u + (uint32_t)(ch - '0');
    }
    return hz * 10u; /* 5 decimals: 10 Hz */
}

static void fm_load_mem(int v, int i)
{
    fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
    fm_mem_t m;
    if (fmmem_get(fm_band_of(c->hz), i, &m)) {
        c->hz = m.hz;
        c->shift_hz = m.shift_hz;
        c->tone_rx = m.tone_rx;
        c->tone_tx = m.tone_tx;
        c->wide = m.wide;
        c->step = m.step % FM_STEPS;
        fm_mem[v] = (int8_t)i;
    }
}

static void fm_key(const key_ev_t *e)
{
    int v = cfg.fm.active & 1;
    fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
    int b = fm_band_of(c->hz);
    size_t n = strlen(fm_entry);
    if (fm_del_ask) {
        if (e->key == K_MENU) {
            if (radio_busy()) {
                toast("Not while transmitting");
            } else if (fm_mem[v] >= 0 && fmmem_put(b, fm_mem[v], NULL)) {
                toast("Deleted");
                fm_last[v] = -1;
                fm_mem[v] = -1; /* the VFO stays on that frequency */
            } else {
                toast("Memory write failed");
            }
            fm_del_ask = false;
        } else if (e->key == K_BACK) {
            fm_del_ask = false;
        }
        return;
    }
    if (fm_store >= 0 && fm_naming) {
        if (tedit_key(&fm_te, e)) {
            /* typed */
        } else if (e->key == K_MENU) {
            fm_mem_t m = {c->hz, c->shift_hz, c->tone_rx, c->tone_tx, c->wide, 0, c->step, 0, {0}};
            size_t k = strlen(fm_name);
            while (k && fm_name[k - 1] == ' ') {
                fm_name[--k] = 0; /* no trailing spaces */
            }
            memcpy(m.name, fm_name, k);
            if (radio_busy()) {
                toast("Not while transmitting");
            } else if (fmmem_put(b, fm_store, &m)) {
                toast("Stored");
                fm_mem[v] = fm_store;
            } else {
                toast("Memory write failed");
            }
            fm_store = -1;
            fm_naming = false;
        } else if (e->key == K_BACK) {
            fm_naming = false; /* back to choosing the memory */
        }
        return;
    }
    if (fm_store >= 0) {
        if (e->key == K_KNOB || e->key == K_UP || e->key == K_DOWN) {
            int d = e->key == K_KNOB ? e->value : e->key == K_UP ? -1 : 1;
            fm_store = (int8_t)(((fm_store + d) % FMMEM_PER_BAND + FMMEM_PER_BAND) % FMMEM_PER_BAND);
        } else if (e->key == K_MENU) {
            /* the name: the memory's own when it is stored back to where it came from, else empty */
            fm_mem_t old;
            fm_name[0] = 0;
            if ((fm_store == fm_mem[v] || fm_store == fm_last[v]) && fmmem_get(b, fm_store, &old)) {
                snprintf(fm_name, sizeof fm_name, "%.*s", FMMEM_NAME, old.name);
            }
            tedit_start(&fm_te, fm_name, FMMEM_NAME, fm_name_chars, FMMEM_NAME);
            fm_naming = true;
        } else if (e->key == K_0) {
            if (radio_busy()) {
                toast("Not while transmitting");
            } else if (fmmem_put(b, fm_store, NULL)) {
                toast("Deleted");
                if (fm_mem[v] == fm_store) {
                    fm_mem[v] = -1;
                }
            } else {
                toast("Memory write failed");
            }
            fm_store = -1;
        } else if (e->key == K_BACK) {
            fm_store = -1;
        }
        return;
    }
    int want = fm_entry[0] == '2' ? 6 : 7; /* MHz digits + 4: complete at 100 Hz */
    if (n == 0 && e->key == K_0) {         /* no frequency starts with 0: VFO B's band */
        if (v == 0) {
            toast("VFO A: 2m only");
        } else {
            int nb = b == FMB_10M ? FMB_70CM : FMB_10M;
            fm_set_hz(c, fm_bands[nb].dflt);
            c->step = fm_bands[nb].step;
            char t[COLS + 1];
            snprintf(t, sizeof t, "VFO B %s", fm_bands[nb].name);
            toast(t);
            fm_touch();
        }
        return;
    }
    if (e->key <= K_9) { /* K_0 is 0 */
        fm_entry[n] = (char)('0' + (e->key - K_0));
        fm_entry[++n] = 0;
        want = fm_entry[0] == '2' ? 6 : 7;
        if ((int)n < want) {
            return;
        }
    }
    if (n) {
        if (e->key == K_MENU || e->key <= K_9) {
            uint32_t hz = fm_entry_hz();
            int nb = fm_band_of(hz);
            if (nb < 0 || (v == 0) != (nb == FMB_2M)) {
                toast(v == 0 ? "VFO A: 136-174 MHz" : "VFO B: 400-480 or 28-29.7 MHz");
            } else {
                fm_set_hz(c, hz);
                fm_touch();
            }
            fm_entry[0] = 0;
        } else if (e->key == K_STAR) {
            fm_entry[n - 1] = 0; /* delete the last digit, as in every text field */
        } else if (e->key == K_BACK) {
            fm_entry[0] = 0;
        }
        return;
    }
    int d = e->key == K_KNOB ? e->value : e->key == K_UP ? 1 : e->key == K_DOWN ? -1 : 0;
    if (d) {
        if (fm_mem[v] >= 0) {
            int i = fmmem_next(b, fm_mem[v], d > 0 ? 1 : -1);
            if (i >= 0) {
                fm_load_mem(v, i);
            }
        } else {
            uint32_t st = fm_steps[c->step % FM_STEPS];
            int64_t hz = ((int64_t)c->hz / st + d) * st;
            const fm_band_info_t *bi = &fm_bands[b < 0 ? (v ? FMB_70CM : FMB_2M) : b];
            hz = hz < bi->lo ? bi->hi / st * st : hz > bi->hi ? (bi->lo + st - 1u) / st * st : hz; /* wraps */
            fm_set_hz(c, (uint32_t)hz);
        }
        fm_touch();
    } else if (e->key == K_LEFT || e->key == K_RIGHT) {
        int st = (c->state + (e->key == K_RIGHT ? 1 : FMV_STATES - 1)) % FMV_STATES;
        if (st == FMV_OFF && cfg.fm.vfo[v ^ 1].state == FMV_OFF) {
            st = (st + (e->key == K_RIGHT ? 1 : FMV_STATES - 1)) % FMV_STATES; /* one VFO stays on */
        }
        c->state = (uint8_t)st;
        static const char *const nm[FMV_STATES] = {"Active (heard)", "Muted (shown only)", "Off"};
        char t[COLS + 1];
        snprintf(t, sizeof t, "VFO %c %s", 'A' + v, nm[st]);
        toast(t);
        fm_touch();
    } else if (e->key == K_ABC) {
        cfg.fm.active ^= 1u;
        if (cfg.fm.vfo[cfg.fm.active].state == FMV_OFF) {
            cfg.fm.vfo[cfg.fm.active].state = FMV_ACTIVE;
        }
        fm_touch();
    } else if (e->key == K_VM) {
        if (fm_mem[v] >= 0) {
            fm_last[v] = fm_mem[v];
            fm_last_b[v] = (int8_t)b;
            fm_mem[v] = -1;
            toast("VFO");
        } else {
            int i = fmmem_next(b, FMMEM_PER_BAND - 1, 1);
            if (i < 0) {
                toast("No memories here: * stores");
            } else {
                fm_load_mem(v, i);
                fm_touch();
            }
        }
    } else if (e->key == K_STAR && fm_mem[v] >= 0) {
        fm_del_ask = true; /* memory mode: * deletes the memory shown (asks) */
    } else if (e->key == K_STAR) {
        int i = 0;
        fm_mem_t m;
        while (i < FMMEM_PER_BAND - 1 && fmmem_get(b, i, &m)) {
            i++; /* the first free one */
        }
        /* the memory last loaded, to store it back; else the first free one */
        fm_store = (int8_t)(fm_last[v] >= 0 && fm_last_b[v] == b ? fm_last[v] : i);
    } else if (e->key == K_MENU) {
        quick_menu(0);
    } else if (e->key == K_BACK) {
        go(SC_HOME);
    }
}

/* CW messages (keys 1-4), the callsign put in */
static void cw_message(int n)
{
    static const char *const fmt[4] = {"CQ CQ DE %s %s K", "%s", "TU 5NN", "TU 73 <SK>"};
    char t[64];
    snprintf(t, sizeof t, fmt[n], cfg.call, cfg.call);
    if (!cfg.call[0] && n < 2) {
        toast("Set your callsign first");
    } else if (!radio_cw_send(t)) {
        toast("Still sending");
    }
}

/* CW: the waterfall shows the filter's width around the pitch (what the filter lets through; at most 200-3000 Hz),
 * in 25 Hz channels: *lo the first, the count returned. */
static int cw_window(int *lo)
{
    int span = cw_filter_hz();
    if (span > (int)(RX_HZ_MAX - RX_HZ_MIN)) {
        span = (int)(RX_HZ_MAX - RX_HZ_MIN);
    }
    int f0 = cw_pitch_hz() - span / 2;
    f0 = f0 < (int)RX_HZ_MIN ? (int)RX_HZ_MIN : f0 + span > (int)RX_HZ_MAX ? (int)RX_HZ_MAX - span : f0;
    *lo = (f0 - (int)RX_HZ_MIN) / 25;
    return span / 25;
}

/* Its scale: the edges and the pitch in Hz, the filter's pass band marked (cyan) and the pitch (white). */
/* The labels: Hz from the frequency shown (where we transmit): a trace at the pitch is 0 with the RIT off, the RIT's
 * offset with it on; a station at +120 is 120 Hz above us. */
static void off_text(char *b, size_t n, int hz) { snprintf(b, n, hz ? "%+d" : "0", hz); }

static void cw_axis(int r, int lo, int nch, bool force)
{
    static int last_lo = -1, last_nch, last_p, last_f, last_rit;
    int p = cw_pitch_hz(), f = cw_filter_hz(), rit = radio_hfrx_get().rit;
    if (!force && rc[r].valid && lo == last_lo && nch == last_nch && p == last_p && f == last_f && rit == last_rit) {
        return;
    }
    int hz0 = (int)RX_HZ_MIN + lo * 25, hz1 = hz0 + nch * 25;
    char t[COLS + 1], a[12], b[12], c[12];
    off_text(a, sizeof a, hz0 - p + rit);
    off_text(b, sizeof b, rit);
    off_text(c, sizeof c, hz1 - p + rit);
    int pc = (5 + (p - hz0) * 230 / (hz1 - hz0)) / CW - (int)strlen(b) / 2; /* the pitch's label under it */
    int lc = (int)strlen(a), rc0 = COLS - (int)strlen(c);
    pc = pc <= lc ? lc + 1 : pc + (int)strlen(b) >= rc0 ? rc0 - 1 - (int)strlen(b) : pc;
    memset(t, ' ', COLS);
    t[COLS] = 0;
    memcpy(t, a, strlen(a));
    memcpy(t + pc, b, strlen(b));
    memcpy(t + rc0, c, strlen(c));
    uint16_t y = (uint16_t)(r * CH);
    lcd_text(0, y, t, C_GRAY, C_BLACK, 1);
    lcd_fill(0, y, LCD_W, 2, C_BLACK);
    int x0 = 5 + (p - f / 2 - hz0) * 230 / (hz1 - hz0), x1 = 5 + (p + f / 2 - hz0) * 230 / (hz1 - hz0);
    x0 = x0 < 5 ? 5 : x0;
    x1 = x1 > 235 ? 235 : x1;
    if (x1 > x0) {
        lcd_fill((uint16_t)x0, y, (uint16_t)(x1 - x0), 2, C_CY);
    }
    lcd_fill((uint16_t)(5 + (p - hz0) * 230 / (hz1 - hz0)), y, 2, 4, C_WHITE);
    last_lo = lo, last_nch = nch, last_p = p, last_f = f, last_rit = rit;
    rc[r].valid = true;
}

/* Zero (*): the strongest signal in the filter's pass band of the last second put on the pitch (the frequency
 * shown is then that station's), RIT off. */
static void cw_zero(hfrx_t *h)
{
    int p = cw_pitch_hz(), f = cw_filter_hz();
    int c0 = (p - f / 2 - (int)RX_HZ_MIN) / 25, c1 = (p + f / 2 - (int)RX_HZ_MIN) / 25;
    c0 = c0 < 1 ? 1 : c0;
    c1 = c1 > (int)RX_WF_CH - 2 ? (int)RX_WF_CH - 2 : c1;
    uint8_t mx[RX_WF_CH], v[RX_WF_CH];
    memset(mx, 0, sizeof mx);
    uint32_t n = rx_wf_count();
    for (uint32_t k = 0; k < 6u && k < n; k++) { /* 160 ms a line: about 1 s */
        if (rx_wf_line(n - 1u - k, v)) {
            for (uint32_t c = 0; c < RX_WF_CH; c++) {
                mx[c] = v[c] > mx[c] ? v[c] : mx[c];
            }
        }
    }
    int best = c0, sum = 0;
    for (int c = c0; c <= c1; c++) {
        best = mx[c] > mx[best] ? c : best;
        sum += mx[c];
    }
    int mean = sum / (c1 - c0 + 1);
    if (c1 <= c0 || mx[best] < mean + 6) {
        h->rit = 0;
        toast("No signal to zero on: RIT 0");
        return;
    }
    /* between channels: a parabola through the peak and its neighbours */
    int a = mx[best - 1], b = mx[best], c = mx[best + 1], den = a - 2 * b + c;
    int frac = den ? 25 * (a - c) / (2 * den) : 0; /* Hz, -12..12 */
    int tone = (int)RX_HZ_MIN + best * 25 + 12 + frac;
    int64_t hz = (int64_t)h->hz + h->rit + (tone - p);
    hz = (hz + 5) / 10 * 10;
    h->hz = (uint32_t)hz;
    h->rit = 0;
    char t[COLS + 1];
    snprintf(t, sizeof t, "Zero: %+d Hz", tone - p);
    toast(t);
}

static void screen_hfrx(void)
{
    hfrx_t h = radio_hfrx_get();
    radio_status_t rs = radio_status();
    bool all = scr_drawn != SC_HFRX;
    bool cw = apps_running() == APP_CW;
    if (toast_on()) {
        row(1, toast_text, C_CY, C_DARK);
    } else if (cw) {
        int wpm, weight;
        bool busy;
        const char *e;
        radio_cw_get(&wpm, &weight, &busy, &e);
        rowf(1, C_YELLOW, C_DARK, " CW  %d WPM  Filter %s", wpm, cw_filter_names[cfg.cw_filter % CWF_TYPES]);
    } else {
        row(1, " HF receiver", C_YELLOW, C_DARK);
    }
    /* the frequency, big (rows 2-3) */
    static char drawn_f[16];
    char f[16];
    if (hf_entry[0]) {
        snprintf(f, sizeof f, "%5s_", hf_entry);
    } else {
        hfrx_format_khz(h.hz, f, sizeof f);
    }
    if (all || strcmp(f, drawn_f) || !rc[2].valid) {
        row_gfx(2);
        row_gfx(3);
        lcd_fill(0, 2 * CH, LCD_W, 2 * CH, C_BLACK);
        char p[16];
        snprintf(p, sizeof p, "%9s", f);
        lcd_text(4, 2 * CH, p, hf_entry[0] ? C_YELLOW : C_WHITE, C_BLACK, 2);
        lcd_text(4 + 9 * 2 * CW + 4, 3 * CH, "kHz", C_GRAY, C_BLACK, 1);
        snprintf(drawn_f, sizeof drawn_f, "%s", f);
        rc[2].valid = rc[3].valid = true;
    }
    int b = hfrx_band_of(h.hz);
    char st[12];
    step_text(hfrx_step_hz(&h), st, sizeof st);
    if (cw) { /* the RIT stands out while it is on */
        char rit[12];
        snprintf(rit, sizeof rit, h.rit ? "RIT %+d" : "RIT off", h.rit);
        int hb = bandplan_hf_find(h.hz, (region_t)settings_region());
        rowf(4, h.rit ? C_YELLOW : C_WHITE, C_BLACK, " Step %-7s %-10s %s", st, rit, hb >= 0 ? ham_bands[hb].name : "");
    } else {
        rowf(4, C_WHITE, C_BLACK, " %-3s  Step %-7s %s", hfrx_mode_name(h.mode), st, b >= 0 ? hfrx_bands[b].name : "");
    }
    /* the signal: text and a bar (0-80 dBuV) */
    char sig[12], t[56];
    sig_text(sig, sizeof sig, rs.rssi);
    int32_t fix;
    /* no SNR: the chip's figure says nothing useful about a signal in the pass band */
    if (cw && radio_cw_fix(&fix)) {
        snprintf(t, sizeof t, " %s  Cal %+ld", sig, (long)fix);
    } else if (cw && cwrx_wpm()) {
        snprintf(t, sizeof t, " %s  RX %d WPM", sig, cwrx_wpm());
    } else {
        snprintf(t, sizeof t, " %s", sig);
    }
    row_seg(5, t, C_GRAY, C_BLACK, 1, (int)strlen(sig), sig_colour(rs.rssi));
    static int drawn_bar = -1;
    int w = rs.rssi > 80u ? 232 : rs.rssi * 232 / 80;
    if (all || w != drawn_bar || !rc[6].valid) {
        lcd_fill(0, 6 * CH, LCD_W, CH, C_BLACK);
        lcd_fill(4, (uint16_t)(6 * CH + 4), (uint16_t)w, 8, sig_colour(rs.rssi));
        lcd_fill((uint16_t)(4 + w), (uint16_t)(6 * CH + 4), (uint16_t)(232 - w), 8, C_DGRAY);
        drawn_bar = w;
        rc[6].valid = true;
    }
    if (!cw) {
        /* the audio: 200-3000 Hz, about 11 s */
        waterfall(7 * CH, 72, 2, 1, -1, all, 0, (int)RX_WF_CH);
        for (int r = 7; r < 16; r++) {
            rc[r].valid = true;
        }
        axis(16, -1, -1);
    } else {
        /* CW: the filter's neighbourhood, about 5 s, its scale; the decoded text under it, newest line last */
        int lo, nch = cw_window(&lo);
        /* the colours from the noise in the window (the filter cuts the rest away) */
        rx_wf_floor_band((uint16_t)(RX_HZ_MIN + lo * 25), (uint16_t)(RX_HZ_MIN + (lo + nch) * 25));
        waterfall(7 * CH, 32, 2, 1, -1, all, lo, nch);
        for (int r = 7; r < 11; r++) {
            rc[r].valid = true;
        }
        cw_axis(11, lo, nch, all);
        enum { TEXT_ROWS = 5, LINE = COLS - 1 };
        char dt[CWDEC_TEXT];
        uint32_t cnt;
        int n = cwrx_text(dt, (int)CWDEC_TEXT - 1, &cnt);
        /* word wrap from the start, then the last TEXT_ROWS lines (a word longer than a line is cut) */
        int start[CWDEC_TEXT / 8 + 8], len[CWDEC_TEXT / 8 + 8], nl = 0, i = 0;
        while (i < n && nl < (int)(sizeof start / sizeof start[0])) {
            while (i < n && dt[i] == ' ') {
                i++;
            }
            if (i >= n) {
                break;
            }
            int e = i + LINE < n ? i + LINE : n;
            if (e < n && dt[e] != ' ') {
                int sp = e;
                while (sp > i && dt[sp] != ' ') {
                    sp--;
                }
                e = sp > i ? sp : e;
            }
            start[nl] = i;
            len[nl] = e - i;
            nl++;
            i = e;
        }
        for (int k = 0; k < TEXT_ROWS; k++) {
            int li = nl - TEXT_ROWS + k; /* text line shown on this row, < 0: none */
            char l[COLS + 1];
            if (!nl && k == TEXT_ROWS - 1) {
                row(12 + k, " CW decoder: listening", C_GRAY, C_BLACK);
            } else if (li < 0) {
                row(12 + k, "", C_WHITE, C_BLACK);
            } else {
                snprintf(l, sizeof l, " %.*s", len[li], dt + start[li]);
                row(12 + k, l, li == nl - 1 ? C_LGREEN : C_WHITE, C_BLACK);
            }
        }
    }
    if (hf_entry[0]) {
        CHIPS(ch_hf_entry1, ch_hf_entry2);
    } else if (cw) {
        CHIPS(ch_cw1, ch_cw2);
    } else {
        CHIPS(ch_hf1, ch_hf2);
    }
}

static void hfrx_key(const key_ev_t *e)
{
    hfrx_t h = radio_hfrx_get();
    size_t n = strlen(hf_entry);
    if (apps_running() == APP_CW && !n && e->key >= K_1 && e->key <= K_4) {
        cw_message(e->key - K_1);
        return;
    }
    if (apps_running() == APP_CW && !n && e->key == K_5) {
        cwrx_clear();
        toast("Decoded text cleared");
        return;
    }
    if (apps_running() == APP_CW && !n && e->key == K_0) {
        hf_entry[0] = ' '; /* typing starts: the first digit replaces it */
        hf_entry[1] = 0;
        return;
    }
    if (n == 1 && hf_entry[0] == ' ') { /* CW: 0 pressed, no digit yet */
        hf_entry[0] = 0;
        n = 0;
        if (e->key > K_9 || e->key == K_0) {
            return; /* anything but a digit 1-9 ends it */
        }
    }
    if (e->key <= K_9) { /* K_0 is 0 */
        if (n < sizeof hf_entry - 1 && (n || e->key != K_0)) {
            hf_entry[n] = (char)('0' + (e->key - K_0));
            hf_entry[n + 1] = 0;
        }
        return;
    }
    region_t reg = (region_t)settings_region();
    bool cwapp = apps_running() == APP_CW;
    if (n) {
        if (e->key == K_MENU) {
            unsigned long khz = strtoul(hf_entry, NULL, 10);
            if (khz * 1000u < HFRX_MIN_HZ || khz * 1000u > HFRX_MAX_HZ) {
                toast("150-30000 kHz");
            } else if (cwapp && bandplan_hf_find((uint32_t)khz * 1000u, reg) < 0) {
                toast("CW: amateur bands only");
            } else {
                h.hz = (uint32_t)khz * 1000u;
                radio_hfrx_set(&h);
            }
            hf_entry[0] = 0;
        } else if (e->key == K_STAR) {
            hf_entry[n - 1] = 0; /* delete the last digit, as in every text field */
        } else if (e->key == K_BACK) {
            hf_entry[0] = 0;
        }
        return;
    }
    bool cw = cwapp;
    int d = e->key == K_KNOB ? e->value : !cw && e->key == K_UP ? 1 : !cw && e->key == K_DOWN ? -1 : 0;
    if (d && cw) {
        /* CW: inside the amateur band (held at its edges); from outside one, to the next band's CW segment */
        int hb = bandplan_hf_find(h.hz, reg);
        h.hz = hb >= 0 ? bandplan_clamp(hfrx_tune(&h, d), hb, reg)
                       : bandplan_cw_start(bandplan_hf_next(h.hz, d, reg), reg);
    } else if (d) {
        h.hz = hfrx_tune(&h, d);
    } else if (cw && e->key == K_ABC) {
        int hb = bandplan_hf_next(h.hz, 1, reg);
        h.hz = bandplan_cw_start(hb, reg);
        toast(ham_bands[hb].name);
    } else if (e->key == K_LEFT || e->key == K_RIGHT) {
        int ns;
        hfrx_steps(h.mode, &ns);
        int st = h.step + (e->key == K_RIGHT ? 1 : -1);
        h.step = (uint8_t)(st < 0 ? 0 : st >= ns ? ns - 1 : st);
    } else if (cw && (e->key == K_UP || e->key == K_DOWN)) {
        h.rit = (int16_t)(h.rit + (e->key == K_UP ? HFRX_RIT_STEP : -HFRX_RIT_STEP));
    } else if (cw && e->key == K_STAR) {
        cw_zero(&h);
    } else if (cw && e->key == K_MENU) {
        quick_menu(0); /* CW stays CW: OK opens its settings */
        return;
    } else if (e->key == K_MENU) {
        hfrx_set_mode(&h, (h.mode + 1) % HFRX_RX_MODES); /* AM, USB, LSB: CW is the CW app's */
    } else if (e->key == K_ABC || e->key == K_STAR) {
        int b = hfrx_band_next(h.hz, e->key == K_ABC ? 1 : -1);
        hfrx_goto_band(&h, b);
        char t[COLS + 1];
        snprintf(t, sizeof t, " %s %s", hfrx_bands[b].name, hfrx_mode_name(h.mode));
        toast(t + 1);
    } else if (e->key == K_BACK) {
        go(SC_HOME);
        return;
    } else {
        return;
    }
    radio_hfrx_set(&h);
}

/* Open the app on a Home tile. */
static void home_open(int a)
{
    switch (apps_open(a)) {
    case APPS_NOT_READY:
        toast(a >= 0 ? "Coming later" : "Empty");
        return;
    case APPS_ASK:
        home_ask = a;
        return;
    case APPS_START:
        ui_run_app(a); /* nothing ran: this one starts */
        break;
    case APPS_OPEN:
        break;
    }
    if (a == APP_FT8 || a == APP_FT4) {
        go(SC_RX);
    } else if (a == APP_WSPR) {
        go(SC_WSPR);
    } else if (a == APP_HFRX || a == APP_CW) {
        go(SC_HFRX);
    } else if (a == APP_FM) {
        go(SC_FM);
    } else if (a == APP_SETTINGS) {
        menu_goto(ML_MAIN, 0);
        go(SC_MENU);
    } else if (a == APP_LOG) {
        log_open(SC_HOME);
    } else if (a == APP_ABOUT) {
        about_from = SC_HOME;
        go(SC_ABOUT);
    }
}

static void home_key(const key_ev_t *e, int d)
{
    if (home_ask >= 0) {
        if (e->key == K_MENU) {
            int a = home_ask;
            home_ask = -1;
            ui_run_app(a); /* the old app stops */
            home_open(a);
        } else if (e->key == K_BACK) {
            home_ask = -1;
        }
        return;
    }
    if (e->key == K_KNOB || e->key == K_LEFT || e->key == K_RIGHT) {
        int s = e->key == K_KNOB ? (d > 0 ? 1 : -1) : e->key == K_RIGHT ? 1 : -1;
        int c = home_sel;
        do {
            c = (c + HOME_CELLS + s) % HOME_CELLS;
        } while (home_grid[c] < 0);
        home_sel = c;
    } else if (e->key == K_UP || e->key == K_DOWN) {
        int c = (home_sel + HOME_CELLS + (e->key == K_DOWN ? 3 : -3)) % HOME_CELLS;
        while (home_grid[c] < 0) {
            c = (c + HOME_CELLS - 1) % HOME_CELLS;
        }
        home_sel = c;
    } else if (e->key == K_MENU) {
        home_open(home_grid[home_sel]);
    } else if (e->key >= K_1 && e->key <= K_9) {
        int c = e->key - K_1;
        if (home_grid[c] >= 0) {
            home_sel = c;
        }
        home_open(home_grid[c]);
    }
}

/* ---- keys ---- */
static void go(screen_t s)
{
    scr = s;
    edit_pos = -1;
}

static void leave_menu(void)
{
    /* the band and frequency chosen in the menu: now (one retune, one calibration) */
    int b = shown_band();
    if (b != cfg.band) {
        radio_set_band(b);
    }
    bool band_changes = b != cfg.band;
    menu_band = -1;
    if (menu_dirty) {
        if (band_changes) {
            band_save = b; /* the radio sets cfg.band (after a transmission if one is on): save then */
        } else {
            settings_save();
        }
        menu_dirty = false;
    }
    /* back where the menu was opened from: an app's screen (quick_menu), or Home */
    go(menu_back >= 0 ? (screen_t)menu_back : SC_HOME);
    menu_back = -1;
}

/* The settings of the mode that runs (FT8 / FT4, CW, FM), or all of them when it has none (Home, HF receiver,
 * WSPR) */
static int quick_level(void)
{
    switch (apps_running()) {
    case APP_FT8:
    case APP_FT4:
        return ML_FT8;
    case APP_CW:
        return ML_CW;
    case APP_FM:
        return ML_FM;
    default:
        return ML_MAIN;
    }
}

/* OK long anywhere (OK on the CW and FM screens): those settings, BACK returns to this screen */
static void quick_menu(int pos)
{
    menu_back = scr;
    menu_goto(quick_level(), pos);
    go(SC_MENU);
}

/* On a receive-only band (below 18 MHz, or a custom frequency outside the amateur bands) say so instead of
 * starting a QSO that the radio would refuse at its first slot. */
static bool rx_only_toast(void)
{
    if (band_tx_ok(cfg.band)) {
        return false;
    }
    toast(band_dial(cfg.band) < QRG_TX_MIN_HZ ? "RX only below 18 MHz" : "RX only: not an amateur band");
    return true;
}

/* Reply to the selected message, staying on the list. */
static void reply_selected(void)
{
    if (sel < 0 || rx_only_toast()) {
        return;
    }
    rx_msg_t m;
    if (!rx_msg_get(lines[sel].seq, &m)) {
        return;
    }
    if (m.flags & MSG_MINE) {
        toast("That is our own message");
    } else if (qso_reply(&m)) {
        char t[COLS + 1];
        qso_t q = qso_get();
        snprintf(t, sizeof t, "Reply to %s", q.cq ? "caller" : q.dx);
        toast(t);
        sel = -1;
        sel_seq = UINT32_MAX;
    } else {
        toast("Cannot reply to this one");
    }
}

/* Side key 2: our CQ to the other slot (1st <-> 2nd), now if one is being called; kept as the CQ slot setting. */
static void slot_toggle(void)
{
    qso_t q = qso_get();
    if (q.active && !q.cq) {
        toast("In a QSO: its slot stays");
        return;
    }
    int cur = q.active ? q.parity : cfg.cq_slot ? cfg.cq_slot - 1 : (int)((utc_slot() + 1) & 1);
    int p = cur ^ 1;
    cfg.cq_slot = (uint8_t)(p + 1);
    menu_dirty = true;
    qso_set_parity(p);
    toast(p ? "CQ slot: 2nd (odd)" : "CQ slot: 1st (even)");
}

/* Key 1: the big waterfall, its cursor on our TX freq (knob, OK). Key 3: TX freq back to auto (a free spot). */
static void wf_open(screen_t from)
{
    uint16_t hz = qso_get().hz ? qso_get().hz : cfg.tx_hz;
    if (hz >= RX_HZ_MIN) {
        int c = (int)(hz - RX_HZ_MIN) / 25;
        wf_cursor = c < 4 ? 4 : c > 86 ? 86 : c;
    }
    wf_from = from;
    go(SC_WF);
}

static void txhz_auto(void)
{
    qso_t q = qso_get();
    cfg.tx_hz = 0;
    menu_dirty = true;
    uint16_t f = rx_free_hz(q.active ? q.parity : (int)((utc_slot() + 1) & 1));
    if (!f) {
        f = 1500u;
    }
    qso_set_hz(f);
    char t[COLS + 1];
    snprintf(t, sizeof t, "TX freq auto: %u Hz", f);
    toast(t);
}

static bool ok_swallow; /* OK acts on release; not after a long press or when it stopped tuning */

/* text being typed or a question asked somewhere: OK held and # do not leave it */
static bool typing(void)
{
    return edit_pos >= 0 || clk_edit >= 0 || fm_store >= 0 || fm_del_ask || hf_entry[0] || fm_entry[0] ||
           (log_add && la_editing);
}

static void on_key(const key_ev_t *e)
{
    radio_status_t rs = radio_status();
    if (cfg.uart_log && e->kind != KE_TURN) {
        static const char *const kind[] = {"press", "long", "release"};
        console_printf("K key %s %s screen %s\r\n", key_name((key_id_t)e->key), kind[e->kind % 3u], ui_screen_name());
    }
    /* Side key 1 held: calibrate now (or when our TX lets it). Side key 2 does nothing. PTT only ever stops: the
     * tune signal, a transmission on the air and a message waiting for its slot (TX off), from any screen. It never
     * starts anything. */
    if (apps_running() == APP_FM && (e->key == K_PTT || e->key == K_SIDE1 || e->key == K_SIDE2)) {
        /* FM: PTT talks on the selected VFO (from any screen), side key 1 held opens the squelch (monitor), side
         * key 2 sets the squelch (Settings > FM, on Squelch) */
        if (e->key == K_SIDE2) {
            if (e->kind == KE_PRESS && scr != SC_MENU) {
                quick_menu(0); /* on Squelch */
            }
            return;
        }
        if (e->kind == KE_PRESS || e->kind == KE_RELEASE) {
            bool down = e->kind == KE_PRESS;
            if (e->key == K_PTT) {
                fm_ptt_key(down);
            } else {
                fm_monitor(down);
            }
        }
        return;
    }
    if (e->key == K_SIDE1 && e->kind == KE_LONG) {
        if (apps_running() == APP_CW) {
            radio_cw_calibrate();
            toast("Calibrating the receiver");
        } else if (!ftx_app(apps_running())) {
            toast("Calibration: FT8, FT4, CW only");
        } else if (band_dial(cfg.band) < QRG_TX_MIN_HZ) {
            toast("No calibration below 18 MHz");
        } else {
            if (rs.state != RS_CAL) {
                radio_calibrate();
            }
            toast("Calibrating");
        }
        return;
    }
    if (e->key == K_SIDE2 && e->kind == KE_PRESS && !hf_app()) {
        slot_toggle();
        return;
    }
    if (e->key == K_SIDE1 || e->key == K_SIDE2) {
        return;
    }
    if (e->key == K_PTT) {
        if (e->kind == KE_PRESS) {
            if (radio_tune_left_ms() >= 0) {
                radio_tune(false);
            } else if (rs.state == RS_TX || qso_get().tx_enabled || radio_tx_pending()) {
                if (cfg.uart_log) {
                    console_printf("K halt by PTT\r\n");
                }
                qso_halt();
                toast("TX off");
            }
        }
        return;
    }
    /* tuning: any key stops it */
    if (radio_tune_left_ms() >= 0) {
        if (e->kind == KE_PRESS || e->kind == KE_TURN) {
            radio_tune(false);
            if (e->key == K_MENU) {
                ok_swallow = true;
            }
        }
        return;
    }
    /* OK (MENU): a short press acts when released, a long one opens or closes the menu */
    key_ev_t ev = *e;
    if (e->key == K_MENU) {
        if (e->kind == KE_PRESS) {
            ok_swallow = false;
            return;
        }
        if (e->kind == KE_LONG) {
            ok_swallow = true;
            if (scr == SC_MENU && edit_pos < 0) {
                leave_menu();
            } else if (scr != SC_MENU && !typing()) {
                quick_menu(0);
            }
            return;
        }
        if (e->kind == KE_RELEASE) {
            if (ok_swallow) {
                return;
            }
            ev.kind = KE_PRESS; /* a click */
        }
    } else if (e->kind == KE_RELEASE || e->kind == KE_LONG) {
        return;
    }
    e = &ev;
    if (scr == SC_MENU && edit_pos >= 0) {
        edit_key(e);
        return;
    }
    if (e->key == K_HASH) {
        if (scr == SC_HELP) {
            go(help_from);
        } else if (scr != SC_ABOUT && !typing()) {
            help_from = scr;
            go(SC_HELP);
        }
        return;
    }
    int d = e->key == K_KNOB ? e->value : e->key == K_UP ? -1 : e->key == K_DOWN ? 1 : 0;
    switch (scr) {
    case SC_RX:
        if (d) {
            list_move(d);
        } else if (e->key == K_MENU) {
            if (sel >= 0) {
                reply_selected();
            } else {
                quick_menu(0); /* nothing selected: the FT8 / FT4 settings */
            }
        } else if (e->key == K_RIGHT && sel >= 0) {
            if (rx_msg_get(lines[sel].seq, &detail)) {
                go(SC_DETAIL);
            }
        } else if (e->key == K_LEFT) {
            go(SC_QSO);
        } else if (e->key == K_STAR && !rx_only_toast()) {
            qso_call_cq();
            toast("Calling CQ");
        } else if (e->key == K_0) {
            lfilter = (list_filter_t)((lfilter + 1) % LF_COUNT);
            sel = -1;
            sel_seq = UINT32_MAX;
        } else if (e->key == K_ABC) {
            int b = band_step(cfg.band, 1);
            radio_set_band(b);
            char t[COLS + 1];
            uint32_t dial = band_dial(b);
            snprintf(t, sizeof t, "Band %s %lu.%03lu MHz", band_name(b), (unsigned long)(dial / 1000000u),
                     (unsigned long)(dial / 1000u % 1000u));
            toast(t);
        } else if (e->key == K_BACK) {
            if (sel >= 0) {
                sel = -1;
                sel_seq = UINT32_MAX;
            } else {
                go(SC_HOME); /* FT8 keeps running */
            }
        } else if (e->key == K_1) {
            wf_open(SC_RX);
        } else if (e->key == K_3) {
            txhz_auto();
        }
        break;
    case SC_WF:
        if (e->key == K_KNOB || e->key == K_UP || e->key == K_DOWN) {
            int s = e->key == K_KNOB ? e->value : (e->key == K_UP ? 4 : -4);
            wf_cursor += s;
            if (wf_cursor < 4) {
                wf_cursor = 4;
            }
            if (wf_cursor > 86) {
                wf_cursor = 86;
            }
        } else if (e->key == K_MENU) {
            cfg.tx_hz = (uint16_t)(RX_HZ_MIN + (unsigned)wf_cursor * 25u);
            qso_set_hz(cfg.tx_hz);
            menu_dirty = true;
        } else if (e->key == K_LEFT || e->key == K_BACK) {
            go(wf_from);
        }
        break;
    case SC_QSO:
        if (d) {
            qso_t q = qso_get();
            int st = q.step + d;
            if (st < 1) {
                st = 6;
            }
            if (st > 6) {
                st = 1;
            }
            qso_pick((uint8_t)st);
        } else if (e->key == K_MENU) {
            if (qso_get().tx_enabled || !rx_only_toast()) {
                qso_toggle_tx();
            }
        } else if (e->key == K_BACK || e->key == K_LEFT) {
            go(SC_RX);
        } else if (e->key == K_1) {
            wf_open(SC_QSO);
        } else if (e->key == K_3) {
            txhz_auto();
        }
        break;
    case SC_DETAIL:
        if (e->key == K_MENU) {
            if (rx_only_toast()) {
                go(SC_RX);
            } else if (qso_reply(&detail)) {
                go(SC_RX);
                toast("Reply queued");
                sel = -1;
                sel_seq = UINT32_MAX;
            } else {
                go(SC_RX);
                toast("Cannot reply to this one");
            }
        } else if (e->key == K_BACK || e->key == K_LEFT) {
            go(SC_RX);
        }
        break;
    case SC_MENU: {
        int n;
        const uint8_t *l = menu_list(&n);
        if (d) {
            menu_pos = (menu_pos + n + (d < 0 ? -1 : 1)) % n;
            menu_sel = l[menu_pos];
        } else if (e->key == K_MENU) {
            if (menu_sel == MI_CALL || menu_sel == MI_GRID) {
                edit_start();
            } else if (custom_of(menu_sel) >= 0) {
                snprintf(qrg_buf, sizeof qrg_buf, "%05lu",
                         (unsigned long)(band_dial(BAND_QRG + custom_of(menu_sel)) / 1000u % 100000u));
                edit_start();
            } else if (menu_sel == MI_QRG) {
                menu_goto(ML_CUSTOM, 0);
            } else if (menu_sel == MI_FT8) {
                menu_goto(ML_FT8, 0);
            } else if (menu_sel == MI_CW) {
                menu_goto(ML_CW, 0);
            } else if (menu_sel == MI_FM) {
                menu_goto(ML_FM, 0);
            } else if (menu_sel == MI_DISP) {
                menu_goto(ML_GEN, 0);
            } else if (menu_sel == MI_ADV) {
                menu_goto(ML_ADV, 0);
            } else if (menu_sel == MI_CLOCK) {
                clk_sel = 0;
                clk_edit = -1;
                go(SC_CLOCK);
            } else if (menu_sel == MI_ABOUT) {
                about_from = SC_MENU;
                go(SC_ABOUT);
            } else if (menu_sel == MI_TUNE) {
                radio_tune(true);
            } else {
                menu_change(menu_sel, 1);
            }
        } else if (e->key == K_RIGHT) {
            menu_change(menu_sel, 1);
        } else if (e->key == K_LEFT) {
            menu_change(menu_sel, -1);
        } else if (e->key == K_BACK) {
            if (menu_back >= 0 && menu_lvl == quick_level()) {
                leave_menu(); /* a mode's settings opened from its screen: back there */
            } else if (menu_lvl != ML_MAIN) {
                int from = menu_lvl, up = menus[from].parent;
                menu_goto(up, list_index(menus[up].items, menus[up].n, menus[from].opener));
            } else {
                leave_menu();
            }
        }
        break;
    }
    case SC_CLOCK:
        clk_key(e, d);
        break;
    case SC_LOG:
    case SC_LOGD:
        log_key(e, d);
        break;
    case SC_STATUS:
        if (e->key == K_MENU) {
            radio_calibrate();
        } else if (e->key == K_BACK || e->key == K_VM) {
            go(SC_RX);
            return; /* V/M: back to the list, not into Status again below */
        }
        break;
    case SC_HELP:
        if (e->key == K_BACK) {
            go(help_from);
        }
        break;
    case SC_ABOUT:
        if (e->key == K_BACK || e->key == K_MENU) {
            go(about_from);
        }
        break;
    case SC_HOME:
        home_key(e, d);
        break;
    case SC_HFRX:
        hfrx_key(e);
        break;
    case SC_WSPR:
        wspr_key(e);
        break;
    case SC_FM:
        fm_key(e);
        break;
    }
    /* V/M: status, from the screens that are not editing */
    if (e->key == K_VM && scr != SC_MENU && scr != SC_STATUS && scr != SC_CLOCK && scr != SC_HOME && scr != SC_FM) {
        go(SC_STATUS);
    }
}

static void draw(void)
{
    if (scr != scr_drawn) {
        lcd_fill(0, CH, LCD_W, LCD_H - CH, C_BLACK);
        row_invalidate_all();
    }
    header();
    switch (scr) {
    case SC_RX:
        screen_rx();
        break;
    case SC_WF:
        screen_wf();
        break;
    case SC_QSO:
        screen_qso();
        break;
    case SC_DETAIL:
        screen_detail();
        break;
    case SC_MENU:
        screen_menu();
        break;
    case SC_STATUS:
        screen_status();
        break;
    case SC_HELP:
        screen_help();
        break;
    case SC_ABOUT:
        screen_about();
        break;
    case SC_CLOCK:
        screen_clock();
        break;
    case SC_LOG:
        screen_log();
        break;
    case SC_LOGD:
        screen_logd();
        break;
    case SC_HOME:
        screen_home();
        break;
    case SC_HFRX:
        screen_hfrx();
        break;
    case SC_WSPR:
        screen_wspr();
        break;
    case SC_FM:
        screen_fm();
        break;
    }
    txbar();
    scr_drawn = scr;
}

volatile bool ui_hold; /* debug: no drawing */

/* ---- the console's app requests (ui_open_app), carried out here as Home + OK would ---- */
#define APP_REQ_NONE (-1)
#define APP_REQ_BUSY (-3) /* taken by the UI task, being carried out (not an app_id_t, not UI_APP_HOME) */
_Static_assert(APP_REQ_BUSY != UI_APP_HOME && APP_REQ_NONE != UI_APP_HOME, "app request values");
static volatile int app_req = APP_REQ_NONE;

static void open_requested(void)
{
    taskENTER_CRITICAL();
    int a = app_req;
    if (a != APP_REQ_NONE) {
        app_req = APP_REQ_BUSY;
    }
    taskEXIT_CRITICAL();
    if (a == APP_REQ_NONE || a == APP_REQ_BUSY) {
        return; /* withdrawn by ui_open_app's time-out */
    }
    if (scr == SC_MENU) {
        leave_menu(); /* its changes saved, as BACK would */
    }
    home_ask = -1;
    if (a == UI_APP_HOME) {
        go(SC_HOME);
    } else {
        if (app_info[a].mode) {
            ui_run_app(a); /* the old app stops */
        }
        home_open(a);
    }
    app_req = APP_REQ_NONE;
}

bool ui_open_app(int id)
{
    if (id != UI_APP_HOME && (id < 0 || id >= APP_COUNT || !app_info[id].ready)) {
        return false;
    }
    app_req = id;
    for (int i = 0; i < 300 && app_req != APP_REQ_NONE; i++) { /* leaving WSPR waits for its decode: up to 30 s */
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    /* not taken in time: withdrawn, so it does not happen later behind the caller's back (one being carried out
     * goes on) */
    taskENTER_CRITICAL();
    bool done = app_req == APP_REQ_NONE;
    if (app_req == id) {
        app_req = APP_REQ_NONE;
    }
    taskEXIT_CRITICAL();
    return done;
}

static void ui_task(void *arg)
{
    (void)arg;
    lcd_init(C_HEAD);
    lcd_backlight(cfg.backlight);
    splash();
    vTaskDelay(pdMS_TO_TICKS(2500));
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    row_invalidate_all();
    radio_speaker_ready(); /* nothing runs at start: Home, the apps start from it */
    for (;;) {
        gps_poll();
        state_poll();
        if (band_save >= 0 && cfg.band == band_save) {
            band_save = -1;
            settings_save();
        }
        if (app_req != APP_REQ_NONE) {
            open_requested();
        }
        key_ev_t e;
        if (keys_get(&e, 100)) {
            on_key(&e);
            while (keys_get(&e, 0)) {
                on_key(&e);
            }
        }
        if (!ui_hold) {
            draw();
        }
    }
}

const char *ui_screen_name(void)
{
    static const char *const n[] = {"rx",     "waterfall", "qso",   "detail", "menu", "status",
                                    "help",   "about",     "clock", "log",    "log-qso", "home", "hf",   "wspr", "fm"};
    _Static_assert(sizeof n / sizeof n[0] == SC_FM + 1, "a name for every screen");
    return (unsigned)scr < sizeof n / sizeof n[0] ? n[scr] : "?";
}

/* The settings level shown (the console's `info`, for the quick menu test): "main", "ft8", ...; "-" off the menu */
const char *ui_menu_name(void)
{
    static const char *const n[] = {"main", "custom", "ft8", "cw", "general", "advanced", "fm"};
    _Static_assert(sizeof n / sizeof n[0] == ML_COUNT, "a name for every level");
    return scr == SC_MENU && (unsigned)menu_lvl < ML_COUNT ? n[menu_lvl] : "-";
}

const char *ui_app_name(void) { return apps_running() >= 0 ? app_info[apps_running()].label : "-"; }

/* The app "Switch to X?" asks about (console names: spaces as _), or "-" */
const char *ui_ask_name(void) { return home_ask >= 0 ? app_info[home_ask].label : "-"; }

void ui_start(void)
{
    xTaskCreate(ui_task, "ui", 768, NULL, PRIO_UI, NULL);
}
