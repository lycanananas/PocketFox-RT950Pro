/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FM app's VFO and memory rules (src/apps/fm/fmvfo.c) on an emulated MCU flash: the bands each VFO takes, a new
 * frequency leaving memory mode and forgetting the memory, store / load / delete, V/M back to VFO mode and storing
 * back to the memory left, the name cleaned (upper case, allowed characters, no trailing spaces), nothing written
 * while transmitting, the knob round the band and through the memories.
 *
 * run.sh: deps src/apps/fm/fmmem.c src/apps/fm/fmtone.c src/platform/iflash.c src/drivers/dsp.c tests/host/flash.c tests/host/rtos.c src/radio/tuning.c
 */
#include "app.h"
#include "flash.h"
#include "fmmem.h"
#include "fmtone.h"
#include "fmvfo.h"
#include "iflash.h"
#include <stdio.h>
#include <string.h>

settings_t cfg;
static bool busy;
bool radio_busy(void) { return busy; }
int settings_region(void) { return 0; }
static int changed;
void fm_changed(void) { changed++; }

static int fails;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

int main(void)
{
    host_flash_init();
    iflash_init();
    fmvfo_forget();
    cfg.fm.vfo[0].step = 4; /* 10 kHz */
    cfg.fm.vfo[1].step = 5; /* 12.5 kHz */

    /* the bands: A 2 m; B 70 cm or 10 m */
    CHECK(fmvfo_set_hz(0, 145500000u) == NULL && cfg.fm.vfo[0].hz == 145500000u, "A 2 m");
    CHECK(fmvfo_set_hz(0, 433500000u) != NULL && cfg.fm.vfo[0].hz == 145500000u, "A 70 cm refused, unchanged");
    CHECK(fmvfo_set_hz(1, 145500000u) != NULL, "B 2 m refused");
    CHECK(!strcmp(fmvfo_set_hz(1, 145500000u), "VFO B: 10m and 70cm only"), "B 2 m: says B's bands");
    CHECK(!strcmp(fmvfo_set_hz(0, 433500000u), "VFO A: 2m only"), "A 70 cm: says A's band");
    CHECK(fmvfo_set_hz(1, 29600000u) == NULL && fmvfo_hz_ok(1, 433500000u), "B 10 m, 70 cm");
    CHECK(fmvfo_set_hz(1, 439100005u) == NULL && cfg.fm.vfo[1].hz == 439100000u, "10 Hz grid");

    /* store, load, a new frequency leaves memory mode */
    CHECK(fmvfo_store(1, 2, "rpt 1 ? ") == NULL && fmvfo_mem(1) == 2, "store");
    fm_mem_t m;
    CHECK(fmmem_get(FMB_70CM, 2, &m) && !memcmp(m.name, "RPT 1\0\0\0", 8), "name cleaned: '%.8s'", m.name);
    CHECK(fmvfo_set_hz(1, 433500000u) == NULL && fmvfo_mem(1) == -1, "a new frequency: VFO mode");
    CHECK(fmvfo_store_slot(1) == 0, "a new frequency: the first free memory (%d)", fmvfo_store_slot(1));
    CHECK(fmvfo_load(1, 2) && cfg.fm.vfo[1].hz == 439100000u && fmvfo_mem(1) == 2, "load");
    CHECK(!fmvfo_load(1, 5) && fmvfo_mem(1) == 2, "an empty memory not loaded");

    /* V/M back to VFO mode: * stores back to that memory, with its name */
    fmvfo_to_vfo(1);
    char name[FMMEM_NAME + 1];
    fmvfo_name_of(1, fmvfo_store_slot(1), name);
    CHECK(fmvfo_mem(1) == -1 && fmvfo_store_slot(1) == 2 && !strcmp(name, "RPT 1"), "store back: %d '%s'",
          fmvfo_store_slot(1), name);
    CHECK(fmvfo_first(1) && fmvfo_mem(1) == 2, "V/M: the band's first memory");

    /* not while transmitting */
    busy = true;
    CHECK(fmvfo_store(1, 3, "X") != NULL && fmvfo_delete(1, 2) != NULL && fmmem_get(FMB_70CM, 2, &m), "busy");
    busy = false;

    /* the knob: memory mode the next memory, VFO mode a step round the band */
    CHECK(fmvfo_store(1, 7, "B") == NULL, "store 8");
    CHECK(fmvfo_load(1, 2), "load 3");
    fmvfo_tune(1, 1);
    CHECK(fmvfo_mem(1) == 7, "knob: the next memory (%d)", fmvfo_mem(1));
    fmvfo_to_vfo(1);
    fmvfo_set_hz(0, 174000000u);
    fmvfo_tune(0, 1);
    CHECK(cfg.fm.vfo[0].hz == fm_bands[FMB_2M].lo, "round the band: %lu", (unsigned long)cfg.fm.vfo[0].hz);

    /* delete: the memory shown and the one remembered forgotten */
    CHECK(fmvfo_load(1, 2) && fmvfo_delete(1, 2) == NULL && fmvfo_mem(1) == -1 && !fmmem_get(FMB_70CM, 2, &m), "delete");
    CHECK(fmvfo_store_slot(1) == 7, "deleted 3: the one remembered (8) stays (%d)", fmvfo_store_slot(1));

    /* B swaps 10 m <-> 70 cm; A has one band */
    CHECK(fmvfo_band_swap(0) < 0, "A swap");
    int nb = fmvfo_band_swap(1);
    CHECK(nb == FMB_10M && fm_band_of(cfg.fm.vfo[1].hz) == FMB_10M, "B swap to 10 m (%d)", nb);
    CHECK(fmvfo_mic() == 8, "mic default");

    /* put / del by band (the Workbench): checked, the name cleaned, a VFO showing the memory follows */
    fm_mem_t w = {433550000u, 0, 0, 0, 1, 0, 5, 0, {0}};
    CHECK(fmvfo_put(FMB_2M, 0, &w, "X") != NULL, "put: 70 cm into 2 m refused");
    w.shift_hz = -50000000;
    CHECK(fmvfo_put(FMB_70CM, 0, &w, "X") != NULL, "put: shift out of the band refused");
    w.shift_hz = -7600000;
    w.step = 9;
    CHECK(fmvfo_put(FMB_70CM, 0, &w, "X") != NULL, "put: no such step");
    w.step = 5;
    CHECK(fmvfo_put(FMB_70CM, 16, &w, "X") != NULL, "put: no memory 17");
    fmvfo_band_swap(1); /* B back on 70 cm */
    CHECK(fmvfo_put(FMB_70CM, 0, &w, "rpt a1 ") == NULL && fmmem_get(FMB_70CM, 0, &m) && !memcmp(m.name, "RPT A1\0", 7),
          "put 70 cm 1");
    CHECK(fmvfo_load(1, 0), "load it");
    w.hz = 438000000u;
    changed = 0;
    CHECK(fmvfo_put(FMB_70CM, 0, &w, "RPT B") == NULL && cfg.fm.vfo[1].hz == 438000000u && changed == 1,
          "put: the VFO showing it follows (%lu)", (unsigned long)cfg.fm.vfo[1].hz);
    busy = true;
    CHECK(fmvfo_put(FMB_70CM, 0, &w, "") != NULL && fmvfo_del(FMB_70CM, 0) != NULL, "not while transmitting");
    busy = false;
    CHECK(fmvfo_del(FMB_70CM, 0) == NULL && !fmmem_get(FMB_70CM, 0, &m) && fmvfo_mem(1) == -1, "del: memory mode left");

    printf("fmvfo: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
