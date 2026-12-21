/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The settings page (src/core/app.c) on an emulated MCU flash (tests/host): every older layout (v1-v4) read with
 * its values kept and the new fields at their defaults, the current one (v6) read back as saved, damaged pages
 * refused (defaults), out-of-range values mended, and a save of unchanged settings not erasing the page. The
 * Custom frequencies 1-4: names, the order the band steps through, a Custom one that is not set never chosen.
 *
 * run.sh: deps src/drivers/dsp.c src/radio/bandplan.c src/services/qlog/qlog.c tests/host/flash.c tests/host/rtos.c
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

/* An old page: the v5 struct's first `size` bytes (the layouts only grew), magic, and the CRC right after them. */
static void put_page(const settings_t *s, uint32_t magic, uint32_t size)
{
    uint8_t page[96];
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
    s.backlight = 1;
    s.uart_log = 0;
    s.cq_pick = PICK_STRONG;
    s.auto_cq = 1;
    s.tot_min = 9;
    s.bat_volts = 1;
    s.spk_off = 1;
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
        F(uart_log), F(cq_pick), F(auto_cq), F(tot_min), F(bat_volts), F(spk_off), F(sig_s),     F(qrg_hz),
        F(gps),    F(cq_slot),   F(agc),     F(rx),      F(drift),    F(region),   F(cw_pitch10), F(cw_filter), F(custom_hz[0]), F(custom_hz[1]),
        F(custom_hz[2]),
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
    CHECK(!settings_load() && cfg.band == 3 && cfg.power == PWR_LOW && cfg.region == REGION_1, "empty: not defaults");

    /* v6 (current): everything */
    put_page(&s, 0x46543806u, offsetof(settings_t, crc));
    CHECK(settings_load(), "v6 not read");
    expect(&s, sizeof s, "v6");

    CHECK(cw_pitch_hz() == 750 && cw_filter_hz() == 1200, "v6: CW pitch %d filter %d", cw_pitch_hz(), cw_filter_hz());

    /* CW pitch and filter (were reserved 0 in v5 and v6): 0 is the default 600 Hz / 500 Hz; out of range -> that */
    settings_t c = s;
    c.cw_pitch10 = 0;
    c.cw_filter = 0;
    put_page(&c, 0x46543806u, offsetof(settings_t, crc));
    CHECK(settings_load() && cw_pitch_hz() == CW_PITCH_DEFAULT && cw_filter_hz() == 500, "CW defaults: %d %d",
          cw_pitch_hz(), cw_filter_hz());
    c.cw_pitch10 = 90;
    c.cw_filter = CWF_TYPES;
    put_page(&c, 0x46543806u, offsetof(settings_t, crc));
    CHECK(settings_load() && cfg.cw_pitch10 == 0 && cfg.cw_filter == CWF_500, "CW out of range kept: %u %u",
          cfg.cw_pitch10, cfg.cw_filter);
    CHECK(cw_filter_by_hz(2200) == CWF_2200 && cw_filter_by_hz(2000) < 0, "cw_filter_by_hz");

    /* v5: up to region; Custom 2-4 not set */
    put_page(&s, 0x46543805u, offsetof(settings_t, custom_hz));
    CHECK(settings_load(), "v5 not read");
    expect(&s, offsetof(settings_t, custom_hz), "v5");

    /* v4: up to drift; drift, region at defaults */
    put_page(&s, 0x46543804u, offsetof(settings_t, drift));
    CHECK(settings_load(), "v4 not read");
    expect(&s, offsetof(settings_t, drift), "v4");

    /* v3: as v4, but band 4 was Custom */
    settings_t s3 = s;
    s3.band = 4;
    put_page(&s3, 0x46543803u, offsetof(settings_t, drift));
    CHECK(settings_load() && cfg.band == BAND_QRG && cfg.qrg_hz == s.qrg_hz, "v3 Custom: band %u", cfg.band);

    /* v2: up to qrg_hz; Custom 4 too */
    put_page(&s3, 0x46543802u, 44u);
    CHECK(settings_load() && cfg.band == BAND_QRG, "v2 not read (band %u)", cfg.band);
    s3.band = BAND_QRG;
    expect(&s3, 44u, "v2");

    /* v1: up to uart_log */
    put_page(&s, 0x46543801u, 36u);
    CHECK(settings_load(), "v1 not read");
    expect(&s, offsetof(settings_t, cq_pick), "v1");

    /* damaged: a bit off in the CRC, a band out of range, an unknown magic; v5 with a band v5 did not have */
    put_page(&s, 0x46543806u, offsetof(settings_t, crc));
    ((volatile uint8_t *)(uintptr_t)PAGE)[13] ^= 1;
    CHECK(!settings_load() && cfg.band == 3, "a damaged v6 page read");
    settings_t bad = s;
    bad.band = NBAND_SEL;
    put_page(&bad, 0x46543806u, offsetof(settings_t, crc));
    CHECK(!settings_load(), "band %u accepted", NBAND_SEL);
    bad.band = BAND_QRG + 1;
    put_page(&bad, 0x46543805u, offsetof(settings_t, custom_hz));
    CHECK(!settings_load(), "v5 with Custom 2 read");
    put_page(&s, 0x46543807u, offsetof(settings_t, crc));
    CHECK(!settings_load(), "an unknown version read");

    /* out of range in a valid page: mended */
    settings_t odd = s;
    odd.agc = 7;
    odd.cq_slot = 5;
    odd.rx = 9;
    odd.drift = 9;
    odd.region = 9;
    odd.custom_hz[1] = 999u;    /* out of range: not set */
    odd.band = BAND_QRG + 2;    /* Custom 3: that one */
    put_page(&odd, 0x46543806u, offsetof(settings_t, crc));
    CHECK(settings_load() && cfg.agc == AGC_CHIP && cfg.cq_slot == 0 && cfg.rx == RX_SI4732 &&
              cfg.drift == DRIFT_COSTAS && cfg.region == REGION_1 && cfg.custom_hz[1] == 0 && cfg.band == BAND_QRG,
          "not mended: agc %u slot %u rx %u drift %u region %u custom3 %u band %u", cfg.agc, cfg.cq_slot, cfg.rx,
          cfg.drift, cfg.region, cfg.custom_hz[1], cfg.band);

    /* Custom 1-4 */
    cfg = s; /* Custom 1 28.1, 2 24.93, 3 not set, 4 3.573 MHz */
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
    CHECK(!custom_set(0, 0) && !custom_set(4, 28000000u) && !custom_set(1, 1000000u) && custom_set(1, 0) &&
              cfg.custom_hz[0] == 0 && custom_set(2, 21074000u) && band_dial(BAND_QRG + 2) == 21074000u,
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
