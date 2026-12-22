/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "setdesc.h"
#include "app.h"
#include "bandplan.h"
#include "gps.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define F(x) (uint16_t) offsetof(settings_t, x)
#define OFFON(k, x, d) {k, F(x), 2, d, false, {0, 1}, "off on"}

static const setdesc_t table[] = {
    {"power", F(power), PWR_LEVELS, PWR_HIGH, false, {PWR_LOW, PWR_MED, PWR_HIGH}, "low|Low medium|Medium high|High"},
    {"cq", F(cq_type), CQ_TYPES, CQ_PLAIN, false, {CQ_PLAIN, CQ_DX, CQ_POTA, CQ_TEST}, "plain|cq dx pota test"},
    OFFON("autoseq", auto_seq, 1),
    /* off, start (start-up and band change only), or that and every 15 / 30 / 60 min ("on": 30, as before) */
    {"calauto", F(cal_auto), CAL_TYPES, CAL_30, false, {CAL_OFF, CAL_START, CAL_15, CAL_30, CAL_60},
     "off start 15 30|on 60"},
    OFFON("timeauto", time_auto, 1),
    /* display backlight, percent (never off) */
    {"light", F(backlight), 5, 100, true, {10, 25, 50, 75, 100}, "10 25 50 75 100|on"},
    {"bat", F(bat_volts), 2, 1, false, {0, 1}, "percent volts|voltage"},
    {"signal", F(sig_s), 2, 0, false, {0, 1}, "dbm|dBm s|S"},
    OFFON("uart", uart_log, 1),
    {"pick", F(cq_pick), PICK_TYPES, PICK_AUTO, false, {PICK_AUTO, PICK_FAR, PICK_STRONG, PICK_FIRST},
     "best farthest strongest first"},
    OFFON("autocq", auto_cq, 0),
    {"tot", F(tot_min), 7, 6, true, {IDLE_STOP_MIN}, "0|off 2 4 6 10 15 30"}, /* Idle stop, minutes */
    {"gps", F(gps), GPS_MODES, GPS_TIME_GRID, false, {GPS_OFF, GPS_TIME, GPS_TIME_GRID}, "off time locator|time+locator"},
    {"cqslot", F(cq_slot), 3, 0, false, {0, 1, 2}, "next 1st 2nd"},
    {"agc", F(agc), AGC_TYPES, AGC_CHIP, false, {AGC_CHIP, AGC_SLOT}, "chip slot"},
    {"rx", F(rx), RX_CHIPS, RX_SI4732, false, {RX_SI4732, RX_BK4829}, "si bk"},
    {"drift", F(drift), DRIFT_TYPES, DRIFT_COSTAS, false, {DRIFT_COSTAS, DRIFT_LINE, DRIFT_PIECE, DRIFT_OFF},
     "costas line piecewise off"},
    {"region", F(region), REGIONS, REGION_1, true, {REGION_1, REGION_2, REGION_3}, "1 2 3"}, /* IARU region */
    {"cwkeyer", F(cw_keyer), CWK_TYPES, CWK_IAMBIC_B, false,
     {CWK_OFF, CWK_IAMBIC_B, CWK_IAMBIC_A, CWK_ULTIMATIC, CWK_BUG, CWK_STRAIGHT}, "off b a ultimatic bug straight"},
    OFFON("cwswap", cw_swap, 0),
    {"start", F(start_app), START_TYPES, START_HOME, false,
     {START_HOME, START_LAST, START_FT8, START_FT4, START_CW, START_FM, START_HFRX}, "home last ft8 ft4 cw fm hfrx"},
    {"sidetone", F(sidetone), ST_LEVELS, ST_DEFAULT, false, {0, 1, 2, 3, 4, 5}, "off|0 1 2 3 4 5"},
    /* one transmission at most, seconds (tx_tot_s index + 1) */
    {"cwtot", F(cw_tot), TX_TOTS, 2, true, {1, 2, 3, 4, 5, 6}, "30 60 120 180 300 600"},
    {"fmtot", F(fm_tot), TX_TOTS, 4, true, {1, 2, 3, 4, 5, 6}, "30 60 120 180 300 600"},
};
#define NTAB (int)(sizeof table / sizeof table[0])

const setdesc_t *setdesc_find(const char *key)
{
    for (int i = 0; i < NTAB; i++) {
        if (!strcmp(table[i].key, key)) {
            return &table[i];
        }
    }
    return NULL;
}

const setdesc_t *setdesc_at(int i) { return i >= 0 && i < NTAB ? &table[i] : NULL; }

static uint8_t *field(const setdesc_t *d) { return (uint8_t *)&cfg + d->off; }

uint8_t setdesc_get(const setdesc_t *d) { return *field(d); }

static int find(const setdesc_t *d, unsigned v)
{
    for (int i = 0; i < d->n; i++) {
        if (d->val[i] == v) {
            return i;
        }
    }
    return -1;
}

int setdesc_pos(const setdesc_t *d)
{
    int p = find(d, *field(d));
    return p >= 0 ? p : find(d, d->def);
}

void setdesc_step(const setdesc_t *d, int dir)
{
    int p = (setdesc_pos(d) + d->n + (dir < 0 ? -1 : 1)) % d->n;
    *field(d) = d->val[p];
}

bool setdesc_parse(const setdesc_t *d, const char *v)
{
    size_t len = strlen(v);
    int i = 0;
    for (const char *p = d->names; *p && i < d->n;) {
        size_t w = strcspn(p, "| ");
        if (w == len && !strncmp(p, v, len)) {
            *field(d) = d->val[i];
            return true;
        }
        p += w;
        i += *p == ' ';
        p += *p != 0;
    }
    if (d->names_only || !len || strspn(v, "0123456789") != len || len > 3) {
        return false;
    }
    int x = find(d, (unsigned)atoi(v));
    if (x < 0) {
        return false;
    }
    *field(d) = d->val[x];
    return true;
}

void setdesc_usage(const setdesc_t *d, char *b, int n)
{
    int k = snprintf(b, (size_t)n, "%s ", d->key);
    for (const char *p = d->names; *p && k < n - 1; p++) {
        if (*p == ' ') {
            b[k++] = '|';
        } else if (*p == '|') {
            p += strcspn(p, " ") - 1; /* the other names: not listed */
        } else {
            b[k++] = *p;
        }
    }
    b[k < n ? k : n - 1] = 0;
}

void setdesc_defaults(void)
{
    for (int i = 0; i < NTAB; i++) {
        *field(&table[i]) = table[i].def;
    }
}

void setdesc_mend(void)
{
    for (int i = 0; i < NTAB; i++) {
        if (find(&table[i], *field(&table[i])) < 0) {
            *field(&table[i]) = table[i].def;
        }
    }
}
