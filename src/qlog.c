/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "qlog.h"
#include "dsp.h"

#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "semphr.h"

#include <stddef.h>
#include <string.h>

#define QLOG_ADDR    0x080F8000u
#define QLOG_SECTOR  2048u
#define QLOG_SECTORS 15u
#define QLOG_PER_SEC (QLOG_SECTOR / sizeof(qlog_rec_t))
#define QLOG_N       (QLOG_SECTORS * QLOG_PER_SEC)
_Static_assert(sizeof(qlog_rec_t) == 64u, "qlog: 64-byte records");
_Static_assert(QLOG_ADDR + QLOG_SECTORS * QLOG_SECTOR == 0x080FF800u, "qlog: ends at the settings sector");

static SemaphoreHandle_t lock;
static uint32_t pos;      /* the next record to write */
static uint32_t last_seq; /* the highest number written */

static const qlog_rec_t *rec_at(uint32_t i) { return (const qlog_rec_t *)(QLOG_ADDR + i * sizeof(qlog_rec_t)); }

static uint32_t rec_crc(const qlog_rec_t *r) { return dsp_crc32(0, r, offsetof(qlog_rec_t, crc)); }

static bool valid(const qlog_rec_t *r) { return r->seq != 0xFFFFFFFFu && r->seq != 0 && r->crc == rec_crc(r); }

static bool blank(const qlog_rec_t *r)
{
    const uint32_t *w = (const uint32_t *)(const void *)r;
    for (uint32_t k = 0; k < sizeof *r / 4u; k++) {
        if (w[k] != 0xFFFFFFFFu) {
            return false;
        }
    }
    return true;
}

void qlog_init(void)
{
    lock = xSemaphoreCreateMutex();
    last_seq = 0;
    pos = 0;
    for (uint32_t i = 0; i < QLOG_N; i++) {
        const qlog_rec_t *r = rec_at(i);
        if (valid(r) && r->seq > last_seq) {
            last_seq = r->seq;
            pos = (i + 1u) % QLOG_N;
        }
    }
}

uint32_t qlog_last_seq(void) { return last_seq; }

void flash_write_begin(void)
{
    if (lock) {
        xSemaphoreTake(lock, portMAX_DELAY);
    }
}

void flash_write_end(void)
{
    if (lock) {
        xSemaphoreGive(lock);
    }
}

bool qlog_add(qlog_rec_t *r)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    r->seq = last_seq + 1u;
    r->crc = rec_crc(r);
    uint32_t addr = QLOG_ADDR + pos * sizeof(qlog_rec_t);
    bool ok = true;
    flash_unlock();
    if (!blank(rec_at(pos))) {
        /* the ring came round: the sector here holds the oldest records */
        if (flash_sector_erase(QLOG_ADDR + pos / QLOG_PER_SEC * QLOG_SECTOR) != FLASH_OPERATE_DONE) {
            ok = false;
        }
    }
    const uint32_t *w = (const uint32_t *)(const void *)r;
    for (uint32_t k = 0; ok && k < sizeof *r / 4u; k++) {
        if (flash_word_program(addr + 4u * k, w[k]) != FLASH_OPERATE_DONE) {
            ok = false;
        }
    }
    flash_lock();
    ok = ok && memcmp(rec_at(pos), r, sizeof *r) == 0;
    if (ok) {
        last_seq = r->seq;
    }
    pos = (pos + 1u) % QLOG_N; /* a bad record is skipped: the next write goes after it */
    xSemaphoreGive(lock);
    return ok;
}

uint32_t qlog_count(void)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < QLOG_N; i++) {
        n += valid(rec_at(i));
    }
    return n;
}

bool qlog_get(uint32_t i, qlog_rec_t *r)
{
    /* oldest first: from the write position round the ring */
    xSemaphoreTake(lock, portMAX_DELAY);
    uint32_t k = 0;
    bool found = false;
    for (uint32_t j = 0; j < QLOG_N && !found; j++) {
        const qlog_rec_t *x = rec_at((pos + j) % QLOG_N);
        if (valid(x)) {
            if (k == i) {
                *r = *x;
                found = true;
            }
            k++;
        }
    }
    xSemaphoreGive(lock);
    return found;
}

bool qlog_clear(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = true;
    flash_unlock();
    for (uint32_t s = 0; s < QLOG_SECTORS; s++) {
        if (flash_sector_erase(QLOG_ADDR + s * QLOG_SECTOR) != FLASH_OPERATE_DONE) {
            ok = false;
        }
    }
    flash_lock();
    pos = 0;
    /* numbering goes on after a clear (last_seq kept): numbers stay unique per power-up */
    xSemaphoreGive(lock);
    return ok;
}
