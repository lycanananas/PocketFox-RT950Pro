/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FM app's screen and keys. */
#include "ui_int.h"

/* ---- FM ---- */
/* the VFOs' memories and rules: apps/fm/fmvfo.c */
static bool fm_del_ask; /* * in memory mode: delete the memory shown? (OK yes, BACK no) */
static int8_t fm_store = -1;         /* storing the selected VFO: the slot chosen, -1 not storing */
/* Then its name, typed like every text field (textedit.h). fm_naming: the name being typed (false: still choosing
 * the memory). */
static bool fm_naming;
static char fm_name[FMMEM_NAME + 1];
static tedit_t fm_te UI_RAM2;
static numentry_t fm_ne = {.frac = 5}; /* MHz typed (numentry.h): digits only (10 m 2 before the point, 2 m /
                                        * 70 cm 3), or with the point (#), to 10 Hz */
#define FM_DIGITS 7

static fm_vfo_cfg_t *fm_sel(void) { return &cfg.fm.vfo[cfg.fm.active & 1]; }
static int menu_vfo; /* Settings > FM > VFO A or B */
void ui_fm_menu_vfo(int v) { menu_vfo = v & 1; }

static void fm_touch(void)
{
    fm_changed();
    ui_state_changed();
}

/* the FM screen's big frequency: kHz, or 10 Hz when off the kHz (12.5 / 6.25 kHz channels) */
static void fm_hz_text(uint32_t hz, char *b, size_t n) { freq_mhz(hz, hz % 1000u ? 5 : 3, b, n); }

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
    const fm_vfo_cfg_t *c = &cfg.fm.vfo[menu_vfo];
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
        snprintf(b, n, "%u", fmvfo_mic());
        break;
    }
}

void ui_fm_item_change(int i, int d)
{
    fm_vfo_cfg_t *c = &cfg.fm.vfo[menu_vfo];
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
        int g = (int)fmvfo_mic() + d;
        cfg.fm.mic = (uint8_t)(g < 1 ? 9 : g > 9 ? 1 : g);
        break;
    }
    }
    fm_changed();
}

static const chip_t ch_fm1[] = {{"PTT", "Talk"}, {"ABC", "A/B"}, {"LR", "Mute/Off"}};
static const chip_t ch_fm2[] = {{"OK", "Setup"}, {"V/M", "Memory"}, {"BACK", "Home"}};
static const chip_t ch_fm2b[] = {{"OK", "Setup"}, {"V/M", "Mem"}, {"0", "10m/70cm"}}; /* VFO B: its two bands */
static const chip_t ch_fm_entry1[] = {{"0-9", "MHz"}, {"#", "Point"}, {"OK", "Go"}};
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
    int mi = fmvfo_mem(v);
    if (mi >= 0) {
        fm_mem_t mm;
        snprintf(m, sizeof m, "M%02u", (unsigned)(mi + 1) % 100u);
        if (fmmem_get(b, mi, &mm) && mm.name[0]) {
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
    if (is_sel && fm_ne.on) {
        snprintf(f, sizeof f, "%s_", fm_ne.d);
    } else {
        snprintf(f, sizeof f, "%s", name[0] ? name : fq);
    }
    uint16_t fg = tx ? C_LRED : c->state == FMV_OFF || !is_sel ? C_GRAY : fm_ne.on ? C_YELLOW : C_WHITE;
    char key[40];
    snprintf(key, sizeof key, "%s%x", f, fg);
    if (all || strcmp(key, drawn[v]) || !rc[r0 + 1].valid) {
        big_text(r0 + 1, 10, f, fg);
        if (!name[0] || (is_sel && fm_ne.on)) { /* a frequency: its unit after it, small, on the lower row */
            lcd_text((uint16_t)(10u + 2u * CW * (unsigned)strlen(f) + CW / 2u), (uint16_t)((r0 + 2) * CH), "MHz", fg, C_BLACK, 1);
        }
        snprintf(drawn[v], sizeof drawn[v], "%s", key);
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
    /* columns as wide as the longest value ("433.00625", "SQL 9", "-7.6M"), so RX and TX line up */
    rowf(r0 + 3, tc, C_BLACK, " RX %-9s %-5s %s", fq, sq, t1);
    rowf(r0 + 4, tc, C_BLACK, " TX %-9s %-5s %s", tf, off, t2);
    /* the signal: S units (VHF / UHF: S9 = -93 dBm, 6 dB per unit) and dBm, a bar S1 (-141 dBm) to S9+40 (-53)
     * under the text, green while the squelch is open; the scale on the next row */
    int dbm = s->dbm[v];
    char sig[32];
    if (!s->ant[v]) {
        snprintf(sig, sizeof sig, c->state == FMV_OFF ? " Off" : " Relay busy");
    } else if (dbm > -93) {
        snprintf(sig, sizeof sig, " S9+%d  %d dBm%s%s", dbm + 93, dbm, s->open[v] ? "  open" : "", s->weak[v] ? " weak" : "");
    } else {
        int su = dbm < -141 ? 0 : (dbm + 141) / 6 + 1;
        snprintf(sig, sizeof sig, " S%d  %d dBm%s%s", su, dbm, s->open[v] ? "  open" : "", s->weak[v] ? " weak" : "");
    }
    row(r0 + 5, sig, s->open[v] ? C_LGREEN : C_WHITE, C_BLACK);
    meter_bar((uint16_t)((r0 + 5) * CH + 13), 3, s->ant[v] ? dbm : -141, -141, -53, s->open[v] ? C_LGREEN : C_CY);
    /* S1 S3 S5 S7 S9 +20 +40 under their places on the bar */
    if (all || !rc[r0 + 6].valid) {
        static const struct {
            int dbm;
            const char *t;
        } tick[] = {{-141, "1"}, {-129, "3"}, {-117, "5"}, {-105, "7"}, {-93, "9"}, {-73, "+20"}, {-53, "+40"}};
        lcd_fill(0, (uint16_t)((r0 + 6) * CH), LCD_W, CH, C_BLACK);
        for (unsigned k = 0; k < sizeof tick / sizeof tick[0]; k++) {
            int x = METER_X + (tick[k].dbm + 141) * METER_W / 88;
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
    title_row(" FM  TX power %s  Mic %u", power_names[cfg.power % PWR_LEVELS], fmvfo_mic());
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
        if (fmvfo_mem(v) >= 0 && fmmem_get(fm_band_of(fm_sel()->hz), fmvfo_mem(v), &m)) {
            snprintf(nm, sizeof nm, "%.*s", FMMEM_NAME, m.name);
        }
        rowf(sr, C_BLACK, C_ORANGE, " Delete M%02d %s?", fmvfo_mem(v) + 1, nm);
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
    } else if (fm_ne.on) {
        CHIPS(ch_fm_entry1, ch_fm_entry2);
    } else if (cfg.fm.active & 1) {
        CHIPS(ch_fm1, ch_fm2b);
    } else {
        CHIPS(ch_fm1, ch_fm2);
    }
}

/* the digits typed as MHz: 10 m two digits before the point (2...), 2 m / 70 cm three */
static uint32_t fm_entry_hz(void)
{
    if (ne_dot(&fm_ne)) {
        return ne_scaled(&fm_ne, 5) * 10u;
    }
    int mhz_digits = fm_ne.d[0] == '2' ? 2 : 3;
    uint32_t hz = 0;
    for (int k = 0; k < mhz_digits + 5; k++) {
        char ch = k < ne_len(&fm_ne) ? fm_ne.d[k] : '0';
        hz = hz * 10u + (uint32_t)(ch - '0');
    }
    return hz * 10u; /* 5 decimals: 10 Hz */
}

void ui_fm_key(const key_ev_t *e)
{
    int v = cfg.fm.active & 1;
    if (fm_del_ask) {
        if (e->key == K_MENU) {
            const char *why = fmvfo_mem(v) >= 0 ? fmvfo_delete(v, fmvfo_mem(v)) : "Memory write failed";
            toast(why ? why : "Deleted");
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
            const char *why = fmvfo_store(v, fm_store, fm_name);
            toast(why ? why : "Stored");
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
            fmvfo_name_of(v, fm_store, fm_name); /* its own name when stored back to where it came from */
            tedit_start(&fm_te, fm_name, FMMEM_NAME, FMVFO_NAME_CHARS, FMMEM_NAME);
            fm_naming = true;
        } else if (e->key == K_0) {
            const char *why = fmvfo_delete(v, fm_store);
            toast(why ? why : "Deleted");
            fm_store = -1;
        } else if (e->key == K_BACK) {
            fm_store = -1;
        }
        return;
    }
    if (!fm_ne.on && e->key == K_0) { /* no frequency starts with 0: VFO B's band */
        int nb = fmvfo_band_swap(v);
        if (nb < 0) {
            toast(fmvfo_range(0));
        } else {
            char t[COLS + 1];
            snprintf(t, sizeof t, "VFO B %s", fm_bands[nb].name);
            toast(t);
            fm_touch();
        }
        return;
    }
    ne_result_t ne = ne_key(&fm_ne, e->key, FM_DIGITS);
    bool full = ne == NE_TYPED && e->key <= K_9 && !ne_dot(&fm_ne) &&
                ne_len(&fm_ne) >= (fm_ne.d[0] == '2' ? 6 : 7); /* to 100 Hz; with the point: OK */
    if (ne == NE_DONE || full) {
        const char *why = fmvfo_set_hz(v, fm_entry_hz());
        ne_close(&fm_ne);
        if (why) {
            toast(why);
        } else {
            fm_touch();
        }
    }
    if (ne != NE_NOT_MINE) {
        return;
    }
    int d = e->key == K_KNOB ? e->value : e->key == K_UP ? 1 : e->key == K_DOWN ? -1 : 0;
    if (d) {
        fmvfo_tune(v, d);
        fm_touch();
    } else if (e->key == K_LEFT || e->key == K_RIGHT) {
        fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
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
        if (fmvfo_mem(v) >= 0) {
            fmvfo_to_vfo(v);
            toast("VFO");
        } else if (!fmvfo_first(v)) {
            toast("No memories here: * stores");
        } else {
            fm_touch();
        }
    } else if (e->key == K_STAR && fmvfo_mem(v) >= 0) {
        fm_del_ask = true; /* memory mode: * deletes the memory shown (asks) */
    } else if (e->key == K_STAR) {
        fm_store = (int8_t)fmvfo_store_slot(v); /* the memory last loaded, to store it back; else the first free one */
    } else if (e->key == K_MENU) {
        quick_menu(0);
    } else if (e->key == K_BACK) {
        go(SC_HOME);
    }
}


void ui_fm_reset(void)
{
    fm_store = -1;
    fm_naming = false;
    fm_del_ask = false;
    ne_close(&fm_ne);
}

bool ui_fm_typing(void) { return fm_store >= 0 || fm_del_ask || fm_ne.on; }

/* ---- what ui.c does for FM (ui_app_t) ---- */
static const help_t help_fm[] = {
    {"PTT", "talk"},           {"knob", "tune / memory"},       {"LT RT", "VFO on / mute / off"},
    {"ABC", "VFO A / B"},      {"1-9 #", "MHz, # the point"},        {"0", "VFO B: 10m / 70cm"},
    {"V/M", "memory / VFO"},   {"*", "store; memory: delete"}, {"OK", "FM settings"},
};

static uint32_t fm_hz(void) { return fm_sel()->hz; }

static void fm_title(char *t, size_t n)
{
    char f[14];
    snprintf(t, n, "FM %c %s", 'A' + (cfg.fm.active & 1), freq_mhz(fm_sel()->hz, 4, f, sizeof f)); /* 13 columns */
}

/* row 17 is FM's own: talking, or which VFO PTT talks on */
static bool fm_txbar(int r)
{
    fm_stat_t f = fm_stat();
    if (f.tx) {
        char fq[14];
        rowf(r, C_WHITE, C_RED, "TX %s  %lus  release PTT", freq_mhz(f.tx_hz, 4, fq, sizeof fq),
             (unsigned long)(f.tx_ms / 1000u));
    } else {
        rowf(r, C_GRAY, C_DGRAY, "PTT talks on VFO %c", 'A' + (cfg.fm.active & 1));
    }
    return true;
}

/* PTT talks on the selected VFO (from any screen), side key 1 held opens the squelch (monitor), side key 2 sets the
 * squelch (Settings > FM, on Squelch) */
static bool fm_side(const key_ev_t *e)
{
    if (e->key == K_SIDE2) {
        if (e->kind == KE_PRESS && scr != SC_MENU) {
            quick_menu(0); /* on Squelch */
        }
        return true;
    }
    if (e->key != K_PTT && e->key != K_SIDE1) {
        return false;
    }
    if (e->kind == KE_PRESS || e->kind == KE_RELEASE) {
        bool down = e->kind == KE_PRESS;
        if (e->key == K_PTT) {
            fm_ptt_key(down);
        } else {
            fm_monitor(down);
        }
    }
    return true;
}

const ui_app_t ui_fm = {.screen = SC_FM, .name = "FM", .help = HELP(help_fm), .menu = ML_FM, .log_mode = QLOG_FM,
                        .side_help = "monitor / squelch", .hz = fm_hz, .title = fm_title, .txbar = fm_txbar,
                        .side = fm_side};
