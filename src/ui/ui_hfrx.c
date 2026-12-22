/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The HF receiver's and the CW app's screen and keys. */
#include "ui_int.h"

/* ---- HF receiver (src/radio/hfrx.h): the Si4732 alone, AM / USB / LSB; FT8 stops while it runs ---- */
static char hf_entry[6]; /* kHz typed, "" when not typing */
static const chip_t ch_hf1[] = {{"knob", "Tune"}, {"LR", "Step"}, {"OK", "Mode"}};
static const chip_t ch_hf2[] = {{"ABC", "Band"}, {"0-9", "kHz"}, {"BACK", "Home"}}; /* # (help) as everywhere */
static const chip_t ch_hf_entry1[] = {{"OK", "Go there"}, {"*", "Delete"}};
static const chip_t ch_hf_entry2[] = {{"0-9", "kHz, 150-30000"}, {"BACK", "Cancel"}};
static const chip_t ch_cw1[] = {{"knob", "Tune"}, {"LR", "Step"}, {"UD", "RIT"}, {"*", "Zero"}};
static const chip_t ch_cw2[] = {{"OK", "Setup"}, {"#", "Help"}, {"BACK", "Home"}};

bool ui_hf_app(void) { return apps_running() == APP_HFRX || apps_running() == APP_CW; }

static void cw_message(int n)
{
    static const char *const fmt[4] = {"CQ CQ DE %s %s K", "%s", "TU 5NN", "TU 73 <SK>"};
    char t[64];
    snprintf(t, sizeof t, fmt[n], cfg.call, cfg.call);
    if (!cfg.call[0] && n < 2) {
        toast("Set your callsign first");
    } else if (!cwtx_send(t)) {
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

void ui_hfrx_screen(void)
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
        cwtx_get(&wpm, &weight, &busy, &e);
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

void ui_hfrx_key(const key_ev_t *e)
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

void ui_hfrx_reset(void) { hf_entry[0] = 0; }
bool ui_hfrx_typing(void) { return hf_entry[0] != 0; }
