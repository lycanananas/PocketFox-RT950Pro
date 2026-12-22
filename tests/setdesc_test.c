/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The choice settings' table (src/core/setdesc.c): every default allowed and named, the console's names and stored
 * values, the menu's steps round the list, unknown values mended to the default.
 *
 * run.sh: deps tests/host/rtos.c
 */
#include "app.h"
#include "bandplan.h"
#include "setdesc.h"
#include <stdio.h>
#include <string.h>

settings_t cfg;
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
    int n = 0;
    for (const setdesc_t *d; (d = setdesc_at(n)) != NULL; n++) {
        int names = 1;
        for (const char *p = d->names; *p; p++) {
            names += *p == ' ';
        }
        CHECK(names == d->n, "%s: %d names for %d values", d->key, names, d->n);
        CHECK(d->n >= 2 && d->n <= SD_MAX, "%s: %d values", d->key, d->n);
        bool def = false;
        for (int i = 0; i < d->n; i++) {
            def |= d->val[i] == d->def;
            for (int j = 0; j < i; j++) {
                CHECK(d->val[i] != d->val[j], "%s: %u twice", d->key, d->val[i]);
            }
        }
        CHECK(def, "%s: default %u not allowed", d->key, d->def);
        CHECK(setdesc_find(d->key) == d, "%s: not found", d->key);
        /* the menu goes round the list and back */
        setdesc_defaults();
        uint8_t v0 = setdesc_get(d);
        for (int i = 0; i < d->n; i++) {
            setdesc_step(d, 1);
        }
        CHECK(setdesc_get(d) == v0, "%s: round", d->key);
        setdesc_step(d, -1);
        setdesc_step(d, 1);
        CHECK(setdesc_get(d) == v0, "%s: back", d->key);
    }
    CHECK(n >= 20 && !setdesc_find("call") && !setdesc_at(-1), "table: %d", n);

    /* names, aliases and stored values; refused: cfg unchanged */
    const setdesc_t *cal = setdesc_find("calauto"), *tot = setdesc_find("tot"), *reg = setdesc_find("region");
    setdesc_defaults();
    CHECK(setdesc_parse(cal, "15") && cfg.cal_auto == CAL_15, "calauto 15");
    CHECK(setdesc_parse(cal, "on") && cfg.cal_auto == CAL_30, "calauto on");
    CHECK(setdesc_parse(cal, "2") && cfg.cal_auto == CAL_START, "calauto stored 2");
    CHECK(!setdesc_parse(cal, "7") && !setdesc_parse(cal, "") && !setdesc_parse(cal, "x") && cfg.cal_auto == CAL_START,
          "calauto refused");
    CHECK(setdesc_parse(tot, "10") && cfg.tot_min == 10 && setdesc_parse(tot, "off") && cfg.tot_min == 0, "tot");
    CHECK(!setdesc_parse(tot, "9") && !setdesc_parse(tot, "1") && cfg.tot_min == 0, "tot: minutes from the list only");
    CHECK(setdesc_parse(reg, "3") && cfg.region == REGION_3 && !setdesc_parse(reg, "0") && !setdesc_parse(reg, "4"),
          "region 1-3");
    CHECK(setdesc_parse(setdesc_find("power"), "High") && cfg.power == PWR_HIGH, "power High");
    CHECK(setdesc_parse(setdesc_find("cwtot"), "120") && cfg.cw_tot == 3, "cwtot 120 s");
    CHECK(setdesc_parse(setdesc_find("sidetone"), "off") && cfg.sidetone == 0 &&
              setdesc_parse(setdesc_find("sidetone"), "3") && cfg.sidetone == 3 &&
              !setdesc_parse(setdesc_find("sidetone"), "6"), "sidetone off, 1-5");
    CHECK(setdesc_parse(setdesc_find("light"), "25") && cfg.backlight == 25 && !setdesc_parse(setdesc_find("light"), "0") &&
              !setdesc_parse(setdesc_find("light"), "1"), "light: percent from the list only");
    CHECK(setdesc_parse(setdesc_find("cwkeyer"), "ultimatic") && cfg.cw_keyer == CWK_ULTIMATIC &&
              setdesc_parse(setdesc_find("start"), "last") && cfg.start_app == START_LAST, "keyer, start app");
    char u[80];
    setdesc_usage(setdesc_find("power"), u, sizeof u);
    CHECK(!strcmp(u, "power low|medium|high"), "usage: %s", u);
    setdesc_usage(cal, u, sizeof u);
    CHECK(!strcmp(u, "calauto off|start|15|30|60"), "usage: %s", u);
    setdesc_usage(setdesc_find("gps"), u, sizeof u);
    CHECK(!strcmp(u, "gps off|time|locator"), "usage: %s", u);

    /* the menu's order is the list's: sidetone off, 1 .. 5, round */
    cfg.sidetone = 5;
    setdesc_step(setdesc_find("sidetone"), 1);
    CHECK(cfg.sidetone == 0, "sidetone round: %u", cfg.sidetone);
    cfg.cw_keyer = CWK_IAMBIC_A;
    setdesc_step(setdesc_find("cwkeyer"), 1);
    CHECK(cfg.cw_keyer == CWK_ULTIMATIC, "keyer after Iambic A: %u", cfg.cw_keyer);

    /* read at start: unknown values to the default, known ones kept */
    setdesc_defaults();
    cfg.tot_min = 9;
    cfg.cw_tot = 0; /* older pages: 0 was 1 minute */
    cfg.region = REGION_2;
    cfg.drift = 17;
    setdesc_mend();
    CHECK(cfg.tot_min == 6 && cfg.cw_tot == 2 && cfg.region == REGION_2 && cfg.drift == DRIFT_COSTAS,
          "mend: tot %u cwtot %u region %u drift %u", cfg.tot_min, cfg.cw_tot, cfg.region, cfg.drift);

    printf("setdesc: %s (%d settings)\n", fails ? "FAIL" : "ok", n);
    return fails != 0;
}
