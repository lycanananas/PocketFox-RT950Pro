/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FM app's screen and keys. */
#include "ui_int.h"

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
    ui_state_changed();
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

void ui_fm_item_value(int i, char *b, size_t n)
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

void ui_fm_item_change(int i, int d)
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
     * out: a yellow header and a yellow bar down its left edge (ui_fm_screen); the other one is grey. */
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

void ui_fm_screen(void)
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

void ui_fm_key(const key_ev_t *e)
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

void ui_fm_reset(void)
{
    fm_store = -1;
    fm_naming = false;
    fm_del_ask = false;
    fm_entry[0] = 0;
}

bool ui_fm_typing(void) { return fm_store >= 0 || fm_del_ask || fm_entry[0]; }
