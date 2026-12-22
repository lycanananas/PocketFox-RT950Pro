/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FM app's VFOs and memories: its rules in one place. The FM screen (ui_fm.c) and the console (fm_cmd.c) only
 * call these; the radio side (fmradio.c) tunes what cfg.fm holds. A VFO shows either its frequency (VFO mode) or a
 * memory of its band (memory mode). V/M back to VFO mode remembers that memory, so * stores back to it; a new
 * frequency forgets it. Tested: tests/fmvfo_test.c. */
#ifndef FMVFO_H
#define FMVFO_H
#include <stdbool.h>
#include <stdint.h>

#include "fmmem.h"

#define FMVFO_NAME_CHARS " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/." /* a memory's name: these only */

bool fmvfo_hz_ok(int v, uint32_t hz); /* A: 2 m; B: 70 cm or 10 m */
const char *fmvfo_range(int v);       /* "VFO A: 2m only", "VFO B: 10m and 70cm only" (the error) */
/* A new frequency (VFO mode, the band plan's repeater offset); NULL, or why not (cfg unchanged) */
const char *fmvfo_set_hz(int v, uint32_t hz);
void fmvfo_tune(int v, int d);       /* knob: VFO mode a step (round the band), memory mode the next memory */
int fmvfo_band_swap(int v);          /* VFO B: 10 m <-> 70 cm (its default frequency); the band, -1 (A) */
int fmvfo_mem(int v);                /* the memory shown (0..15), -1: VFO mode */
bool fmvfo_load(int v, int i);       /* memory i of the VFO's band onto it (memory mode); false: empty */
bool fmvfo_first(int v);             /* V/M from VFO mode: the band's first memory; false: none */
void fmvfo_to_vfo(int v);            /* V/M from memory mode: VFO mode, the memory remembered */
int fmvfo_store_slot(int v);         /* where * stores: the memory remembered (same band), else the first free */
void fmvfo_name_of(int v, int i, char name[]); /* the name to offer when storing to i (FMMEM_NAME + 1) */
/* Store the selected VFO as memory i with that name (only FMVFO_NAME_CHARS kept, upper case, no trailing spaces) /
 * delete memory i; NULL, or why not ("Not while transmitting", "Memory write failed") */
const char *fmvfo_store(int v, int i, const char *name);
const char *fmvfo_delete(int v, int i);
/* Memory i of band b (fm_band_t) written / deleted directly (the Workbench): m's frequency and shift in that band, its
 * step an index into fm_steps; a VFO showing that memory follows. NULL, or why not. */
const char *fmvfo_put(int b, int i, const fm_mem_t *m, const char *name);
const char *fmvfo_del(int b, int i);
unsigned fmvfo_mic(void);            /* the microphone gain 1-9 (cfg 0: 8) */
void fmvfo_forget(void);             /* (tests) VFO mode, nothing remembered */

#endif
