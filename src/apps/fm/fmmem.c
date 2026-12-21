/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "fmmem.h"
#include "fmtone.h"
#include "qlog.h" /* flash_write_begin / end: one flash writer at a time */

#include "at32f403a_407.h"

#include <string.h>

#define FMMEM_ADDR  0x080F7800u
#define FMMEM_MAGIC 0x464D4D31u /* "FMM1" */

typedef struct {
    uint32_t magic;
    fm_mem_t m[FM_BANDS][FMMEM_PER_BAND];
    uint32_t crc;
} fmmem_page_t;
_Static_assert(sizeof(fmmem_page_t) <= 2048u, "FM memories: one 2 KB page");
_Static_assert(sizeof(fmmem_page_t) % 4u == 0, "FM memories: whole words");

static fmmem_page_t buf __attribute__((section(".ram2")));

static const fmmem_page_t *page(void) { return (const fmmem_page_t *)FMMEM_ADDR; }

static uint32_t crc32(const void *p, uint32_t n)
{
    const uint8_t *b = p;
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *b++;
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static bool page_ok(void)
{
    const fmmem_page_t *p = page();
    return p->magic == FMMEM_MAGIC && p->crc == crc32(p, offsetof(fmmem_page_t, crc));
}

/* Reads and writes of the page under the flash lock (flash_write_begin): reading bank 2 while a sector of it is
 * erased can fault the CPU (qlog.c), and buf is shared by every task that stores. */
bool fmmem_get(int band, int i, fm_mem_t *m)
{
    if (band < 0 || band >= FM_BANDS || i < 0 || i >= FMMEM_PER_BAND) {
        return false;
    }
    flash_write_begin();
    bool ok = page_ok();
    if (ok) {
        *m = page()->m[band][i];
    }
    flash_write_end();
    return ok && m->hz != 0 && fm_band_of(m->hz) == band && fm_tone_valid(m->tone_rx) && fm_tone_valid(m->tone_tx);
}

int fmmem_count(int band)
{
    int n = 0;
    fm_mem_t m;
    for (int i = 0; i < FMMEM_PER_BAND; i++) {
        n += fmmem_get(band, i, &m);
    }
    return n;
}

int fmmem_next(int band, int i, int d)
{
    fm_mem_t m;
    for (int k = 1; k <= FMMEM_PER_BAND; k++) {
        int j = ((i + d * k) % FMMEM_PER_BAND + FMMEM_PER_BAND) % FMMEM_PER_BAND;
        if (fmmem_get(band, j, &m)) {
            return j;
        }
    }
    return -1;
}

bool fmmem_put(int band, int i, const fm_mem_t *m)
{
    if (band < 0 || band >= FM_BANDS || i < 0 || i >= FMMEM_PER_BAND || (m && fm_band_of(m->hz) != band)) {
        return false;
    }
    flash_write_begin();
    if (page_ok()) {
        buf = *page();
    } else {
        memset(&buf, 0, sizeof buf);
    }
    if (m) {
        buf.m[band][i] = *m;
    } else {
        memset(&buf.m[band][i], 0, sizeof buf.m[band][i]);
    }
    buf.magic = FMMEM_MAGIC;
    buf.crc = crc32(&buf, offsetof(fmmem_page_t, crc));
    if (!memcmp(page(), &buf, sizeof buf)) {
        flash_write_end();
        return true;
    }
    const uint32_t *w = (const uint32_t *)(const void *)&buf;
    bool ok = true;
    flash_unlock();
    if (flash_sector_erase(FMMEM_ADDR) != FLASH_OPERATE_DONE) {
        ok = false;
    }
    for (uint32_t k = 0; ok && k < sizeof buf / 4u; k++) {
        if (flash_word_program(FMMEM_ADDR + 4u * k, w[k]) != FLASH_OPERATE_DONE) {
            ok = false;
        }
    }
    flash_lock();
    ok = ok && !memcmp(page(), &buf, sizeof buf);
    flash_write_end();
    return ok;
}
