/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* GUI: 240 x 320, 8x16 text = 30 x 20 cells. Rows are cached and drawn only when
 * they change; the waterfall is drawn when a new line arrives. */
#include "ui_int.h"

const uint16_t pal[16] = {
    RGB(0, 0, 0),      RGB(0, 0, 40),     RGB(0, 0, 80),     RGB(0, 20, 120),  RGB(0, 50, 160),  RGB(0, 90, 190),
    RGB(0, 130, 210),  RGB(0, 170, 200),  RGB(40, 200, 160), RGB(100, 220, 100), RGB(170, 230, 40), RGB(230, 230, 0),
    RGB(255, 190, 0),  RGB(255, 130, 0),  RGB(255, 60, 0),   RGB(255, 255, 255),
};

screen_t scr = SC_HOME, scr_drawn = (screen_t)-1;

/* ---- row cache ---- */
ui_row_t rc[ROWS];
/* the chips a row shows (chip_row), NULL when text took it: a help screen's empty row 19 then the app's chips again */
static const chip_t *chip_last[ROWS];
static int chip_last_n[ROWS];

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
    chip_last[r] = NULL;
}

void row_seg(int r, const char *s, uint16_t fg, uint16_t bg, int seg0, int segn, uint16_t segfg)
{
    row_any(r, s, fg, bg, seg0, segn, segfg, false);
}

/* Text row with a key name (columns k0..k0+kn-1) drawn as a key chip. */
static void row_key(int r, const char *s, uint16_t fg, uint16_t bg, int k0, int kn)
{
    row_any(r, s, fg, bg, k0, kn, C_BLACK, true);
}

void row(int r, const char *s, uint16_t fg, uint16_t bg) { row_seg(r, s, fg, bg, 0, 0, 0); }

/* Row owned by graphics: mark it so text redraws it later. */
void row_gfx(int r) { rc[r].valid = false; }

void rowf(int r, uint16_t fg, uint16_t bg, const char *fmt, ...)
{
    char b[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    row(r, b, fg, bg);
}

/* An app screen's title (row 1), or the toast over it */
void title_row(const char *fmt, ...)
{
    if (toast_on()) {
        row(1, toast_text, C_CY, C_DARK);
        return;
    }
    char b[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    row(1, b, C_YELLOW, C_DARK);
}

/* Double-size text over rows r and r+1, from x (the caller draws it only when it changed) */
void big_text(int r, uint16_t x, const char *t, uint16_t fg)
{
    row_gfx(r);
    row_gfx(r + 1);
    lcd_fill(0, (uint16_t)(r * CH), LCD_W, 2 * CH, C_BLACK);
    lcd_text(x, (uint16_t)(r * CH), t, fg, C_BLACK, 2);
    rc[r].valid = rc[r + 1].valid = true;
}

/* A signal bar METER_W pixels wide at y, h high: v from lo (empty) to hi (full) in colour c, the rest dark grey */
void meter_bar(uint16_t y, uint16_t h, int v, int lo, int hi, uint16_t c)
{
    int w = v <= lo ? 0 : v >= hi ? METER_W : (v - lo) * METER_W / (hi - lo);
    lcd_fill(METER_X, y, (uint16_t)w, h, c);
    lcd_fill((uint16_t)(METER_X + w), y, (uint16_t)(METER_W - w), h, C_DGRAY);
}


/* ---- pieces ---- */
static void header(void)
{
    char clk[10]; /* "hh:mm:ssZ": UTC */
    utc_hms(utc_ms(), clk);
    strcat(clk, "Z");
    char t[COLS + 1];
    const ui_app_t *ua = ui_app(apps_running());
    if (ua) {
        ua->title(t, sizeof t);
    } else {
        snprintf(t, sizeof t, "Home"); /* nothing runs */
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

void sig_text(char *b, size_t n, uint8_t dbuv)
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
uint16_t sig_colour(uint8_t dbuv)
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
void waterfall(uint16_t y0, int lines, int lh, int agg, int cursor, bool force, int lo, int nch)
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

void axis(int r, int rec_ch, int tx_ch)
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


/* One line of key chips at row r. */
void chip_row(int r, const chip_t *c, int n)
{
    if (rc[r].valid && chip_last[r] == c && chip_last_n[r] == n) {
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
    chip_last[r] = c;
    chip_last_n[r] = n;
    rc[r].t[0] = '\1'; /* no text row matches it: row() draws over the chips */
    rc[r].valid = true;
}

/* The two key lines at the bottom (rows 18 and 19). */
void chips2(const chip_t *a, int na, const chip_t *b, int nb)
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
    const ui_app_t *ua = ui_app(apps_running());
    if (ua && ua->txbar && ua->txbar(r)) {
        return;
    }
    if (tune_left >= 0) {
        snprintf(b, sizeof b, "TUNE %lds  any key stops", (long)((tune_left + 999) / 1000));
        row(r, b, C_WHITE, C_RED);
    } else if (rs.state == RS_TX) {
        /* the message ends 13.1 s (FT4 5.5 s) into the slot */
        int32_t left = ((rx_ft4() ? 5540 : 13140) - (int32_t)(utc_ms() % RX_SLOT_MS) + 999) / 1000;
        char cnt[8];
        snprintf(cnt, sizeof cnt, " %ds", (int)(left < 0 ? 0 : left > 99 ? 99 : left));
        /* a long message (compound calls) gives way to the countdown */
        if (hint) {
            snprintf(b, sizeof b, "PTT  stops TX ;%s left", cnt);
            row_key(r, b, C_WHITE, C_RED, 0, 3);
        } else {
            snprintf(b, sizeof b, "TX %.*s%s", COLS - 3 - (int)strlen(cnt), rs.tx_text, cnt);
            row(r, b, C_WHITE, C_RED);
        }
    } else if (rs.state == RS_CAL) {
        row(r, "Calibrating frequency", C_BLACK, C_CY);
    } else if (q.active && q.tx_enabled) {
        uint32_t w = ftxradio_tx_wait_ms(q.parity);
        char when[12];
        if (w == 0) {
            snprintf(when, sizeof when, "now");
        } else {
            snprintf(when, sizeof when, "in %lus", (unsigned long)((w + 999u) / 1000u));
        }
        if (hint) {
            snprintf(b, sizeof b, "PTT  stops TX ; TX %s", when);
        } else if (q.cq) {
            snprintf(b, sizeof b, "CQ %s, %u Hz", when, q.hz);
        } else {
            snprintf(b, sizeof b, "%s msg %u %s", q.dx, q.step, when);
        }
        if (hint) {
            row_key(r, b, C_BLACK, C_YELLOW, 0, 3);
        } else {
            row(r, b, C_BLACK, C_YELLOW);
        }
    } else if (!ua) {
        row(r, "Nothing runs: open an app", C_GRAY, C_DGRAY);
    } else {
        ua->idle(r);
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
void step_text(uint32_t hz, char *b, size_t n)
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
static const char *const menu_names[MI_COUNT] = {
    [MI_CALL] = "Callsign",
    [MI_GRID] = "Locator",
    [MI_BAND] = "Frequency",
    [MI_QRG] = "Custom freqs",
    [MI_POWER] = "TX power",
    [MI_FT8] = "FT8 / FT4",
    [MI_DISP] = "General",
    [MI_FTRX] = "Receiver",
    [MI_CLOCK] = "Clock",
    [MI_ABOUT] = "About",
    [MI_TXHZ] = "TX freq",
    [MI_CQ] = "CQ type",
    [MI_PICK] = "Pick caller",
    [MI_AUTOCQ] = "After QSO",
    [MI_TOT] = "Idle stop",
    [MI_AUTOSEQ] = "Auto reply",
    [MI_CAL] = "Calibration",
    [MI_SIG] = "Signal",
    [MI_LIGHT] = "Brightness",
    [MI_BATT] = "Battery",
    [MI_UART] = "Console log",
    [MI_TUNE] = "Tune signal",
    [MI_GPS] = "GPS",
    [MI_CQSLOT] = "CQ slot",
    [MI_AGC] = "RX gain",
    [MI_RX] = "Chip pref.",
    [MI_DRIFT] = "Drift fix",
    [MI_REGION] = "Region",
    [MI_CUST1] = "Custom 1",
    [MI_CUST2] = "Custom 2",
    [MI_CUST3] = "Custom 3",
    [MI_CUST4] = "Custom 4",
    [MI_CW] = "CW",
    [MI_CWPITCH] = "Pitch",
    [MI_CWFILT] = "Filter",
    [MI_CWWPM] = "Speed",
    [MI_CWWEIGHT] = "Weight",
    [MI_CWKEYER] = "Keyer",
    [MI_CWSIDE] = "Sidetone",
    [MI_FM] = "FM",
    [MI_FMSQL] = "Squelch",
    [MI_FMSHIFT] = "Shift",
    [MI_FMTTX] = "Sub-tone TX",
    [MI_FMTRX] = "Sub-tone RX",
    [MI_FMWIDE] = "Width",
    [MI_FMSTEP] = "Step",
    [MI_FMMIC] = "Mic gain",
    [MI_CWTOT] = "TOT",
    [MI_FMTOT] = "TOT",
    [MI_START] = "Start app",
    [MI_CWSWAP] = "Paddle swap",
    [MI_CWMSG] = "Messages",
    [MI_CWMSG1] = "1",
    [MI_CWMSG2] = "2",
    [MI_CWMSG3] = "3",
    [MI_CWMSG4] = "4",
    [MI_FMVA] = "VFO A",
    [MI_FMVB] = "VFO B",
};
/* One line under the title for the selected item: what it does (30 columns). */
static const char *const menu_hints[MI_COUNT] = {
    [MI_CALL] = " Your callsign (sent on air)",
    [MI_GRID] = " Your 4-char locator (JO90)",
    [MI_BAND] = " Band preset or Custom 1-4",
    [MI_QRG] = " Your own dial frequencies",
    [MI_POWER] = " TX power, all modes",
    [MI_FT8] = " Frequency, CQ, replies",
    [MI_DISP] = " Start, clock, GPS, display",
    [MI_FTRX] = " Chip, calibration, gain",
    [MI_CLOCK] = " Set the time by hand (UTC)",
    [MI_ABOUT] = " Version, license, credits",
    [MI_TXHZ] = " Our offset above the dial, Hz",
    [MI_CQ] = " What your CQ call says",
    [MI_PICK] = " Who to answer when many call",
    [MI_AUTOCQ] = " What to do when a QSO ends",
    [MI_TOT] = " TX off after this idle time",
    [MI_AUTOSEQ] = " Send the next message itself",
    [MI_CAL] = " Hold side key 1 to calibrate",
    [MI_SIG] = " Signal level: dBm or S units",
    [MI_LIGHT] = " Display brightness",
    [MI_BATT] = " Top line: percent or voltage",
    [MI_UART] = " Decodes on the cable console",
    [MI_TUNE] = " Steady carrier, 30 s at most",
    [MI_GPS] = " Clock (and locator) from GPS",
    [MI_CQSLOT] = " Your CQ's slot; side key 2",
    [MI_AGC] = " Chip's AGC, or ours per slot",
    [MI_RX] = " Which chip receives (HF)",
    [MI_DRIFT] = " Si4732 drift out, in decoder",
    [MI_REGION] = " Band plan: where TX is legal",
    [MI_CUST1] = " Dial, kHz; * clears",
    [MI_CUST2] = " Dial, kHz; * clears",
    [MI_CUST3] = " Dial, kHz; * clears",
    [MI_CUST4] = " Dial, kHz; * clears",
    [MI_CW] = " Keyer, messages, filter",
    [MI_CWPITCH] = " Tone a station is heard at",
    [MI_CWFILT] = " Receive filter; waterfall too",
    [MI_CWWPM] = " Keyer speed, words a minute",
    [MI_CWWEIGHT] = " Dit length, 50 % standard",
    [MI_CWKEYER] = " Off: cable console stays on",
    [MI_CWSIDE] = " Your key heard while sending",
    [MI_FM] = " VFO A and B, mic gain, TOT",
    [MI_FMSQL] = " 0 open .. 9 strong only",
    [MI_FMSHIFT] = " Repeater offset",
    [MI_FMTTX] = " CTCSS/DCS sent while talking",
    [MI_FMTRX] = " Squelch opens only with it",
    [MI_FMWIDE] = " Channel width",
    [MI_FMSTEP] = " Knob step",
    [MI_FMMIC] = " Microphone level 1-9",
    [MI_CWTOT] = " Longest single transmission",
    [MI_FMTOT] = " Longest single transmission",
    [MI_START] = " App opened at power-on",
    [MI_CWSWAP] = " Dit and dah contacts swapped",
    [MI_CWMSG] = " What side key 2 sends",
    [MI_CWMSG1] = " Side key 2 in CW sends them",
    [MI_CWMSG2] = " Side key 2 in CW sends them",
    [MI_CWMSG3] = " Side key 2 in CW sends them",
    [MI_CWMSG4] = " Side key 2 in CW sends them",
    [MI_FMVA] = " VFO A: squelch, tones, shift",
    [MI_FMVB] = " VFO B: squelch, tones, shift",
};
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
static int menu_back = -1; /* a mode's settings opened from its screen (quick_menu): BACK goes back there */
/* Menu levels: the essentials, then a group per app (and General); a group may hold one more level. */
static const uint8_t menu_main[] = {MI_CALL, MI_GRID, MI_REGION, MI_POWER, MI_FT8, MI_CW, MI_FM, MI_DISP, MI_ABOUT};
static const uint8_t menu_fm[] = {MI_FMVA, MI_FMVB, MI_FMMIC, MI_FMTOT};
static const uint8_t menu_fmvfo[] = {MI_FMSQL, MI_FMSHIFT, MI_FMTTX, MI_FMTRX, MI_FMWIDE, MI_FMSTEP}; /* VFO A and B */
static const uint8_t menu_cw[] = {MI_CWWPM,   MI_CWKEYER, MI_CWSWAP,  MI_CWWEIGHT, MI_CWSIDE,
                                  MI_CWMSG,   MI_CWFILT,  MI_CWPITCH, MI_CWTOT};
static const uint8_t menu_cwmsg[] = {MI_CWMSG1, MI_CWMSG2, MI_CWMSG3, MI_CWMSG4};
static const uint8_t menu_custom[] = {MI_CUST1, MI_CUST2, MI_CUST3, MI_CUST4};
static const uint8_t menu_ft8[] = {MI_BAND,   MI_QRG,  MI_TXHZ,    MI_CQ,  MI_CQSLOT,
                                   MI_PICK,   MI_AUTOCQ, MI_AUTOSEQ, MI_TOT, MI_FTRX};
static const uint8_t menu_ftrx[] = {MI_RX, MI_CAL, MI_DRIFT, MI_AGC}; /* FT8 / FT4 > Receiver */
static const uint8_t menu_gen[] = {MI_START, MI_CLOCK, MI_GPS, MI_LIGHT, MI_BATT, MI_SIG, MI_TUNE, MI_UART};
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
    {menu_ftrx, sizeof menu_ftrx, ML_FT8, MI_FTRX, " FT8 / FT4 > Receiver"},
    {menu_fm, sizeof menu_fm, ML_MAIN, MI_FM, " Settings > FM"},
    {menu_fmvfo, sizeof menu_fmvfo, ML_FM, MI_FMVA, " Settings > FM > VFO A"},
    {menu_fmvfo, sizeof menu_fmvfo, ML_FM, MI_FMVB, " Settings > FM > VFO B"},
    {menu_cwmsg, sizeof menu_cwmsg, ML_CW, MI_CWMSG, " Settings > CW > Messages"},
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
int band_save = -1;      /* save the settings once the radio has taken this band */
static int shown_band(void) { return menu_band >= 0 ? menu_band : cfg.band; }
static uint32_t shown_dial(void) { return band_dial(shown_band()); }
static int custom_of(int item) { return item >= MI_CUST1 && item <= MI_CUST4 ? item - MI_CUST1 : -1; }
static int edit_pos = -1; /* text edit cursor (callsign / grid / Custom kHz), -1 not editing */
/* RAM2 (PocketFox runs only with 224 KB, src/platform/mem.h): editor state, zeroed at start */
static tedit_t menu_te UI_RAM2; /* that field's editor (textedit.h: the same keys as every text field) */
static const char call_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/";
static const char grid_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

static const uint8_t *menu_list(int *n)
{
    *n = menus[menu_lvl].n;
    return menus[menu_lvl].items;
}

/* the level an item opens, or -1 */
static int sub_level(int item)
{
    for (int l = 0; l < ML_COUNT; l++) {
        if (l != ML_MAIN && menus[l].opener == item) {
            return l;
        }
    }
    return -1;
}

static void menu_goto(int lvl, int pos)
{
    if (lvl == ML_FMA || lvl == ML_FMB) {
        ui_fm_menu_vfo(lvl - ML_FMA); /* the items there set that VFO */
    }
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
        char f[14];
        snprintf(b, n, "%s %s", band_name(shown_band()), freq_mhz(shown_dial(), 3, f, sizeof f));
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
    case MI_CWFILT:
    case MI_CWWPM:
    case MI_CWWEIGHT:
        ui_cw_item_value(i, b, n);
        break;
    case MI_CWKEYER:
        snprintf(b, n, "%s", cw_keyer_names[cfg.cw_keyer % CWK_TYPES]);
        break;
    case MI_CWSIDE:
        snprintf(b, n, cfg.sidetone ? "%u of 5" : "Off", cfg.sidetone);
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
        ui_fm_item_value(i, b, n);
        break;
    case MI_QRG:
    case MI_FT8:
    case MI_CW:
    case MI_FM:
    case MI_DISP:
    case MI_FTRX:
    case MI_CWMSG:
    case MI_FMVA:
    case MI_FMVB:
        snprintf(b, n, ">");
        break;
    case MI_CWSWAP:
        snprintf(b, n, "%s", cfg.cw_swap ? "swapped" : "normal");
        break;
    case MI_START: {
        static const char *const st[START_TYPES] = {"Home", "Last app", "FT8", "FT4", "CW", "FM", "HF receiver"};
        snprintf(b, n, "%s", st[cfg.start_app < START_TYPES ? cfg.start_app : 0]);
        break;
    }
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
        snprintf(b, n, "%u %%", light_pct());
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

/* The menu items that are a choice from a list (setdesc.c: the same values as the console's `set`) */
static const struct {
    uint8_t item;
    const char *key;
} menu_choices[] = {
    {MI_POWER, "power"},  {MI_CQ, "cq"},     {MI_CQSLOT, "cqslot"},     {MI_PICK, "pick"},    {MI_AUTOCQ, "autocq"},
    {MI_TOT, "tot"},      {MI_AUTOSEQ, "autoseq"}, {MI_CAL, "calauto"}, {MI_AGC, "agc"},      {MI_RX, "rx"},
    {MI_DRIFT, "drift"},  {MI_REGION, "region"},   {MI_CWKEYER, "cwkeyer"}, {MI_CWTOT, "cwtot"}, {MI_FMTOT, "fmtot"},
    {MI_CWSIDE, "sidetone"}, {MI_SIG, "signal"},   {MI_GPS, "gps"},     {MI_LIGHT, "light"},  {MI_BATT, "bat"},
    {MI_UART, "uart"},    {MI_CWSWAP, "cwswap"}, {MI_START, "start"},
};

static const setdesc_t *menu_choice(int i)
{
    for (int j = 0; j < (int)(sizeof menu_choices / sizeof menu_choices[0]); j++) {
        if (menu_choices[j].item == i) {
            return setdesc_find(menu_choices[j].key);
        }
    }
    return NULL;
}

static void menu_change(int i, int d)
{
    const setdesc_t *sd = menu_choice(i);
    if (sd) {
        setdesc_step(sd, d);
        if (i == MI_CQSLOT && cfg.cq_slot) {
            qso_set_parity(cfg.cq_slot - 1); /* a CQ being called moves now */
        } else if (i == MI_LIGHT) {
            lcd_backlight(light_pct());
        }
        menu_dirty = true;
        return;
    }
    switch (i) {
    case MI_BAND:
        menu_band = band_step(shown_band(), d);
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
    case MI_CWPITCH:
    case MI_CWFILT:
    case MI_CWWPM:
    case MI_CWWEIGHT:
        ui_cw_item_change(i, d);
        break;
    case MI_FMSQL:
    case MI_FMSHIFT:
    case MI_FMTTX:
    case MI_FMTRX:
    case MI_FMWIDE:
    case MI_FMSTEP:
    case MI_FMMIC:
        ui_fm_item_change(i, d);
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
bool tedit_key(tedit_t *t, const key_ev_t *e)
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

/* Custom c not used any more: never the one in use (or chosen) */
static void custom_clear(int c)
{
    if (shown_band() == BAND_QRG + c || !radio_set_custom(c, 0, false)) {
        toast("In use: choose another first");
    } else {
        menu_dirty = true;
    }
}

static void edit_start(void)
{
    size_t cap;
    const char *set;
    char *s = edit_buf(menu_sel, &cap, &set);
    /* text: the cursor after it, to add or delete; a frequency (fixed digits): on its first digit, to overwrite */
    tedit_start(&menu_te, s, cap, set, custom_of(menu_sel) >= 0 ? 0 : cap);
    menu_te.fixed = custom_of(menu_sel) >= 0; /* kHz: five digits in place, * moves back */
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
            if (khz == 0) {
                custom_clear(c);
            } else if (!radio_set_custom(c, (uint32_t)khz * 1000u, false)) {
                toast("1800-30000 kHz"); /* as the console's `set custom`: refused, not moved to the edge */
            } else {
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
static const chip_t ch_menu2c[] = {{"OK", "Edit"}, {"*", "Clear"}, {"BACK", "Back"}}; /* on a Custom frequency */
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
char toast_text[COLS + 1];
static TickType_t toast_until;

void toast(const char *t)
{
    snprintf(toast_text, sizeof toast_text, " %s", t);
    toast_until = xTaskGetTickCount() + pdMS_TO_TICKS(2500);
}

bool toast_on(void) { return toast_text[0] && (int32_t)(toast_until - xTaskGetTickCount()) > 0; }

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
    char f[14];
    rowf(10, C_WHITE, C_BLACK, " freq     %s", freq_mhz(rf, 6, f, sizeof f));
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
        row(2, " 1.8-30 MHz; 00000: not used", C_GRAY, C_BLACK);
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
        } else if (i >= MI_CWMSG1 && i <= MI_CWMSG4) {
            char t[64];
            ui_cw_msg_text(i - MI_CWMSG1, t, sizeof t); /* the whole row: the message as it is sent */
            rowf(3 + r, s ? C_CY : C_WHITE, bg, " %s %s", menu_names[i], t);
        } else {
            rowf(3 + r, s ? C_CY : C_WHITE, bg, " %-12s %s", menu_names[i], v);
        }
    }
    if (edit_pos >= 0) {
        CHIPS(ch_edit1, ch_edit2);
    } else if (c >= 0) {
        CHIPS(ch_menu1, ch_menu2c);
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

static void clk_begin(void)
{
    uint64_t now = utc_ms();
    int y, m, d;
    if (utc_date_known()) {
        utc_civil((int32_t)(now / 86400000u), &y, &m, &d);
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
    /* from 2021: the clock counts a date as known only after 2020-09-13 (utc_set) */
    if (h > 23 || mi > 59 || se > 59 || y < 2021 || !utc_date_ok(y, mo, d)) {
        return false;
    }
    uint64_t ms = ((uint64_t)h * 3600u + (uint64_t)mi * 60u + (uint64_t)se) * 1000u;
    if (clk_date_edited) {
        ms += (uint64_t)utc_days(y, mo, d) * 86400000u;
    } /* else the time alone: utc_set_manual keeps today's date (the digits shown may be from before midnight) */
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
        utc_civil((int32_t)(utc_ms() / 86400000u), &y, &m, &d);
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


/* ---- QSO log (menu, QSO log): the list newest first, one QSO in full, deleting the whole log ----
 * Read from flash for every redraw (qlog_get scans the ring), so it redraws only when something changed. */
static int log_n, log_sel, log_top; /* QSOs held; the selected and the top row, 0 = the newest */
static bool log_confirm, log_dirty, log_del_one;
static bool log_add; /* the form for a QSO by hand is open (log_add_open) */
static void screen_log_add(void);
#define LOG_ROWS 14 /* list rows 3..16 */

static screen_t log_from = SC_MENU; /* where BACK goes from the list */

static uint32_t log_seq; /* qlog_last_seq() when log_n was counted */

/* A QSO logged meanwhile (FT8 runs on): counted in, and the selection kept on the same QSO (rows are numbered from
 * the newest). */
static void log_follow(void)
{
    if (qlog_last_seq() == log_seq) {
        return;
    }
    log_seq = qlog_last_seq();
    int n = (int)qlog_count(), more = n - log_n;
    log_n = n;
    if (more > 0 && n > more) { /* there were QSOs before: the selected one moved down by the new ones */
        log_sel += more;
        log_top += more;
    }
    log_sel = log_sel >= log_n ? log_n - 1 : log_sel;
    log_sel = log_sel < 0 ? 0 : log_sel;
    log_top = log_top > log_sel ? log_sel : log_top;
    log_dirty = true;
}

static void log_open(screen_t from)
{
    log_from = from;
    log_seq = qlog_last_seq();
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
    utc_civil((int32_t)(t / 86400u), &y, &m, &dd);
    snprintf(d, 11, "%04d-%02d-%02d", y, m, dd);
    utc_hms((uint64_t)t * 1000u, hm);
}

static void screen_log(void)
{
    if (!log_add && !log_confirm && !log_del_one) {
        log_follow();
    }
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
    if (!log_del_one) {
        log_follow();
    }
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
    char f[14];
    rowf(7, C_WHITE, C_BLACK, " Band     %s  %s MHz", band_of(q.dial), freq_mhz(q.dial, 3, f, sizeof f));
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
    const ui_app_t *ua = ui_app(apps_running());
    uint32_t hz = ua ? ua->hz() : band_dial(cfg.band);
    la_mode = ua ? ua->log_mode : rx_ft4() ? QLOG_FT4 : QLOG_FT8;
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
        if (strlen(la_time) != 12 || sscanf(la_time, "%4d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi) != 5 ||
            !utc_date_ok(y, mo, d) || h > 23 || mi > 59) {
            toast("UTC: YYYY MM DD hh mm");
            la_sel = LA_TIME;
            return false;
        }
        t = (uint32_t)utc_days(y, mo, d) * 86400u + (uint32_t)(h * 3600 + mi * 60);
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
    if (khz < QLOG_KHZ_MIN || khz > QLOG_KHZ_MAX) {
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
    if (la_grid[0] && !locator_norm(la_grid)) {
        toast("Locator: like JO90 or JO90AB");
        la_sel = LA_GRID;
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
            if (log_sel < log_top) { /* the list, back from here, shows it */
                log_top = log_sel;
            } else if (log_sel >= log_top + LOG_ROWS) {
                log_top = log_sel - LOG_ROWS + 1;
            }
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
            char f[14];
            rowf(3 + k, C_GRAY, C_BLACK, " %-8s %6s   --", band_name(b), dial ? freq_mhz(dial, 3, f, sizeof f) : "unused");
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
    default:
        break;
    }
    const char *title = names[help_from];
    const ui_app_t *ua = ui_app(apps_running());
    if (ua && ua->help && help_from == ua->screen) { /* the app's own screen */
        h = ua->help, n = ua->nhelp, title = ua->name;
    }
    rowf(1, C_YELLOW, C_DARK, " Keys: %s screen", title);
    int r = 2;
    for (int i = 0; i < n; i++) {
        rowf(r++, C_WHITE, C_BLACK, " %-7s %s", h[i].key, h[i].what);
    }
    row(r++, " Everywhere", C_CY, C_BLACK);
    for (int i = 0; i < (int)(sizeof help_all / sizeof help_all[0]); i++) {
        bool own = ua && ua->side_help && !strcmp(help_all[i].key, "Side1/2"); /* the app's own side keys */
        rowf(r++, C_WHITE, C_BLACK, " %-7s %s", help_all[i].key, own ? ua->side_help : help_all[i].what);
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
    center(234, "Weak signal and POTA / SOTA", C_WHITE, C_HEAD, 1);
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
static screen_t status_from = SC_RX; /* the screen V/M opened Status from: BACK returns there */
static const chip_t ch_home1[] = {{"knob", "Choose"}, {"OK", "Open"}};
static const chip_t ch_home2[] = {{"1-9", "Open that tile"}};
static const chip_t ch_ask[] = {{"OK", "Switch"}, {"BACK", "Stay"}};

/* Settings: three sliders; Log: a page of lines; About: an "i" in a frame. 40 x 30 at (x, y). */
/* a small waterfall (FT8, FT4, WSPR): three stations, each a trace of tone steps going down; lv the step pattern
 * (levels 0..top), hop the pixels per level, tw the trace's width */
static void icon_wf(uint16_t x, uint16_t y, const uint8_t *lv, int n, int top, int hop, int tw, bool grey)
{
    static const uint16_t col[3] = {C_YELLOW, C_LGREEN, C_CY};
    static const uint8_t x0[3] = {3, 15, 28};
    lcd_fill(x, (uint16_t)(y + 2), 40, 28, grey ? C_DARK : RGB(0, 20, 110));
    int rh = 26 / n;
    for (int s = 0; s < 3; s++) {
        int span = top * hop + tw, base = x0[s] + (s == 2 && x0[s] + span > 40 ? 40 - span - x0[s] : 0);
        for (int k = 0; k < n; k++) {
            int lvl = lv[(k + s * 3) % n];
            lcd_fill((uint16_t)(x + base + lvl * hop), (uint16_t)(y + 3 + k * rh), (uint16_t)tw, (uint16_t)(rh - 1),
                     grey ? C_GRAY : col[s]);
        }
    }
}

/* a 1 pixel line (Bresenham) */
static void icon_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        lcd_fill((uint16_t)x0, (uint16_t)y0, 1, 1, c);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * e;
        if (e2 >= dy) {
            e += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            e += dx;
            y0 += sy;
        }
    }
}

static void home_icon(uint16_t x, uint16_t y, int app, uint16_t fg, uint16_t bg)
{
    bool grey = fg == C_GRAY; /* an app not in this version */
    if (app == APP_FT8) {
        static const uint8_t lv[] = {3, 1, 4, 0, 6, 5, 2}; /* a Costas array: FT8's sync tones */
        icon_wf(x, y, lv, 7, 6, 1, 3, grey);
    } else if (app == APP_FT4) {
        static const uint8_t lv[] = {0, 1, 3, 2, 1, 3};
        icon_wf(x, y, lv, 6, 3, 2, 4, grey);
    } else if (app == APP_WSPR) {
        static const uint8_t lv[] = {3, 1, 0, 2, 0, 1, 3, 2, 0};
        icon_wf(x, y, lv, 9, 3, 1, 1, grey);
    } else if (app == APP_CW) { /* CQ: "-.-." over "--.-" */
        static const uint8_t el[2][4] = {{9, 3, 9, 3}, {9, 9, 3, 9}};
        for (int r = 0; r < 2; r++) {
            int w = -2;
            for (int i = 0; i < 4; i++) {
                w += el[r][i] + 2;
            }
            int cx = x + (40 - w) / 2;
            for (int i = 0; i < 4; i++) {
                lcd_fill((uint16_t)cx, (uint16_t)(y + 7 + r * 11), el[r][i], 6, fg);
                cx += el[r][i] + 2;
            }
        }
    } else if (app == APP_FM) { /* a handheld: antenna, body, display, speaker, PTT */
        lcd_fill((uint16_t)(x + 14), y, 3, 9, fg);
        lcd_fill((uint16_t)(x + 12), (uint16_t)(y + 8), 17, 22, fg);
        lcd_fill((uint16_t)(x + 14), (uint16_t)(y + 10), 13, 18, bg);
        lcd_fill((uint16_t)(x + 15), (uint16_t)(y + 11), 11, 5, C_CY);
        for (int k = 0; k < 4; k++) {
            lcd_fill((uint16_t)(x + 16), (uint16_t)(y + 18 + k * 2 + (k > 1)), 9, 1, fg);
        }
        lcd_fill((uint16_t)(x + 10), (uint16_t)(y + 12), 2, 6, fg);
        lcd_fill((uint16_t)(x + 25), (uint16_t)(y + 5), 2, 3, fg); /* the knob */
    } else if (app == APP_HFRX) { /* a hexbeam seen from above: six spreaders, two bands of wire, open at the front
                                   * (the gap between the driven element and the reflector, it is a yagi) */
        static const int8_t hx[6][2] = {{16, 0}, {8, 14}, {-8, 14}, {-16, 0}, {-8, -14}, {8, -14}};
        int cx = x + 20, cy = y + 15;
        uint16_t wire = grey ? C_GRAY : C_CY;
        for (int k = 0; k < 6; k++) {
            int n = (k + 1) % 6;
            icon_line(cx, cy, cx + hx[k][0], cy + hx[k][1], fg);
            if (k == 1) {
                continue; /* the open side */
            }
            icon_line(cx + hx[k][0], cy + hx[k][1], cx + hx[n][0], cy + hx[n][1], wire);
            icon_line(cx + hx[k][0] * 5 / 8, cy + hx[k][1] * 5 / 8, cx + hx[n][0] * 5 / 8, cy + hx[n][1] * 5 / 8, wire);
        }
        lcd_fill((uint16_t)(cx - 1), (uint16_t)(cy - 1), 3, 3, fg); /* the hub */
    } else if (app == APP_LOG) {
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

/* the frequency of the app that runs, for its Home tile (its green strip) */
static uint32_t run_hz(void)
{
    const ui_app_t *ua = ui_app(apps_running());
    return ua ? ua->hz() : band_dial(cfg.band);
}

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
    /* an icon over its name, the same place in every tile (the running app's strip under them) */
    const char *name = a == APP_HFRX ? "HF RX" : ai->label;
    home_icon((uint16_t)(cx - 20), (uint16_t)(y + 6), a, fg, bg);
    lcd_text((uint16_t)(cx - strlen(name) * CW / 2u), (uint16_t)(y + 39), name, fg, bg, 1);
    /* the key that opens it (1-9), small in the top left corner */
    char k[2] = {(char)('1' + cell), 0};
    lcd_text((uint16_t)(x + 3), (uint16_t)(y + 3), k, C_CY, bg, 1);
    if (a == apps_running()) {
        /* running: a green strip with what it does (FT8: the dial) */
        char t[14];
        freq_mhz(run_hz(), 3, t, sizeof t); /* not padded: centred */
        bool tx = radio_status().state == RS_TX;
        lcd_fill((uint16_t)(x + 2), (uint16_t)(y + h - 20), (uint16_t)(w - 4), 18, tx ? C_TXDARK : RGB(0, 110, 0));
        lcd_text((uint16_t)(cx - strlen(t) * CW / 2u), (uint16_t)(y + h - 19), t, C_WHITE,
                 tx ? C_TXDARK : RGB(0, 110, 0), 1);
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

/* The apps' last state into the settings (saved a little later: state_poll) */
static TickType_t state_at; /* when it last changed, 0: saved */

void ui_state_changed(void) { state_at = xTaskGetTickCount() | 1u; }

static void state_keep(void)
{
    const app_ops_t *o = app_ops(apps_running());
    if (o && o->keep && o->keep()) {
        ui_state_changed();
    }
}

/* Saved 5 s after the last change (tuning with the knob is not a flash write per step), never while keyed */
static void state_poll(void)
{
    /* the paddle has the console's pins while the CW app runs with a keyer chosen */
    const app_ops_t *o = app_ops(apps_running());
    bool paddle = o && o->paddle && o->paddle();
    if (paddle != console_pins_lent()) {
        console_lend_pins(paddle);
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
    const app_ops_t *o = app_ops(was);
    if (o && o->stop) {
        o->stop();
    }
    rx_wf_floor_band(0, 0); /* the whole band; the CW screen narrows it to its window */
    o = app_ops(now);
    if (o && o->start) {
        o->start();
    } else {
        radio_mode(RM_IDLE);
    }
    if (now >= 0 && cfg.start_app == START_LAST && cfg.last_app != now + 1) {
        cfg.last_app = (uint8_t)(now + 1); /* saved only when power-on opens the last app: no flash write else */
        settings_save();
    }
}

static void home_open(int a);

/* Power-on (cfg.start_app): Home, or an app opened as from its tile */
static void start_app(void)
{
    static const int8_t id[START_TYPES] = {-1, -1, APP_FT8, APP_FT4, APP_CW, APP_FM, APP_HFRX};
    int a = cfg.start_app == START_LAST ? cfg.last_app - 1 : cfg.start_app < START_TYPES ? id[cfg.start_app] : -1;
    if (a >= 0 && a < APP_COUNT && app_info[a].mode && app_info[a].ready) {
        home_open(a);
    }
}

/* Open the app on a Home tile. */
static void home_open(int a)
{
    switch (apps_open(a)) {
    case APPS_NOT_READY:
        toast("Not in this version");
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
    if (ui_app(a)) {
        go(ui_app(a)->screen);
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
        if (home_grid[c] >= 0) { /* an empty place: nothing */
            home_sel = c;
            home_open(home_grid[c]);
        }
    }
}

/* ---- keys ---- */
void go(screen_t s)
{
    if (s != scr) {
        /* typing ends with its screen (V/M, the console's `app`, a switch): no state left that keeps typing() true
         * and so # and OK long dead everywhere */
        clk_edit = -1;
        ui_fm_reset();
        ui_hfrx_reset();
        la_editing = false;
    }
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
    const ui_app_t *ua = ui_app(apps_running());
    if (ua && ua->menu == ML_FM) {
        return ML_FMA + (cfg.fm.active & 1); /* the FM screen: the settings of the VFO in use */
    }
    return ua ? ua->menu : ML_MAIN;
}

/* OK long anywhere (OK on the CW and FM screens): those settings, BACK returns to this screen */
void quick_menu(int pos)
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

/* ---- FT8 / FT4: what ui.c does for them (ui_app_t) ---- */
static uint32_t ftx_hz(void) { return band_dial(cfg.band); }

/* 13 columns: "FT4 C1 28.180" (the mode, so FT4 is told apart; the frequency says the band) */
static void ftx_title(char *t, size_t n, const char *m)
{
    char f[14];
    freq_mhz(band_dial(cfg.band), 3, f, sizeof f);
    if (band_custom(cfg.band)) {
        snprintf(t, n, "%s C%d %6s", m, cfg.band - BAND_QRG + 1, f);
    } else {
        snprintf(t, n, "%s %6s", m, f);
    }
}

static void ft8_title(char *t, size_t n) { ftx_title(t, n, "FT8"); }
static void ft4_title(char *t, size_t n) { ftx_title(t, n, "FT4"); }

static void ftx_idle(int r)
{
    radio_status_t rs = radio_status();
    qso_t q = qso_get();
    if (q.active && !q.done) {
        rowf(r, C_GRAY, C_DGRAY, "TX off (%s, msg %u)", q.cq ? "CQ" : q.dx, q.step);
    } else if (rs.err) {
        rowf(r, C_LRED, C_DGRAY, "%s", rs.err);
    } else {
        row(r, "TX off", C_GRAY, C_DGRAY);
    }
}

/* Side key 1 held: calibrate now (or when our TX lets it); side key 2: the CQ slot */
static bool ftx_side(const key_ev_t *e)
{
    if (e->key == K_SIDE1 && e->kind == KE_LONG) {
        if (band_dial(cfg.band) < QRG_TX_MIN_HZ) {
            toast("No calibration below 18 MHz");
        } else {
            if (radio_status().state != RS_CAL) {
                radio_calibrate();
            }
            toast("Calibrating");
        }
        return true;
    }
    return false;
}

const ui_app_t ui_ft8 = {.screen = SC_RX, .name = "Receive", .menu = ML_FT8, .log_mode = QLOG_FT8, .hz = ftx_hz,
                         .title = ft8_title, .idle = ftx_idle, .side = ftx_side};
const ui_app_t ui_ft4 = {.screen = SC_RX, .name = "Receive", .menu = ML_FT8, .log_mode = QLOG_FT4, .hz = ftx_hz,
                         .title = ft4_title, .idle = ftx_idle, .side = ftx_side};

const ui_app_t *ui_app(int id)
{
    static const ui_app_t *const all[APP_COUNT] = {
        [APP_FT8] = &ui_ft8, [APP_FT4] = &ui_ft4, [APP_WSPR] = &ui_wspr,
        [APP_HFRX] = &ui_hfrx, [APP_CW] = &ui_cw, [APP_FM] = &ui_fm,
    };
    return id >= 0 && id < APP_COUNT ? all[id] : NULL;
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
    return edit_pos >= 0 || clk_edit >= 0 || ui_fm_typing() || ui_hfrx_typing() ||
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
    const ui_app_t *ua = ui_app(apps_running());
    if (ua && ua->side && ua->side(e)) {
        return;
    }
    if (e->key == K_SIDE1 && e->kind == KE_LONG) {
        toast("Calibration: FT8/FT4/CW only");
        return;
    }
    if (e->key == K_SIDE2 && e->kind == KE_PRESS) {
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
    if (e->key == K_HASH && (scr == SC_HELP || !typing())) { /* typing: the screen's (a frequency's point) */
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
            char f[14];
            snprintf(t, sizeof t, "Band %s %s MHz", band_name(b), freq_mhz(dial, 3, f, sizeof f));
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
            } else if (sub_level(menu_sel) >= 0) {
                menu_goto(sub_level(menu_sel), 0);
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
        } else if (e->key == K_STAR && custom_of(menu_sel) >= 0) {
            custom_clear(custom_of(menu_sel));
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
            go(status_from);
            return; /* V/M: back where it came from, not into Status again below */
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
        ui_hfrx_key(e);
        break;
    case SC_WSPR:
        ui_wspr_key(e);
        break;
    case SC_FM:
        ui_fm_key(e);
        break;
    }
    /* V/M: status, from the screens that are not editing */
    if (e->key == K_VM && scr != SC_MENU && scr != SC_STATUS && scr != SC_CLOCK && scr != SC_HOME && scr != SC_FM) {
        status_from = scr == SC_HELP ? help_from : scr;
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
        ui_hfrx_screen();
        break;
    case SC_WSPR:
        ui_wspr_screen();
        break;
    case SC_FM:
        ui_fm_screen();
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
    lcd_backlight(light_pct());
    splash();
    vTaskDelay(pdMS_TO_TICKS(2500));
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    row_invalidate_all();
    radio_speaker_ready(); /* nothing runs at start: Home, the apps start from it (or the one cfg.start_app names) */
    start_app();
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
    static const char *const n[] = {"main", "custom", "ft8", "cw", "general", "receiver", "fm", "fm-a", "fm-b", "cw-messages"};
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
