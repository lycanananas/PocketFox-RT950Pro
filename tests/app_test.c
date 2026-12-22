/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The settings page (src/core/app.c) on an emulated MCU flash (tests/host): the current layout (v8) read back as
 * saved, an older layout read as none (development: no migration, the defaults), damaged pages refused (defaults),
 * out-of-range values mended, the apps' last state kept, and a save of unchanged settings not erasing the page. The
 * Custom frequencies 1-4: names, the order the band steps through, a Custom one that is not set never chosen.
 *
 * run.sh: deps src/core/civil.c src/drivers/dsp.c src/apps/fm/fmtone.c src/radio/bandplan.c src/radio/hfrx.c src/services/qlog/qlog.c src/platform/iflash.c src/core/setdesc.c tests/host/flash.c tests/host/rtos.c src/radio/tuning.c
 */
#include "app.h"
#include "bandplan.h"
#include "dsp.h"
#include "flash.h"
#include "qlog.h"
#include "spiflash.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* the factory power table in the SPI flash: none here (stock values) */
void sf_read(uint32_t addr, uint8_t *buf, uint32_t n)
{
    (void)addr;
    memset(buf, 0xFF, n);
}

#define PAGE 0x080FF800u
static int fails;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL line %d: ", __LINE__);                                                                        \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

/* A page: the struct's first `size` bytes, magic, and the CRC right after them. */
static void put_page(const settings_t *s, uint32_t magic, uint32_t size)
{
    uint8_t page[sizeof(settings_t) + 8];
    memset(page, 0xFF, sizeof page);
    memcpy(page, s, size);
    memcpy(page, &magic, 4);
    uint32_t crc = dsp_crc32(0, page, size);
    memcpy(page + size, &crc, 4);
    memset((void *)(uintptr_t)PAGE, 0xFF, 2048);
    memcpy((void *)(uintptr_t)PAGE, page, sizeof page);
}

static settings_t sample(void)
{
    settings_t s;
    memset(&s, 0, sizeof s);
    strcpy(s.call, "SP9ABC");
    strcpy(s.grid, "JO90");
    s.band = 2;
    s.power = PWR_HIGH;
    s.tx_hz = 1234;
    s.cq_type = CQ_DX;
    s.auto_seq = 1;
    s.cal_auto = CAL_60;
    s.time_auto = 1;
    s.backlight = 50;
    s.uart_log = 0;
    s.cq_pick = PICK_STRONG;
    s.auto_cq = 1;
    s.tot_min = 10;
    s.bat_volts = 1;
    s.sig_s = 1;
    s.qrg_hz = 28100000u;
    s.gps = 1;
    s.cq_slot = 2;
    s.agc = AGC_SLOT;
    s.rx = RX_BK4829;
    s.drift = DRIFT_LINE;
    s.region = REGION_2;
    s.cw_pitch10 = 75;
    s.cw_filter = CWF_1200;
    s.custom_hz[0] = 24930000u;
    s.custom_hz[2] = 3573000u;
    s.mode_band[0] = 2;
    s.mode_band[1] = 1;
    s.mode_band[2] = BAND_QRG + 3;
    s.hf_rx = (hfrx_t){14205000u, HFRX_USB, 2, 0};
    s.hf_cw = (hfrx_t){28023000u, HFRX_CW, 1, -150};
    s.fm.vfo[0] = (fm_vfo_cfg_t){145500000u, 0, 0, 7, FMV_ACTIVE, 2, 4, 1};
    s.fm.vfo[1] = (fm_vfo_cfg_t){439125000u, -7600000, 13, 13, FMV_MUTE, 3, 7, 0};
    s.fm.active = 1;
    s.cw_wpm = 25;
    s.cw_weight = 55;
    s.cw_keyer = CWK_IAMBIC_A;
    s.cw_tot = 3;
    s.fm_tot = 5;
    s.sidetone = 2;
    s.cw_swap = 1;
    s.start_app = START_FM;
    return s;
}

/* the fields up to `upto` (an offset) as in s, the rest at the defaults */
static void expect(const settings_t *s, size_t upto, const char *what)
{
    settings_t d = cfg;
    settings_defaults();
    settings_t def = cfg;
    cfg = d;
    struct {
        const char *name;
        size_t off;
        long got, want, dflt;
    } f[] = {
#define F(x) {#x, offsetof(settings_t, x), (long)cfg.x, (long)s->x, (long)def.x}
        F(band),   F(power),     F(tx_hz),   F(cq_type), F(auto_seq), F(cal_auto), F(time_auto), F(backlight),
        F(uart_log), F(cq_pick), F(auto_cq), F(tot_min), F(bat_volts), F(sig_s),     F(qrg_hz),
        F(gps),    F(cq_slot),   F(agc),     F(rx),      F(drift),    F(region),   F(cw_pitch10), F(cw_filter), F(custom_hz[0]), F(custom_hz[1]),
        F(custom_hz[2]), F(mode_band[0]), F(mode_band[1]), F(mode_band[2]), F(hf_rx.hz), F(hf_rx.mode),
        F(hf_rx.step), F(hf_cw.hz), F(hf_cw.rit), F(fm.vfo[0].hz), F(fm.vfo[1].shift_hz), F(fm.vfo[1].tone_rx),
        F(fm.vfo[1].state), F(fm.active), F(fm.vfo[0].squelch), F(fm.vfo[1].squelch), F(cw_wpm), F(cw_weight), F(cw_keyer),
        F(sidetone), F(cw_swap), F(start_app),
#undef F
    };
    for (size_t i = 0; i < sizeof f / sizeof f[0]; i++) {
        long want = f[i].off < upto ? f[i].want : f[i].dflt;
        CHECK(f[i].got == want, "%s: %s %ld, want %ld", what, f[i].name, f[i].got, want);
    }
    CHECK(!strcmp(cfg.call, s->call) && !strcmp(cfg.grid, s->grid), "%s: call %s grid %s", what, cfg.call, cfg.grid);
}

int main(void)
{
    host_flash_init();
    qlog_init();
    settings_t s = sample();

    /* empty flash: defaults, false */
    CHECK(!settings_load() && cfg.band == 3 && cfg.power == PWR_HIGH && cfg.fm.vfo[1].squelch == FM_SQL_DEFAULT && cfg.region == REGION_1 && cfg.bat_volts == 1,
          "empty: not defaults");

    /* v11 (current): everything */
    put_page(&s, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(settings_load(), "v11 not read");
    expect(&s, sizeof s, "v11");

    CHECK(cw_pitch_hz() == 750 && cw_filter_hz() == 1200, "v11: CW pitch %d filter %d", cw_pitch_hz(), cw_filter_hz());

    /* CW pitch and filter: 0 is the default 600 Hz / 500 Hz; out of range -> that */
    settings_t c = s;
    c.cw_pitch10 = 0;
    c.cw_filter = 0;
    put_page(&c, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(settings_load() && cw_pitch_hz() == CW_PITCH_DEFAULT && cw_filter_hz() == 500, "CW defaults: %d %d",
          cw_pitch_hz(), cw_filter_hz());
    c.cw_pitch10 = 90;
    c.cw_filter = CWF_TYPES;
    put_page(&c, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(settings_load() && cfg.cw_pitch10 == 0 && cfg.cw_filter == CWF_500, "CW out of range kept: %u %u",
          cfg.cw_pitch10, cfg.cw_filter);
    CHECK(cw_filter_by_hz(2200) == CWF_2200 && cw_filter_by_hz(2000) < 0, "cw_filter_by_hz");

    /* an older layout (v10, the same size): not read, the defaults */
    put_page(&s, 0x4654380Au, offsetof(settings_t, crc));
    CHECK(!settings_load() && cfg.band == 3 && !cfg.call[0], "v11 read");

    /* the apps' last state out of range: that app's default (0) */
    settings_t h = s;
    h.hf_rx.mode = HFRX_CW;     /* CW is the CW app's */
    h.hf_cw.hz = 500000000u;    /* above 70 cm */
    h.mode_band[1] = BAND_QRG + 2; /* Custom 3 is not set */
    h.fm.vfo[0].state = 7;
    h.fm.vfo[1].squelch = 12; /* 0-9 */
    h.cw_keyer = 9;
    put_page(&h, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(settings_load() && cfg.hf_rx.hz == 0 && cfg.hf_cw.hz == 0 && cfg.mode_band[1] == s.band &&
              cfg.fm.vfo[0].hz == 0 && cfg.fm.vfo[1].hz == 0 && cfg.cw_keyer == CWK_IAMBIC_B,
          "last state not mended: hf %lu cw %lu band %u fm %lu keyer %u", (unsigned long)cfg.hf_rx.hz,
          (unsigned long)cfg.hf_cw.hz, cfg.mode_band[1], (unsigned long)cfg.fm.vfo[0].hz, cfg.cw_keyer);
    h = s;
    h.hf_rx.step = 40; /* a step the mode does not have: its first */
    h.hf_rx.rit = 500; /* RIT only in CW */
    put_page(&h, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(settings_load() && cfg.hf_rx.hz == s.hf_rx.hz && cfg.hf_rx.step == 0 && cfg.hf_rx.rit == 0,
          "hf step %u rit %d", cfg.hf_rx.step, cfg.hf_rx.rit);

    /* damaged: a bit off in the CRC, a band out of range, an unknown magic; v5 with a band v5 did not have */
    put_page(&s, 0x4654380Bu, offsetof(settings_t, crc));
    ((volatile uint8_t *)(uintptr_t)PAGE)[13] ^= 1;
    CHECK(!settings_load() && cfg.band == 3, "a damaged page read");
    settings_t bad = s;
    bad.band = NBAND_SEL;
    put_page(&bad, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(!settings_load(), "band %u accepted", NBAND_SEL);
    put_page(&s, 0x4654380Cu, offsetof(settings_t, crc));
    CHECK(!settings_load(), "an unknown version read");

    /* out of range in a valid page: mended */
    settings_t odd = s;
    odd.agc = 7;
    odd.cq_slot = 5;
    odd.rx = 9;
    odd.drift = 9;
    odd.region = 9;
    odd.custom_hz[1] = 999u;    /* out of range: not set */
    odd.band = BAND_QRG + 2;    /* Custom 3 is not set: the first start's band */
    put_page(&odd, 0x4654380Bu, offsetof(settings_t, crc));
    CHECK(settings_load() && cfg.agc == AGC_CHIP && cfg.cq_slot == 0 && cfg.rx == RX_SI4732 &&
              cfg.drift == DRIFT_COSTAS && cfg.region == REGION_1 && cfg.custom_hz[1] == 0 && cfg.band == BAND_DEFAULT,
          "not mended: agc %u slot %u rx %u drift %u region %u custom3 %u band %u", cfg.agc, cfg.cq_slot, cfg.rx,
          cfg.drift, cfg.region, cfg.custom_hz[1], cfg.band);

    /* Custom 1-4 */
    cfg = s; /* Custom 1 28.1, 2 24.93, 3 not set, 4 3.573 MHz */
    {
        char l1[8] = "jo90", l2[8] = "JO90ab", l3[8] = "JO9", l4[8] = "SA00", l5[8] = "JO90AZ", l6[8] = "JO9A";
        CHECK(locator_norm(l1) && !strcmp(l1, "JO90") && locator_norm(l2) && !strcmp(l2, "JO90AB") &&
                  !locator_norm(l3) && !locator_norm(l4) && !locator_norm(l5) && !locator_norm(l6),
              "locator_norm");
        strcpy(cfg.grid, "JO90AB");
        CHECK(!strcmp(my_locator4(), "JO90"), "my_locator4 %s", my_locator4());
        strcpy(cfg.grid, "XX");
        CHECK(!strcmp(my_locator4(), ""), "my_locator4 of no locator");
        int y, m, d;
        utc_civil(utc_days(2028, 2, 29), &y, &m, &d);
        CHECK(utc_days(1970, 1, 1) == 0 && y == 2028 && m == 2 && d == 29, "civil dates");
        CHECK(utc_date_ok(2028, 2, 29) && !utc_date_ok(2027, 2, 29) && !utc_date_ok(2100, 1, 1) &&
                  !utc_date_ok(2026, 4, 31) && utc_date_ok(2000, 2, 29),
              "utc_date_ok");
    }
    CHECK(!strcmp(band_name(BAND_QRG), "Custom 1") && !strcmp(band_name(BAND_QRG + 3), "Custom 4") &&
              band_dial(BAND_QRG + 1) == 24930000u && band_dial(BAND_QRG + 2) == 0,
          "custom names or dials");
    int b = 3, seen[NBAND_SEL] = {0}, steps = 0;
    do {
        b = band_step(b, 1);
        seen[b]++;
        steps++;
    } while (b != 3 && steps < 40);
    CHECK(steps == NBAND_SEL - 1 && !seen[BAND_QRG + 2] && seen[BAND_QRG + 3] == 1 && band_step(BAND_QRG + 3, 1) == 4 &&
              band_step(4, -1) == BAND_QRG + 3 && band_step(BAND_QRG + 1, 1) == BAND_QRG + 3,
          "band_step: %d steps round, Custom 3 seen %d", steps, seen[BAND_QRG + 2]);
    CHECK(!custom_set(4, 28000000u) && !custom_set(1, 1000000u) && custom_set(1, 0) && cfg.custom_hz[0] == 0 &&
              custom_set(2, 21074000u) && band_dial(BAND_QRG + 2) == 21074000u && custom_set(0, 0) &&
              band_dial(BAND_QRG) == 0, /* Custom 1 too can be cleared */
          "custom_set");

    /* save and read back; a second save of the same settings leaves the page alone */
    memset((void *)(uintptr_t)PAGE, 0xFF, 2048);
    cfg = s;
    CHECK(settings_save(), "save failed");
    uint32_t e = host_flash_erases();
    CHECK(settings_save() && host_flash_erases() == e, "an unchanged save erased the page");
    settings_defaults();
    CHECK(settings_load(), "saved page not read");
    expect(&s, sizeof s, "saved");

    printf("app: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
