/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FM memories: 16 per band (10 m, 2 m, 70 cm) in their own 2 KB flash page, 0x080F7800 (approved by the maintainer
 * 2026-12-21; AGENTS.md lists it among the pages the firmware writes). A page with another magic or a bad CRC reads
 * as no memories. Writing erases and programs the whole page (not while transmitting: the caller's business). */
#ifndef FMMEM_H
#define FMMEM_H
#include <stdbool.h>
#include <stdint.h>

#define FMMEM_PER_BAND 16
#define FMMEM_NAME     8

typedef struct {
    uint32_t hz;       /* 0: empty */
    int32_t shift_hz;
    uint16_t tone_rx, tone_tx;
    uint8_t wide, rsv0, step, rsv; /* rsv0: was the TX power (one for the whole radio now) */
    char name[FMMEM_NAME]; /* not terminated when full */
} fm_mem_t;

bool fmmem_get(int band, int i, fm_mem_t *m); /* false: empty or out of range */
bool fmmem_put(int band, int i, const fm_mem_t *m); /* m NULL: delete; false: flash write failed or bad index */
int fmmem_count(int band);
/* the next used memory after i (d +1) or before it (d -1), wrapping; -1 none used */
int fmmem_next(int band, int i, int d);

#endif
