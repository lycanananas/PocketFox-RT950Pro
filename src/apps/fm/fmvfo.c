/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "fmvfo.h"
#include "app.h"
#include "fmmem.h"
#include "fmradio.h"
#include "fmtone.h"
#include "radio.h"
#include "tuning.h"

#include <ctype.h>
#include <string.h>

static int8_t mem[2] = {-1, -1};                    /* memory shown, -1: VFO mode */
static int8_t last[2] = {-1, -1}, last_b[2] = {-1, -1}; /* the memory V/M left, and its band */

static fm_vfo_cfg_t *vfo(int v) { return &cfg.fm.vfo[v & 1]; }
static int band(int v) { return fm_band_of(vfo(v)->hz); }

bool fmvfo_hz_ok(int v, uint32_t hz)
{
    int b = fm_band_of(hz);
    return (v & 1) == 0 ? b == FMB_2M : b == FMB_70CM || b == FMB_10M;
}

const char *fmvfo_range(int v) { return (v & 1) == 0 ? "VFO A: 2m only" : "VFO B: 10m and 70cm only"; }

static void set_hz(int v, uint32_t hz)
{
    v &= 1;
    mem[v] = -1;
    last[v] = -1; /* a new frequency: a new channel, * stores it in a free memory */
    vfo(v)->hz = hz;
    vfo(v)->shift_hz = fm_shift_dflt(hz, settings_region()); /* the band plan's repeater offset */
}

const char *fmvfo_set_hz(int v, uint32_t hz)
{
    hz = hz / 10u * 10u;
    if (!fmvfo_hz_ok(v, hz)) {
        return fmvfo_range(v);
    }
    set_hz(v, hz);
    return NULL;
}

void fmvfo_tune(int v, int d)
{
    v &= 1;
    int b = band(v);
    if (mem[v] >= 0) {
        int i = fmmem_next(b, mem[v], d > 0 ? 1 : -1);
        if (i >= 0) {
            fmvfo_load(v, i);
        }
        return;
    }
    fm_vfo_cfg_t *c = vfo(v);
    const fm_band_info_t *bi = &fm_bands[b < 0 ? (v ? FMB_70CM : FMB_2M) : b];
    set_hz(v, step_tune(c->hz, fm_steps[c->step % FM_STEPS], d, bi->lo, bi->hi, true)); /* round the band */
}

int fmvfo_band_swap(int v)
{
    if ((v & 1) == 0) {
        return -1;
    }
    int nb = band(1) == FMB_10M ? FMB_70CM : FMB_10M;
    set_hz(1, fm_bands[nb].dflt);
    vfo(1)->step = fm_bands[nb].step;
    return nb;
}

int fmvfo_mem(int v) { return mem[v & 1]; }

bool fmvfo_load(int v, int i)
{
    v &= 1;
    fm_vfo_cfg_t *c = vfo(v);
    fm_mem_t m;
    if (!fmmem_get(band(v), i, &m)) {
        return false;
    }
    c->hz = m.hz;
    c->shift_hz = m.shift_hz;
    c->tone_rx = m.tone_rx;
    c->tone_tx = m.tone_tx;
    c->wide = m.wide;
    c->step = m.step % FM_STEPS;
    mem[v] = (int8_t)i;
    return true;
}

bool fmvfo_first(int v)
{
    int i = fmmem_next(band(v), FMMEM_PER_BAND - 1, 1);
    return i >= 0 && fmvfo_load(v, i);
}

void fmvfo_to_vfo(int v)
{
    v &= 1;
    if (mem[v] >= 0) {
        last[v] = mem[v];
        last_b[v] = (int8_t)band(v);
        mem[v] = -1;
    }
}

int fmvfo_store_slot(int v)
{
    v &= 1;
    int b = band(v), i = 0;
    fm_mem_t m;
    if (last[v] >= 0 && last_b[v] == b) {
        return last[v];
    }
    while (i < FMMEM_PER_BAND - 1 && fmmem_get(b, i, &m)) {
        i++; /* the first free one */
    }
    return i;
}

void fmvfo_name_of(int v, int i, char name[])
{
    fm_mem_t old;
    name[0] = 0;
    if ((i == mem[v & 1] || i == last[v & 1]) && fmmem_get(band(v), i, &old)) {
        memcpy(name, old.name, FMMEM_NAME); /* stored back to where it came from: its own name */
        name[FMMEM_NAME] = 0;
    }
}

/* a memory's name: FMVFO_NAME_CHARS only, upper case, no trailing spaces */
static void set_name(fm_mem_t *m, const char *name)
{
    size_t k = 0;
    memset(m->name, 0, sizeof m->name);
    for (const char *p = name ? name : ""; *p && k < FMMEM_NAME; p++) {
        char ch = (char)toupper((unsigned char)*p);
        if (ch && strchr(FMVFO_NAME_CHARS, ch)) {
            m->name[k++] = ch;
        }
    }
    while (k && m->name[k - 1] == ' ') {
        m->name[--k] = 0;
    }
}

const char *fmvfo_put(int b, int i, const fm_mem_t *in, const char *name)
{
    fm_mem_t m = *in;
    if (b < 0 || b >= FM_BANDS || i < 0 || i >= FMMEM_PER_BAND) {
        return "No such memory";
    }
    if (fm_band_of(m.hz) != b || fm_band_of((uint32_t)((int32_t)m.hz + m.shift_hz)) != b) {
        return "Frequency or shift outside the band";
    }
    if (m.step >= FM_STEPS) {
        return "No such step";
    }
    set_name(&m, name);
    if (radio_busy()) {
        return "Not while transmitting";
    }
    if (!fmmem_put(b, i, &m)) {
        return "Memory write failed";
    }
    for (int v = 0; v < 2; v++) {
        if (mem[v] == i && band(v) == b) {
            fmvfo_load(v, i); /* a VFO showing it shows the new one */
            fm_changed();
        }
    }
    return NULL;
}

const char *fmvfo_del(int b, int i)
{
    if (b < 0 || b >= FM_BANDS || i < 0 || i >= FMMEM_PER_BAND) {
        return "No such memory";
    }
    if (radio_busy()) {
        return "Not while transmitting";
    }
    if (!fmmem_put(b, i, NULL)) {
        return "Memory write failed";
    }
    for (int v = 0; v < 2; v++) {
        if (band(v) == b) {
            mem[v] = mem[v] == i ? -1 : mem[v]; /* the VFO stays on that frequency */
            last[v] = last[v] == i ? -1 : last[v];
        }
    }
    return NULL;
}

const char *fmvfo_store(int v, int i, const char *name)
{
    v &= 1;
    const fm_vfo_cfg_t *c = vfo(v);
    fm_mem_t m = {c->hz, c->shift_hz, c->tone_rx, c->tone_tx, c->wide, 0, c->step, 0, {0}};
    set_name(&m, name);
    if (radio_busy()) {
        return "Not while transmitting";
    }
    if (!fmmem_put(band(v), i, &m)) {
        return "Memory write failed";
    }
    mem[v] = (int8_t)i;
    return NULL;
}

const char *fmvfo_delete(int v, int i)
{
    v &= 1;
    if (radio_busy()) {
        return "Not while transmitting";
    }
    if (!fmmem_put(band(v), i, NULL)) {
        return "Memory write failed";
    }
    if (mem[v] == i) {
        mem[v] = -1; /* the VFO stays on that frequency */
    }
    if (last[v] == i) {
        last[v] = -1;
    }
    return NULL;
}

unsigned fmvfo_mic(void) { return cfg.fm.mic ? cfg.fm.mic : 8u; }

void fmvfo_forget(void)
{
    mem[0] = mem[1] = last[0] = last[1] = last_b[0] = last_b[1] = -1;
}
