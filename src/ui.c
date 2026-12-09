/* GUI (mock-up v3, docs/mockup.png): 240 x 320, 8x16 text = 30 x 20 cells. Rows are cached and drawn only when
 * they change; the waterfall is drawn when a new line arrives. */
#include "ui.h"
#include "app.h"
#include "keys.h"
#include "lcd.h"
#include "qso.h"
#include "radio.h"
#include "rx.h"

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

typedef enum { SC_RX = 0, SC_WF, SC_QSO, SC_DETAIL, SC_MENU, SC_STATUS, SC_HELP } screen_t;

static const uint16_t pal[16] = {
    RGB(0, 0, 0),      RGB(0, 0, 40),     RGB(0, 0, 80),     RGB(0, 20, 120),  RGB(0, 50, 160),  RGB(0, 90, 190),
    RGB(0, 130, 210),  RGB(0, 170, 200),  RGB(40, 200, 160), RGB(100, 220, 100), RGB(170, 230, 40), RGB(230, 230, 0),
    RGB(255, 190, 0),  RGB(255, 130, 0),  RGB(255, 60, 0),   RGB(255, 255, 255),
};

static screen_t scr = SC_RX, scr_drawn = (screen_t)-1;

/* ---- row cache ---- */
static struct {
    char t[COLS + 1];
    uint16_t fg, bg;
    bool valid;
} rc[ROWS];

static void row_invalidate_all(void)
{
    for (int i = 0; i < ROWS; i++) {
        rc[i].valid = false;
    }
}

/* Text row, padded to the full width. */
static void row(int r, const char *s, uint16_t fg, uint16_t bg)
{
    char t[COLS + 1];
    size_t n = strlen(s);
    if (n > COLS) {
        n = COLS;
    }
    memcpy(t, s, n);
    memset(t + n, ' ', COLS - n);
    t[COLS] = 0;
    if (rc[r].valid && rc[r].fg == fg && rc[r].bg == bg && !memcmp(rc[r].t, t, COLS)) {
        return;
    }
    lcd_text(0, (uint16_t)(r * CH), t, fg, bg, 1);
    memcpy(rc[r].t, t, COLS + 1);
    rc[r].fg = fg;
    rc[r].bg = bg;
    rc[r].valid = true;
}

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

/* ---- pieces ---- */
static void header(void)
{
    char clk[9];
    utc_hms(utc_ms(), clk);
    const band_t *b = &bands[cfg.band];
    char t[COLS + 1];
    snprintf(t, sizeof t, "%s %2lu.%03lu USB", b->name, (unsigned long)(b->dial / 1000000u),
             (unsigned long)(b->dial / 1000u % 1000u));
    /* one text row, then the TX tag and the clock over it in their colours: drawn as segments */
    static char last[48];
    static uint16_t last_clk_col;
    static bool last_tx;
    bool tx = radio_status().state == RS_TX;
    uint16_t cc = utc_valid() ? C_LGREEN : C_YELLOW;
    char full[48];
    snprintf(full, sizeof full, "%-16s%-6s%s", t, tx ? "TX" : "", clk);
    if (rc[0].valid && !strcmp(last, full) && last_clk_col == cc && last_tx == tx) {
        return;
    }
    char seg[COLS + 1];
    snprintf(seg, sizeof seg, "%-16s", t);
    lcd_text(0, 0, seg, C_WHITE, C_HEAD, 1);
    lcd_text(16 * CW, 0, tx ? "TX" : "  ", C_WHITE, tx ? C_RED : C_HEAD, 1);
    lcd_text(18 * CW, 0, "    ", C_WHITE, C_HEAD, 1);
    lcd_text(22 * CW, 0, clk, cc, C_HEAD, 1);
    strcpy(last, full);
    last_clk_col = cc;
    last_tx = tx;
    rc[0].valid = true;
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

/* Waterfall: `lines` screen lines of `lh` px from y0, each the max of `agg` history lines, newest on top. */
static void waterfall(uint16_t y0, int lines, int lh, int agg, int cursor, bool force)
{
    static uint32_t drawn_n[2];
    static int drawn_cursor[2] = {-2, -2};
    int id = agg > 1 ? 0 : 1;
    uint32_t n = rx_wf_count();
    uint32_t newest = n ? n - 1u : 0u;
    /* aggregated lines move every `agg` history lines */
    uint32_t top = newest / (uint32_t)agg;
    if (!force && drawn_n[id] == top + 1u && drawn_cursor[id] == cursor) {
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
        for (uint32_t c = 0; c < RX_WF_CH; c++) {
            uint16_t col = any ? pal[mx[c]] : C_BLACK;
            for (int x = chx((int)c); x < chx((int)c + 1); x++) {
                px[x] = col;
            }
        }
        for (int x = 235; x < (int)LCD_W; x++) {
            px[x] = C_BLACK;
        }
        if (cursor >= 0) {
            px[chx(cursor)] = C_WHITE;
        }
        lcd_begin(0, (uint16_t)(y0 + l * lh), LCD_W, (uint16_t)lh);
        for (int k = 0; k < lh; k++) {
            lcd_pixels(px, LCD_W);
        }
        lcd_end();
    }
    drawn_n[id] = top + 1u;
    drawn_cursor[id] = cursor;
}

static int hz_ch(uint16_t hz) { return hz < RX_HZ_MIN ? 0 : (int)((hz - RX_HZ_MIN) / 25u); }

static void axis(int r, int rec_ch, int tx_ch)
{
    static int last_rec = -9, last_tx = -9;
    if (rc[r].valid && rec_ch == last_rec && tx_ch == last_tx) {
        return;
    }
    uint16_t y = (uint16_t)(r * CH);
    lcd_text(0, y, " 200   800  1400  2000  2500 ", C_GRAY, C_BLACK, 1);
    lcd_fill(0, y, LCD_W, 3, C_BLACK);
    if (rec_ch >= 0) {
        lcd_fill((uint16_t)chx(rec_ch), y, (uint16_t)(chx(rec_ch + 2) - chx(rec_ch)), 3, C_CY);
    }
    if (tx_ch >= 0) {
        lcd_fill((uint16_t)chx(tx_ch), y, (uint16_t)(chx(tx_ch + 2) - chx(tx_ch)), 3, C_RED);
    }
    last_rec = rec_ch;
    last_tx = tx_ch;
    rc[r].valid = true;
}

typedef struct {
    const char *key, *label;
} chip_t;

static void chips(const chip_t *c, int n)
{
    static const chip_t *last;
    static int last_n;
    if (rc[19].valid && last == c && last_n == n) {
        return;
    }
    uint16_t y = 19 * CH;
    lcd_fill(0, y, LCD_W, CH, C_DARK);
    uint16_t x = 2;
    for (int i = 0; i < n; i++) {
        uint16_t w = (uint16_t)(strlen(c[i].key) * CW + 4u);
        lcd_fill(x, (uint16_t)(y + 1), w, CH - 2, C_CHIP);
        lcd_text((uint16_t)(x + 2), y, c[i].key, C_BLACK, C_CHIP, 1);
        x = (uint16_t)(x + w + 3u);
        x = lcd_text(x, y, c[i].label, C_WHITE, C_DARK, 1);
        x = (uint16_t)(x + 9u);
    }
    last = c;
    last_n = n;
    rc[19].valid = true;
}

static const char *parity_name(int p) { return p ? "2nd" : "1st"; }

static void txbar(void)
{
    radio_status_t rs = radio_status();
    qso_t q = qso_get();
    char b[48];
    if (rs.state == RS_TX) {
        int32_t left = 13 - (int32_t)(utc_ms() % RX_SLOT_MS) / 1000;
        snprintf(b, sizeof b, " TX %s %lds", rs.tx_text, (long)(left < 0 ? 0 : left));
        row(18, b, C_WHITE, C_RED);
    } else if (rs.state == RS_CAL) {
        row(18, " Calibrating (BK -> Si)", C_BLACK, C_CY);
    } else if (q.active && q.tx_enabled) {
        if (q.cq) {
            snprintf(b, sizeof b, " CQ armed %s  %u Hz", parity_name(q.parity), q.hz);
        } else {
            snprintf(b, sizeof b, " TX next %s  %u Hz  Tx%u", parity_name(q.parity), q.hz, q.step);
        }
        row(18, b, C_BLACK, C_YELLOW);
    } else if (q.active && !q.done) {
        snprintf(b, sizeof b, " TX off  %s Tx%u", q.cq ? "CQ" : q.dx, q.step);
        row(18, b, C_GRAY, C_DGRAY);
    } else if (rs.err) {
        snprintf(b, sizeof b, " %s", rs.err);
        row(18, b, C_LRED, C_DGRAY);
    } else {
        row(18, " TX off", C_GRAY, C_DGRAY);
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

static void build_lines(void)
{
    uint32_t n = rx_msg_count();
    uint32_t first = n > RX_MSGS ? n - RX_MSGS : 0u;
    static line_t tmp[RX_MSGS * 2];
    int k = 0;
    int32_t last_slot = INT32_MIN;
    rx_msg_t m;
    for (uint32_t s = first; s < n; s++) {
        if (!rx_msg_get(s, &m)) {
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
                rowf(r, C_GRAY, C_BLACK, "--- listening %s", utc_valid() ? "" : "(time not set)");
            } else {
                row(r, "", C_WHITE, C_BLACK);
            }
            continue;
        }
        if (lines[li].seq == UINT32_MAX) {
            char hms[9];
            utc_hms((uint64_t)lines[li].slot * RX_SLOT_MS, hms);
            rowf(r, C_GRAY, C_BLACK, "--- %s ------------------", hms);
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

/* ---- grid distance ---- */
static bool grid_ll(const char *g, float *lat, float *lon)
{
    if (strlen(g) < 4 || g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R') {
        return false;
    }
    *lon = (float)(g[0] - 'A') * 20.0f - 180.0f + (float)(g[2] - '0') * 2.0f + 1.0f;
    *lat = (float)(g[1] - 'A') * 10.0f - 90.0f + (float)(g[3] - '0') * 1.0f + 0.5f;
    return true;
}

static bool grid_dist(const char *a, const char *b, int *km, int *az)
{
    float la1, lo1, la2, lo2;
    if (!grid_ll(a, &la1, &lo1) || !grid_ll(b, &la2, &lo2)) {
        return false;
    }
    const float d2r = 3.14159265f / 180.0f;
    la1 *= d2r;
    lo1 *= d2r;
    la2 *= d2r;
    lo2 *= d2r;
    float c = sinf(la1) * sinf(la2) + cosf(la1) * cosf(la2) * cosf(lo2 - lo1);
    c = c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c;
    *km = (int)(6371.0f * acosf(c) + 0.5f);
    float y = sinf(lo2 - lo1) * cosf(la2), x = cosf(la1) * sinf(la2) - sinf(la1) * cosf(la2) * cosf(lo2 - lo1);
    int z = (int)(atan2f(y, x) / d2r + 360.5f) % 360;
    *az = z;
    return true;
}

/* ---- menu ---- */
typedef enum {
    MI_BAND, MI_CALL, MI_GRID, MI_POWER, MI_TXHZ, MI_CQ, MI_AUTOSEQ, MI_CAL, MI_TIME, MI_LIGHT, MI_UART, MI_SAVE,
    MI_COUNT
} menu_item_t;
static const char *const menu_names[MI_COUNT] = {"Band", "Callsign", "Grid", "TX power", "TX freq", "CQ type",
                                                 "Auto seq", "Calibration", "Time", "Backlight", "Debug UART",
                                                 "Save now"};
static int menu_sel;
static bool menu_dirty;
static int edit_pos = -1; /* text edit cursor (callsign / grid), -1 not editing */
static const char call_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/";
static const char grid_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

static void menu_value(int i, char *b, size_t n)
{
    switch (i) {
    case MI_BAND:
        snprintf(b, n, "%s %lu.%03lu", bands[cfg.band].name, (unsigned long)(bands[cfg.band].dial / 1000000u),
                 (unsigned long)(bands[cfg.band].dial / 1000u % 1000u));
        break;
    case MI_CALL:
        snprintf(b, n, "%s", cfg.call);
        break;
    case MI_GRID:
        snprintf(b, n, "%s", cfg.grid);
        break;
    case MI_POWER:
        snprintf(b, n, "%s", power_names[cfg.power]);
        break;
    case MI_TXHZ:
        if (cfg.tx_hz) {
            snprintf(b, n, "%u Hz", cfg.tx_hz);
        } else {
            snprintf(b, n, "auto (free)");
        }
        break;
    case MI_CQ:
        snprintf(b, n, "%s", cq_names[cfg.cq_type]);
        break;
    case MI_AUTOSEQ:
        snprintf(b, n, "%s", cfg.auto_seq ? "on" : "off");
        break;
    case MI_CAL:
        snprintf(b, n, "%s", cfg.cal_auto ? "auto" : "manual");
        break;
    case MI_TIME:
        snprintf(b, n, "%s", cfg.time_auto ? "from decodes" : "manual");
        break;
    case MI_LIGHT:
        snprintf(b, n, "%s", cfg.backlight ? "on" : "off");
        break;
    case MI_UART:
        snprintf(b, n, "%s", cfg.uart_log ? "on" : "off");
        break;
    case MI_SAVE:
        snprintf(b, n, "%s", menu_dirty ? "unsaved" : "saved");
        break;
    default:
        b[0] = 0;
    }
}

static void menu_change(int i, int d)
{
    switch (i) {
    case MI_BAND:
        radio_set_band((cfg.band + NBANDS + d) % NBANDS);
        break;
    case MI_POWER:
        cfg.power = (uint8_t)((cfg.power + PWR_LEVELS + d) % PWR_LEVELS);
        break;
    case MI_TXHZ: {
        int hz = cfg.tx_hz ? cfg.tx_hz : 0;
        hz += d * 25;
        if (hz < 300) {
            hz = d > 0 ? 300 : 0;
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
    case MI_AUTOSEQ:
        cfg.auto_seq ^= 1u;
        break;
    case MI_CAL:
        cfg.cal_auto ^= 1u;
        break;
    case MI_TIME:
        cfg.time_auto ^= 1u;
        break;
    case MI_LIGHT:
        cfg.backlight ^= 1u;
        lcd_backlight(cfg.backlight);
        break;
    case MI_UART:
        cfg.uart_log ^= 1u;
        break;
    default:
        return;
    }
    menu_dirty = true;
}

static char *edit_buf(int i, size_t *cap, const char **set)
{
    if (i == MI_CALL) {
        *cap = 10;
        *set = call_chars;
        return cfg.call;
    }
    *cap = 6;
    *set = grid_chars;
    return cfg.grid;
}

static void edit_key(const key_ev_t *e)
{
    size_t cap;
    const char *set;
    char *s = edit_buf(menu_sel, &cap, &set);
    size_t len = strlen(s);
    int d = 0;
    if (e->key == K_KNOB) {
        d = e->value;
    } else if (e->key == K_UP) {
        d = 1;
    } else if (e->key == K_DOWN) {
        d = -1;
    }
    if (d) {
        while ((size_t)edit_pos >= len) {
            s[len++] = ' ';
            s[len] = 0;
        }
        const char *p = strchr(set, s[edit_pos]);
        int k = p ? (int)(p - set) : 0;
        int n = (int)strlen(set);
        k = (k + n + d) % n;
        s[edit_pos] = set[k];
    } else if (e->key == K_RIGHT && (size_t)edit_pos + 1u < cap) {
        edit_pos++;
    } else if (e->key == K_LEFT && edit_pos > 0) {
        edit_pos--;
    } else if (e->key == K_MENU || e->key == K_BACK) {
        /* trim spaces */
        size_t w = 0;
        for (size_t r = 0; s[r]; r++) {
            if (s[r] != ' ') {
                s[w++] = s[r];
            }
        }
        s[w] = 0;
        edit_pos = -1;
        menu_dirty = true;
    }
}

/* ---- screens ---- */
static const chip_t ch_rx[] = {{"OK", "Open"}, {"*", "CQ"}, {"#", "Help"}};
static const chip_t ch_tx[] = {{"BACK", "Halt TX"}, {"#", "Help"}};
static const chip_t ch_wf[] = {{"OK", "Set TX freq"}, {"LT", "List"}};
static const chip_t ch_qso[] = {{"OK", "Send"}, {"PTT", "TX on"}, {"BACK", "Back"}};
static const chip_t ch_qso_on[] = {{"BACK", "Halt"}, {"1-6", "Pick"}, {"#", "Help"}};
static const chip_t ch_det[] = {{"OK", "Reply"}, {"BACK", "List"}};
static const chip_t ch_menu[] = {{"OK", "Edit"}, {"BACK", "Exit"}};
static const chip_t ch_edit[] = {{"UD", "Char"}, {"LR", "Move"}, {"OK", "Done"}};
static const chip_t ch_stat[] = {{"OK", "Calibrate"}, {"BACK", "Exit"}};
static const chip_t ch_help[] = {{"BACK", "Close"}};

static int wf_cursor = 52; /* channel */

static void screen_rx(void)
{
    rx_stat_t s = rx_stats();
    radio_status_t rs = radio_status();
    qso_t q = qso_get();
    char cal[12];
    if (bandcal[cfg.band].valid) {
        snprintf(cal, sizeof cal, "CAL%+dHz", bandcal[cfg.band].hz);
    } else {
        snprintf(cal, sizeof cal, "CAL --");
    }
    if (rs.state == RS_TX || (q.active && !q.cq && q.dx[0])) {
        char r2[8] = "--";
        if (q.have_rcvd) {
            snprintf(r2, sizeof r2, "%+d", q.rpt_rcvd);
        }
        rowf(1, C_YELLOW, C_BLACK, "QSO %s  Tx%u  rpt %+d/%s", q.dx, q.step, q.rpt_sent, r2);
    } else {
        rowf(1, C_GRAY, C_BLACK, "%s DT%+.1f dec %u/%u", cal, (double)s.dt_med_ms / 1000.0, s.last_dec,
             s.last_cands);
    }
    progress(2);
    waterfall(3 * CH, 24, 2, 4, -1, scr_drawn != SC_RX);
    int tx_ch = q.active && q.tx_enabled ? hz_ch(q.hz) : -1;
    uint16_t fr = rx_free_hz(q.active ? q.parity : (utc_slot() + 1) & 1);
    axis(6, fr ? hz_ch(fr) : -1, tx_ch);
    draw_list(7, 11);
    chips(rs.state == RS_TX ? ch_tx : ch_rx, rs.state == RS_TX ? 2 : 3);
}

static void screen_wf(void)
{
    qso_t q = qso_get();
    uint16_t fr = rx_free_hz(q.active ? q.parity : (utc_slot() + 1) & 1);
    rowf(1, C_GRAY, C_BLACK, "cursor %u Hz  free: %u", RX_HZ_MIN + (unsigned)wf_cursor * 25u, fr);
    waterfall(2 * CH, 104, 2, 1, wf_cursor, scr_drawn != SC_WF);
    for (int r = 2; r < 15; r++) {
        row_gfx(r);
    }
    int tx_ch = cfg.tx_hz ? hz_ch(cfg.tx_hz) : (q.active ? hz_ch(q.hz) : -1);
    axis(15, fr ? hz_ch(fr) : -1, tx_ch);
    char hms[9];
    utc_hms(utc_ms(), hms);
    rowf(16, C_GRAY, C_BLACK, "%s now, 16 s shown", hms);
    row(17, "", C_WHITE, C_BLACK);
    chips(ch_wf, 2);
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
        rowf(2 + i, cur ? C_YELLOW : (usable ? C_WHITE : C_GRAY), bg, "%cTx%d %s", cur ? '>' : ' ', i,
             usable ? t : "-");
    }
    row(9, "", C_WHITE, C_BLACK);
    char rpt[24];
    if (q.have_rcvd) {
        snprintf(rpt, sizeof rpt, "sent %+d  rcvd %+d", q.rpt_sent, q.rpt_rcvd);
    } else {
        snprintf(rpt, sizeof rpt, "sent %+d  rcvd --", q.rpt_sent);
    }
    rowf(10, C_WHITE, C_BLACK, " report   %s", q.dx[0] ? rpt : "-");
    rowf(11, C_WHITE, C_BLACK, " TX freq  %u Hz %s", q.hz, cfg.tx_hz ? "(hold)" : "(auto)");
    rowf(12, C_WHITE, C_BLACK, " slot     %s (%s)", parity_name(q.parity), q.parity ? "odd" : "even");
    rowf(13, C_WHITE, C_BLACK, " auto seq %s", cfg.auto_seq ? "on" : "off");
    rowf(14, C_WHITE, C_BLACK, " power    %s", power_names[cfg.power]);
    rowf(15, C_WHITE, C_BLACK, " repeats  %u/%u", q.repeats, QSO_REPEAT_MAX);
    row(16, q.done ? " QSO complete (73)" : "", C_LGREEN, C_BLACK);
    row(17, "", C_WHITE, C_BLACK);
    chips(q.tx_enabled ? ch_qso_on : ch_qso, 3);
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
    rowf(6, C_WHITE, C_BLACK, " time     %s", hms);
    rowf(7, C_WHITE, C_BLACK, " SNR      %+d dB", m->snr);
    rowf(8, C_WHITE, C_BLACK, " DT       %+.1f s", (double)m->dt10 / 10.0);
    rowf(9, C_WHITE, C_BLACK, " audio    %u Hz", m->hz);
    uint32_t rf = bands[cfg.band].dial + m->hz;
    rowf(10, C_WHITE, C_BLACK, " RF       %lu.%06lu", (unsigned long)(rf / 1000000u), (unsigned long)(rf % 1000000u));
    rowf(11, C_WHITE, C_BLACK, " call     %s", call);
    int km, az;
    if (strlen(grid) == 4 && grid_dist(cfg.grid, grid, &km, &az)) {
        rowf(12, C_WHITE, C_BLACK, " grid     %s", grid);
        rowf(13, C_WHITE, C_BLACK, " distance %d km az %d", km, az);
    } else {
        row(12, " grid     -", C_WHITE, C_BLACK);
        row(13, "", C_WHITE, C_BLACK);
    }
    rowf(14, C_WHITE, C_BLACK, " score    %u", m->score);
    for (int r = 15; r < 18; r++) {
        row(r, "", C_WHITE, C_BLACK);
    }
    row(2, "", C_WHITE, C_BLACK);
    row(5, "", C_WHITE, C_BLACK);
    chips(ch_det, 2);
}

static void screen_menu(void)
{
    row(1, " Menu", C_YELLOW, C_DARK);
    row(2, "", C_WHITE, C_BLACK);
    for (int i = 0; i < MI_COUNT; i++) {
        char v[24];
        menu_value(i, v, sizeof v);
        bool s = i == menu_sel;
        uint16_t bg = s ? C_SEL : C_BLACK;
        if (s && edit_pos >= 0) {
            char t[40];
            snprintf(t, sizeof t, " %-12s %s", menu_names[i], v);
            row(3 + i, t, C_YELLOW, bg);
            /* cursor: the edited character underlined by a bar */
            lcd_fill((uint16_t)((14 + edit_pos) * CW), (uint16_t)((3 + i) * CH + 14), CW, 2, C_YELLOW);
            rc[3 + i].valid = false;
        } else {
            rowf(3 + i, s ? C_CY : C_WHITE, bg, " %-12s %s", menu_names[i], v);
        }
    }
    for (int r = 3 + MI_COUNT; r < 18; r++) {
        row(r, "", C_WHITE, C_BLACK);
    }
    chips(edit_pos >= 0 ? ch_edit : ch_menu, edit_pos >= 0 ? 3 : 2);
}

static void screen_status(void)
{
    row(1, " Status", C_YELLOW, C_DARK);
    row(2, " RX/TX calibration", C_WHITE, C_BLACK);
    for (int b = 0; b < NBANDS; b++) {
        if (bandcal[b].valid) {
            uint32_t s = bandcal[b].when_s;
            rowf(3 + b, C_WHITE, C_BLACK, "  %s %2lu.%03lu %+5dHz %02lu:%02lu", bands[b].name,
                 (unsigned long)(bands[b].dial / 1000000u), (unsigned long)(bands[b].dial / 1000u % 1000u),
                 bandcal[b].hz, (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u));
        } else {
            rowf(3 + b, C_GRAY, C_BLACK, "  %s %2lu.%03lu   --", bands[b].name, (unsigned long)(bands[b].dial / 1000000u),
                 (unsigned long)(bands[b].dial / 1000u % 1000u));
        }
    }
    rx_stat_t s = rx_stats();
    radio_status_t rs = radio_status();
    rowf(7, C_WHITE, C_BLACK, " Time     %s DT%+.1f", utc_valid() ? "set" : "NOT SET", (double)s.dt_med_ms / 1000.0);
    rowf(8, C_WHITE, C_BLACK, " Slot     cand %u dec %u", s.last_cands, s.last_dec);
    rowf(9, C_WHITE, C_BLACK, "  decode  %u ms late %lu", s.last_ms, (unsigned long)s.late);
    rowf(10, C_WHITE, C_BLACK, " ADC      rms %u clip %u", s.adc_rms, s.adc_clip);
    rowf(11, C_WHITE, C_BLACK, "  lost    %lu err %lu", (unsigned long)s.lost, (unsigned long)s.stream_err);
    if (rs.tx_slot != INT32_MIN) {
        char hms[9];
        utc_hms((uint64_t)rs.tx_slot * RX_SLOT_MS, hms);
        rowf(12, C_WHITE, C_BLACK, " TX last  %s %lu.%lus", hms, (unsigned long)(rs.tx_ms / 1000u),
             (unsigned long)(rs.tx_ms / 100u % 10u));
    } else {
        row(12, " TX last  -", C_WHITE, C_BLACK);
    }
    rowf(13, C_WHITE, C_BLACK, " cal last %+ld %+ld %+ld Hz", (long)rs.cal_hz[0], (long)rs.cal_hz[1], (long)rs.cal_hz[2]);
    rowf(14, C_WHITE, C_BLACK, " Heap     %u free %u min", (unsigned)xPortGetFreeHeapSize(),
         (unsigned)xPortGetMinimumEverFreeHeapSize());
    rowf(15, C_WHITE, C_BLACK, " FW       %s", FW_VERSION);
    rowf(16, rs.err ? C_LRED : C_GRAY, C_BLACK, " %s", rs.err ? rs.err : "no errors");
    row(17, "", C_WHITE, C_BLACK);
    chips(ch_stat, 2);
}

static void screen_help(void)
{
    static const char *const k[][2] = {
        {"OK", "open / reply / send"}, {"OK long", "menu (settings)"}, {"UP DN", "scroll, knob: cursor"},
        {"LT RT", "list / waterfall"}, {"BACK", "back, HALT TX"},      {"A/B/C", "next band"},
        {"V/M", "status"},             {"*", "call CQ"},               {"PTT", "TX enable / halt"},
        {"1-6", "pick Tx1-Tx6"},       {"#", "this help"},
    };
    row(1, " Keys", C_YELLOW, C_DARK);
    row(2, "", C_WHITE, C_BLACK);
    for (int i = 0; i < 11; i++) {
        rowf(3 + i, C_WHITE, C_BLACK, " %-8s %s", k[i][0], k[i][1]);
    }
    row(14, "", C_WHITE, C_BLACK);
    row(15, " BACK or PTT always", C_GRAY, C_BLACK);
    row(16, " halts TX at once.", C_GRAY, C_BLACK);
    row(17, "", C_WHITE, C_BLACK);
    chips(ch_help, 1);
}

/* ---- keys ---- */
static void go(screen_t s)
{
    scr = s;
    edit_pos = -1;
}

static void leave_menu(void)
{
    if (menu_dirty) {
        settings_save();
        menu_dirty = false;
    }
    go(SC_RX);
}

static void on_key(const key_ev_t *e)
{
    radio_status_t rs = radio_status();
    /* global: PTT and BACK halt a transmission at once */
    if (e->kind == KE_PRESS && (e->key == K_PTT || e->key == K_BACK) && (rs.state == RS_TX)) {
        qso_halt();
        return;
    }
    if (e->kind == KE_RELEASE) {
        return;
    }
    if (e->key == K_PTT && e->kind == KE_PRESS) {
        qso_toggle_tx();
        return;
    }
    if (scr == SC_MENU && edit_pos >= 0) {
        if (e->kind == KE_PRESS || e->kind == KE_TURN) {
            edit_key(e);
        }
        return;
    }
    if (e->key == K_MENU && e->kind == KE_LONG) {
        if (scr == SC_MENU) {
            leave_menu();
        } else {
            menu_sel = 0;
            go(SC_MENU);
        }
        return;
    }
    if (e->kind == KE_LONG) {
        return;
    }
    int d = e->key == K_KNOB ? e->value : e->key == K_UP ? -1 : e->key == K_DOWN ? 1 : 0;
    switch (scr) {
    case SC_RX:
        if (d) {
            list_move(d);
        } else if (e->key == K_MENU && sel >= 0) {
            if (rx_msg_get(lines[sel].seq, &detail)) {
                go(SC_DETAIL);
            }
        } else if (e->key == K_STAR) {
            qso_call_cq();
            go(SC_QSO);
        } else if (e->key == K_RIGHT) {
            go(SC_WF);
        } else if (e->key == K_BACK) {
            qso_halt();
            sel = -1;
            sel_seq = UINT32_MAX;
        } else if (e->key == K_MENU) {
            go(SC_QSO);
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
            go(SC_RX);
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
            qso_set_tx(true);
        } else if (e->key == K_BACK || e->key == K_LEFT) {
            go(SC_RX);
        }
        break;
    case SC_DETAIL:
        if (e->key == K_MENU) {
            if (qso_reply(&detail)) {
                go(SC_QSO);
            }
        } else if (e->key == K_BACK || e->key == K_LEFT) {
            go(SC_RX);
        }
        break;
    case SC_MENU:
        if (e->key == K_UP || (e->key == K_KNOB && e->value < 0)) {
            menu_sel = (menu_sel + MI_COUNT - 1) % MI_COUNT;
        } else if (e->key == K_DOWN || (e->key == K_KNOB && e->value > 0)) {
            menu_sel = (menu_sel + 1) % MI_COUNT;
        } else if (e->key == K_MENU) {
            if (menu_sel == MI_CALL || menu_sel == MI_GRID) {
                edit_pos = 0;
            } else if (menu_sel == MI_SAVE) {
                settings_save();
                menu_dirty = false;
            } else {
                menu_change(menu_sel, 1);
            }
        } else if (e->key == K_RIGHT) {
            menu_change(menu_sel, 1);
        } else if (e->key == K_LEFT) {
            menu_change(menu_sel, -1);
        } else if (e->key == K_BACK) {
            leave_menu();
        }
        break;
    case SC_STATUS:
        if (e->key == K_MENU) {
            radio_calibrate();
        } else if (e->key == K_BACK || e->key == K_VM) {
            go(SC_RX);
        }
        break;
    case SC_HELP:
        if (e->key == K_BACK || e->key == K_HASH) {
            go(SC_RX);
        }
        break;
    }
    /* keys that work on most screens */
    if (scr != SC_MENU && e->kind == KE_PRESS) {
        if (e->key == K_HASH && scr != SC_HELP) {
            go(SC_HELP);
        } else if (e->key == K_VM && scr != SC_STATUS) {
            go(SC_STATUS);
        } else if (e->key == K_ABC) {
            radio_set_band((cfg.band + 1) % NBANDS);
        } else if (e->key >= K_1 && e->key <= K_6) {
            qso_pick((uint8_t)(e->key - K_0));
            go(SC_QSO);
        }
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
    }
    txbar();
    scr_drawn = scr;
}

volatile bool ui_hold; /* debug: no drawing */

static void ui_task(void *arg)
{
    (void)arg;
    lcd_init(C_BLACK);
    lcd_backlight(cfg.backlight);
    for (;;) {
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

void ui_start(void) { xTaskCreate(ui_task, "ui", 768, NULL, PRIO_UI, NULL); }
