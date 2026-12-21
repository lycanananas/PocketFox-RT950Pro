/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Debug console on the programming cable (115200 8N1): one command per line, replies end with "OK" or "ERR ...".
 * Decodes (D lines) and slot summaries (S lines) are printed as they come when cfg.uart_log is on. */
#include "spiflash.h"
#include "battery.h"
#include "app.h"
#include "gps.h"
#include "board.h"
#include "console.h"
#include "keys.h"
#include "qlog.h"
#include "qso.h"
#include "radio.h"
#include "bk4829.h"
#include "bkrx.h"
#include "eopb0.h"
#include "mem.h"
#include "memsetup.h"
#include "rfpath.h"
#include "rx.h"
#include "wsprrx.h"
#include "si4732.h"
#include "sivfo.h"
#include "agc.h"
#include "dedrift.h"
#include "ftxdec.h"
#include "ssbpatch.h"
#include "txleak.h"
#include "bandplan.h"
#include "capture.h"
#include "ui.h"
#include "apps.h"
#include "hfrx.h"
#include "at32f403a_407.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>

#define LINE_MAX 128
#define ARGS_MAX 10

typedef struct {
    int argc;
    char *argv[ARGS_MAX];
} args_t;

#define OUT(...) console_printf(__VA_ARGS__)

static void ok(void) { console_puts("OK\r\n"); }
static void err(const char *why) { OUT("ERR %s\r\n", why); }
static const char *arg(const args_t *a, int i) { return i < a->argc ? a->argv[i] : ""; }

/* A setting's value: a number 0..n-1, or one of the words in `names` (one entry per value, separated by spaces;
 * aliases of one value separated by '|', e.g. "off|no on|yes"). -1 if it is neither. */
static int choice(const char *v, int n, const char *names)
{
    if (*v >= '0' && *v <= '9') {
        char *end;
        long x = strtol(v, &end, 10);
        if (*end == 0) {
            return x < n ? (int)x : -1;
        }
        /* not a number ("1st"): a name */
    }
    size_t len = strlen(v);
    int i = 0;
    for (const char *p = names; *p && i < n;) {
        size_t w = strcspn(p, "| ");
        if (w == len && !strncmp(p, v, len)) {
            return i;
        }
        p += w;
        if (*p == ' ') {
            i++;
        }
        if (*p) {
            p++;
        }
    }
    return -1;
}

static bool parse_u64(const char *s, uint64_t *v)
{
    char *e;
    if (!*s) {
        return false;
    }
    *v = strtoull(s, &e, 0);
    return *e == 0;
}

static const char *state_name(radio_state_t s)
{
    static const char *const n[] = {"init", "rx", "tx", "cal", "error"};
    return (unsigned)s < 5u ? n[s] : "?";
}

static void cmd_help(const args_t *a);

/* temp: the MCU's temperature sensor; the change since the first reading is what counts (src/drivers/capture.h) */
static void cmd_temp(const args_t *a)
{
    (void)a;
    static int first_mv = -1;
    static uint32_t first_s;
    int mv = capture_temp_mv();
    if (mv < 0) {
        err("temperature sensor not ready");
        return;
    }
    uint32_t now_s = xTaskGetTickCount() / configTICK_RATE_HZ;
    if (first_mv < 0) {
        first_mv = mv;
        first_s = now_s;
    }
    int c = 25 + (1280 - mv) * 10 / 43;     /* C from the typical V25 1.28 V, 4.26 mV per C (it falls as it warms) */
    int d10 = (first_mv - mv) * 1000 / 426; /* 0.1 C since the first reading */
    int a10 = d10 < 0 ? -d10 : d10;
    OUT("temp %d mV, about %d C (chips differ by up to 20 C), %c%d.%d C since %lu s ago\r\n", mv, c,
        d10 < 0 ? '-' : '+', a10 / 10, a10 % 10, (unsigned long)(now_s - first_s));
    ok();
}

/* mode [ft8|ft4|wspr]: the digital mode app that runs (as on Home) */
static void cmd_mode(const args_t *a)
{
    if (a->argc > 1) {
        int app = !strcasecmp(a->argv[1], "ft8") ? APP_FT8 : !strcasecmp(a->argv[1], "ft4") ? APP_FT4
                  : !strcasecmp(a->argv[1], "wspr")                                         ? APP_WSPR
                                                                                            : -1;
        if (app < 0) {
            err("mode [ft8|ft4|wspr]");
            return;
        }
        ui_run_app(app);
        vTaskDelay(pdMS_TO_TICKS(100)); /* the receiver takes the mode at its next chunk */
    }
    if (wspr_rx_on()) {
        wspr_stat_t s = wspr_stats();
        OUT("mode wspr, period %ld rows %u, last %ld dec %u cand %u ms %u\r\n", (long)s.period, s.rows,
            (long)s.last_period, s.last_dec, s.last_cands, s.last_ms);
    } else {
        OUT("mode %s, slot %lu ms\r\n", rx_ft4() ? "ft4" : "ft8", (unsigned long)rx_slot_ms());
    }
    ok();
}

/* hfrx [on|off] | hfrx <Hz> [am|usb|lsb] [step Hz]: the HF receiver (src/radio/hfrx.h) */
static void cmd_hfrx(const args_t *a)
{
    hfrx_t s = radio_hfrx_get();
    if (a->argc > 1 && (!strcmp(a->argv[1], "on") || !strcmp(a->argv[1], "off"))) {
        ui_run_app(!strcmp(a->argv[1], "on") ? APP_HFRX : APP_FT8);
    } else if (a->argc > 1) {
        unsigned long hz = strtoul(a->argv[1], NULL, 10);
        if (hz < HFRX_MIN_HZ || hz > HFRX_MAX_HZ) {
            err("hfrx [on|off] | hfrx <150000-30000000 Hz> [am|usb|lsb|cw] [step Hz]");
            return;
        }
        for (int m = 0; a->argc > 2 && m < HFRX_MODES; m++) {
            if (!strcasecmp(a->argv[2], hfrx_mode_name(m))) {
                hfrx_set_mode(&s, m);
            }
        }
        s.hz = (uint32_t)hz;
        if (a->argc > 4 && !strcmp(a->argv[3], "step")) {
            int n;
            const uint32_t *t = hfrx_steps(s.mode, &n);
            for (int i = 0; i < n; i++) {
                if (t[i] == strtoul(a->argv[4], NULL, 10)) {
                    s.step = (uint8_t)i;
                }
            }
        }
        radio_hfrx_set(&s);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    radio_status_t rs = radio_status();
    int b = hfrx_band_of(s.hz);
    OUT("hfrx %s %lu %s step %lu band %s rssi %u snr %u err %d\r\n", radio_hfrx_on() ? "on" : "off",
        (unsigned long)s.hz, hfrx_mode_name(s.mode), (unsigned long)hfrx_step_hz(&s), b >= 0 ? hfrx_bands[b].name : "-",
        rs.rssi, rs.rx_snr, radio_hfrx_err());
    ok();
}

/* cw send <text> | cw wpm <5-40> | cw weight <30-70> | cw: the test keyer (HF receiver in CW mode) */
static void cmd_cw(const args_t *a)
{
    if (a->argc > 2 && !strcmp(a->argv[1], "send")) {
        char t[64] = "";
        for (int i = 2; i < a->argc; i++) {
            size_t n = strlen(t);
            snprintf(t + n, sizeof t - n, "%s%s", i > 2 ? " " : "", a->argv[i]);
        }
        if (!radio_cw_send(t)) {
            err(radio_hfrx_on() ? "cw: still sending" : "cw: run the HF receiver (hfrx on, mode cw)");
            return;
        }
    } else if (a->argc > 2 && !strcmp(a->argv[1], "wpm")) {
        radio_cw_speed(atoi(a->argv[2]), 0);
    } else if (a->argc > 2 && !strcmp(a->argv[1], "weight")) {
        radio_cw_speed(0, atoi(a->argv[2]));
    } else if (a->argc > 1) {
        err("cw send <text> | cw wpm <5-40> | cw weight <30-70>");
        return;
    }
    int wpm, weight;
    bool busy;
    const char *e;
    radio_cw_get(&wpm, &weight, &busy, &e);
    OUT("cw wpm %d weight %d %s last %s\r\n", wpm, weight, busy ? "sending" : "idle", e ? e : "ok");
    ok();
}

/* a name as one console word: spaces as _ (the HIL tests read "app HF_receiver") */
static void word_of(char *out, size_t n, const char *s)
{
    snprintf(out, n, "%s", s);
    for (char *c = out; *c; c++) {
        if (*c == ' ') {
            *c = '_';
        }
    }
}

static void cmd_info(const args_t *a)
{
    (void)a;
    char hms[9];
    uint64_t u = utc_ms();
    utc_hms(u, hms);
    radio_status_t rs = radio_status();
    OUT("fw %s %s\r\n", FW_NAME, FW_VERSION);
    OUT("utc %s %s s %lu.%03lu slot %ld pos %lu\r\n", hms, utc_valid() ? "set" : "unset", (unsigned long)(u / 1000u),
        (unsigned long)(u % 1000u), (long)(u / RX_SLOT_MS), (unsigned long)(u % RX_SLOT_MS));
    OUT("band %u %s %lu path %s relay_sw %lu\r\n", cfg.band, band_name(cfg.band), (unsigned long)band_dial(cfg.band),
        path_name(path_get()), (unsigned long)path_relay_switches());
    OUT("battery %u mV %u %%\r\n", battery_mv(), battery_pct(battery_mv()));
    OUT("power %s drive 0x%02X (%s table)\r\n", power_names[cfg.power], power_drive(cfg.power, band_dial(cfg.band)),
        power_table_factory() ? "factory" : "default");
    const uint8_t *sp;
    uint32_t sn;
    if (ssbpatch_get(&sp, &sn)) {
        const uint8_t *h = ssbpatch_sha256();
        OUT("ssb patch %lu bytes sha256 %02x%02x%02x%02x%02x%02x%02x%02x...\r\n", (unsigned long)sn, h[0], h[1], h[2], h[3],
            h[4], h[5], h[6], h[7]);
    } else {
        OUT("ssb patch none (install with the patch)\r\n");
    }
    gps_status_t gs = gps_status();
    OUT("gps %s%s sats %u locator %s clock set %lu times, last %+ld ms (clock from %s)\r\n",
        gs.on ? (gs.fix ? "fix" : gs.heard ? "searching" : "no data") : "off", "", gs.sats, gs.grid[0] ? gs.grid : "-",
        (unsigned long)gs.sets, (long)gs.last_ms, utc_source_name());
    OUT("radio %s last_err %s si_corr %ld\r\n", state_name(rs.state), rs.err ? rs.err : "-", (long)si_corr_ppb());
    char app[16], ask[16];
    word_of(app, sizeof app, ui_app_name());
    word_of(ask, sizeof ask, ui_ask_name());
    OUT("ui screen %s app %s ask %s region %d\r\n", ui_screen_name(), app, ask, settings_region() + 1);
    ok();
}

/* time <unix ms>: set UTC; time: show */
static void cmd_time(const args_t *a)
{
    uint64_t ms;
    if (a->argc > 1) {
        if (!parse_u64(a->argv[1], &ms) || ms < 1600000000000ull) {
            err("time <unix ms>");
            return;
        }
        utc_set(ms);
    }
    char hms[9];
    utc_hms(utc_ms(), hms);
    uint64_t u = utc_ms();
    OUT("utc %s %lu.%03lu\r\n", hms, (unsigned long)(u / 1000u), (unsigned long)(u % 1000u));
    ok();
}

/* key <name> [long|release|<knob steps>] */
static void cmd_key(const args_t *a)
{
    key_id_t k;
    if (!key_parse(arg(a, 1), &k)) {
        err("key <0-9|star|hash|menu|ok|back|up|down|left|right|abc|vm|ptt|knob> [long|<steps>]");
        return;
    }
    if (k == K_KNOB) {
        int n = atoi(arg(a, 2));
        if (n == 0) {
            n = 1;
        }
        for (int i = 0; i < abs(n); i++) {
            keys_inject((key_ev_t){K_KNOB, KE_TURN, (int8_t)(n > 0 ? 1 : -1)});
        }
    } else {
        keys_inject((key_ev_t){(uint8_t)k, KE_PRESS, 0});
        if (!strcmp(arg(a, 2), "long")) {
            keys_inject((key_ev_t){(uint8_t)k, KE_LONG, 0});
        }
        keys_inject((key_ev_t){(uint8_t)k, KE_RELEASE, 0});
    }
    ok();
}

/* A band's name as typed: case and spaces ignored ("custom2" is Custom 2). */
static bool name_is(const char *typed, const char *name)
{
    while (*typed || *name) {
        if (*name == ' ') {
            name++;
            continue;
        }
        if (tolower((unsigned char)*typed) != tolower((unsigned char)*name)) {
            return false;
        }
        typed++;
        name++;
    }
    return true;
}

/* band [160m..10m|custom1-4|0-13] | band custom [1-4] <kHz> */
static void cmd_band(const args_t *a)
{
    if (a->argc > 2 && (!strcasecmp(a->argv[1], "custom") || !strcasecmp(a->argv[1], "qrg"))) {
        int i = a->argc > 3 ? atoi(a->argv[2]) - 1 : 0;
        uint32_t khz = (uint32_t)strtoul(a->argv[a->argc > 3 ? 3 : 2], NULL, 10);
        if (i < 0 || i >= NCUSTOM || khz < QRG_MIN_HZ / 1000u || khz > QRG_MAX_HZ / 1000u) {
            err("band custom [1-4] <1800-30000 kHz> (TX from 18000)");
            return;
        }
        radio_set_custom(i, khz * 1000u, true);
        vTaskDelay(pdMS_TO_TICKS(100));
    } else if (a->argc > 1) {
        int b = -1;
        for (int i = 0; i < NBAND_SEL; i++) {
            if (name_is(a->argv[1], band_name(i)) || (i == BAND_QRG && !strcasecmp(a->argv[1], "custom"))) {
                b = i;
            }
        }
        if (b < 0 && a->argv[1][0] >= '0' && a->argv[1][0] <= '9') {
            b = atoi(a->argv[1]);
        }
        if (b < 0 || b >= NBAND_SEL || !band_dial(b)) {
            err("band <160m|80m|60m|40m|30m|20m|17m|15m|12m|10m|custom1-4|0-13> | band custom [1-4] <kHz>");
            return;
        }
        radio_set_band(b);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    OUT("band %u %s %lu tx %s%s\r\n", cfg.band, band_name(cfg.band), (unsigned long)band_dial(cfg.band),
        band_tx_ok(cfg.band) ? "ok" : "no (receive-only band)", band_dial(cfg.band) < QRG_TESTED_HZ ? " untested" : "");
    ok();
}

/* dectune [min osd sub ap [nsync early]]: the decoder's knobs, for tests (not saved) */
static void cmd_dectune(const args_t *a)
{
    if (a->argc >= 5) {
        rx_dec_min = atoi(arg(a, 1));
        rx_dec_osd = atoi(arg(a, 2));
        rx_dec_sub = atoi(arg(a, 3));
        rx_dec_ap = atoi(arg(a, 4));
    }
    if (a->argc >= 7) {
        ftxdec_nsync_min = atoi(arg(a, 5));
        ftxdec_ldpc_early = atoi(arg(a, 6));
    }
    if (a->argc >= 8) {
        rx_dec_skip = atoi(arg(a, 7));
    }
    if (a->argc >= 9) {
        ftxdec_side = atoi(arg(a, 8));
    }
    OUT("min %d osd %d sub %d ap %d nsync %d early %d skip %d side %d\r\n", rx_dec_min, rx_dec_osd, rx_dec_sub,
        rx_dec_ap, ftxdec_nsync_min, ftxdec_ldpc_early, rx_dec_skip, ftxdec_side);
    ok();
}

/* usd: the MCU's user system data (option bytes, 48 B at 0x1FFFF800) and the flash controller's view of them.
 * Read only: nothing here unlocks or writes the flash. */
static void cmd_usd(const args_t *a)
{
    (void)a;
    const volatile uint16_t *u = (const volatile uint16_t *)USD_BASE;
    static const char *const nm[] = {"fap",   "ssb",   "data0", "data1", "epp0",  "epp1",  "epp2",  "epp3",
                                     "eopb0", "rsv",   "data2", "data3", "data4", "data5", "data6", "data7"};
    for (uint32_t i = 0; i < 24u; i++) {
        uint16_t v = u[i];
        uint8_t lo = (uint8_t)v, inv = (uint8_t)(v >> 8);
        OUT("usd %02lX %-5s %02X/%02X%s\r\n", (unsigned long)(i * 2u), i < 16u ? nm[i] : "key", lo, inv,
            (uint8_t)~lo == inv ? "" : "  (inverse mismatch)");
    }
    uint32_t r = FLASH->usd;
    OUT("flash_usd %08lX usderr %lu fap %lu wdt_ato_en %lu depslp_rst %lu stdby_rst %lu btopt %lu d0 %02lX d1 %02lX\r\n",
        (unsigned long)r, (unsigned long)(r & 1u), (unsigned long)(r >> 1 & 1u), (unsigned long)(r >> 2 & 1u),
        (unsigned long)(r >> 3 & 1u), (unsigned long)(r >> 4 & 1u), (unsigned long)(r >> 5 & 1u),
        (unsigned long)(r >> 10 & 0xFFu), (unsigned long)(r >> 18 & 0xFFu));
    OUT("slib_sts0 %08lX slib_sts1 %08lX epps %08lX\r\n", (unsigned long)FLASH->slib_sts0,
        (unsigned long)FLASH->slib_sts1, (unsigned long)FLASH->epps);
    OUT("flash_size %u KB ram %s\r\n", (unsigned)*(const volatile uint16_t *)0x1FFFF7E0u,
        (u[8] & 1u) ? "96 KB (eopb0 bit 0 = 1)" : "224 KB (eopb0 bit 0 = 0)");
    ok();
}

/* ram [96 yes]: RAM size (src/platform/mem.h). PocketFox runs only with 224 KB. Without arguments: the size, the heap.
 * "96 yes" (a test): ask for 96 KB at the next start and restart now (src/platform/memsetup.h); that start writes 96 KB and
 * restarts, and the one after switches back to 224 KB. Before the original firmware use the memory tool instead. */
static void cmd_ram(const args_t *a)
{
    if (a->argc < 2) {
        OUT("ram 224 KB, ram2 static %lu heap %lu free %u min %u\r\n", (unsigned long)mem_ram2_static(),
            (unsigned long)mem_heap_size(), (unsigned)xPortGetFreeHeapSize(),
            (unsigned)xPortGetMinimumEverFreeHeapSize());
        ok();
        return;
    }
    if (strcmp(arg(a, 1), "96") != 0 || strcmp(arg(a, 2), "yes") != 0) {
        err("ram 96 yes");
        return;
    }
    txleak_stop();
    flash_write_begin();
    bool done = memsetup_request(false);
    flash_write_end();
    if (!done) {
        err("flash write failed");
        return;
    }
    OUT("96 KB at the next start; restarting\r\n");
    ok();
    vTaskDelay(pdMS_TO_TICKS(100));
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}

/* wfosr [1|2]: (test) decoder frequency steps 6.25 / 3.125 Hz (2 needs 224 KB) */
static void cmd_wfosr(const args_t *a)
{
    if (a->argc > 1 && !rx_set_fosr(atoi(arg(a, 1)))) {
        err("1, or 2 with 224 KB of SRAM");
        return;
    }
    OUT("wfosr %d\r\n", rx_fosr());
    ok();
}

/* sfread <addr> <len>: read the radio's SPI flash (read only: the driver has no write command), for a backup of the
 * factory data. Lines "F <addr hex> <base64 of up to 48 bytes>", then "crc32 <hex> len <n>". */
static void cmd_sfread(const args_t *a)
{
    uint32_t addr = (uint32_t)strtoul(arg(a, 1), NULL, 0);
    uint32_t len = (uint32_t)strtoul(arg(a, 2), NULL, 0);
    uint32_t size = sf_size(sf_jedec());
    if (!size || !len || addr >= size || len > size - addr) {
        err("sfread <addr> <len> (inside the SPI flash)");
        return;
    }
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t crc = 0xFFFFFFFFu;
    uint8_t buf[48];
    char line[16 + 64 + 4];
    for (uint32_t off = 0; off < len; off += sizeof buf) {
        uint32_t n = len - off < sizeof buf ? len - off : sizeof buf;
        sf_read(addr + off, buf, n);
        for (uint32_t i = 0; i < n; i++) {
            crc ^= buf[i];
            for (int k = 0; k < 8; k++) {
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
        }
        int p = snprintf(line, sizeof line, "F %06lX ", (unsigned long)(addr + off));
        for (uint32_t i = 0; i < n; i += 3) {
            uint32_t v = (uint32_t)buf[i] << 16 | (i + 1 < n ? (uint32_t)buf[i + 1] << 8 : 0) | (i + 2 < n ? buf[i + 2] : 0);
            line[p++] = b64[v >> 18 & 63];
            line[p++] = b64[v >> 12 & 63];
            line[p++] = i + 1 < n ? b64[v >> 6 & 63] : '=';
            line[p++] = i + 2 < n ? b64[v & 63] : '=';
        }
        line[p++] = '\r';
        line[p++] = '\n';
        console_write(line, (size_t)p);
    }
    OUT("crc32 %08lx len %lu\r\n", (unsigned long)~crc, (unsigned long)len);
    ok();
}

/* tune [on|off]: steady carrier for an antenna tuner, 30 s at most */
static void cmd_tune(const args_t *a)
{
    const char *v = arg(a, 1);
    if (!strcmp(v, "on")) {
        radio_tune(true);
    } else if (!strcmp(v, "off")) {
        radio_tune(false);
    } else if (v[0]) {
        err("tune [on|off]");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    int32_t left = radio_tune_left_ms();
    if (left >= 0) {
        OUT("tune on, %ld ms left\r\n", (long)left);
    } else {
        OUT("tune off\r\n");
    }
    ok();
}

static void cmd_cal(const args_t *a)
{
    if (!strcmp(arg(a, 1), "now")) {
        radio_calibrate();
    } else if (!strcmp(arg(a, 1), "mode")) {
        int d = (int)strtol(arg(a, 2), NULL, 0);
        if (d > 0x64) {
            err("cal mode <-1 | PA drive <= 0x64>");
            return;
        }
        radio_cal_mode(d);
    }
    for (int b = 0; b < NBAND_SEL; b++) {
        OUT("cal %s valid %u ppb %ld hz %d when %lu\r\n", band_name(b), bandcal[b].valid, (long)bandcal[b].ppb,
            bandcal[b].hz, (unsigned long)bandcal[b].when_s);
    }
    radio_status_t rs = radio_status();
    OUT("cal last_err_hz %ld %ld %ld\r\n", (long)rs.cal_hz[0], (long)rs.cal_hz[1], (long)rs.cal_hz[2]);
    ok();
}

/* set <name> <value>; set: show all */
static void cmd_set(const args_t *a)
{
    const char *k = arg(a, 1), *v = arg(a, 2);
    if (a->argc >= 3) {
        if (!strcmp(k, "call") && strlen(v) < sizeof cfg.call) {
            strcpy(cfg.call, v);
        } else if (!strcmp(k, "grid") && strlen(v) < sizeof cfg.grid) {
            strcpy(cfg.grid, v);
        } else if (!strcmp(k, "power")) {
            int c = choice(v, PWR_LEVELS, "low|Low medium|Medium high|High");
            if (c < 0) {
                err("power 0-2 (low|medium|high)");
                return;
            }
            cfg.power = (uint8_t)c;
        } else if (!strcmp(k, "txhz")) {
            int hz = atoi(v);
            if (hz != 0 && (hz < 200 || hz > 2400)) {
                err("txhz 0 (auto) or 200-2400");
                return;
            }
            cfg.tx_hz = (uint16_t)hz;
            if (hz) {
                qso_set_hz((uint16_t)hz);
            }
        } else if (!strcmp(k, "cq")) {
            int c = choice(v, CQ_TYPES, "");
            if (c < 0) {
                err("cq 0-3 (CQ, CQ DX, CQ POTA, CQ TEST)");
                return;
            }
            cfg.cq_type = (uint8_t)c;
        } else if (!strcmp(k, "autoseq")) {
            int c = choice(v, 2, "off on");
            if (c < 0) {
                err("autoseq 0|1 (off|on)");
                return;
            }
            cfg.auto_seq = (uint8_t)(c);
        } else if (!strcmp(k, "calauto")) {
            /* off, start (start-up and band change only), or that and every 15/30/60 min; 0-4 as stored */
            int c = !strcmp(v, "15") ? CAL_15 : !strcmp(v, "30") ? CAL_30 : !strcmp(v, "60") ? CAL_60
                                                                           : choice(v, CAL_TYPES, "off on start");
            if (c < 0) {
                err("calauto off|start|15|30|60 (stored: 0 off, 1 30, 2 start, 3 15, 4 60)");
                return;
            }
            cfg.cal_auto = (uint8_t)(c);
        } else if (!strcmp(k, "timeauto")) {
            int c = choice(v, 2, "off on");
            if (c < 0) {
                err("timeauto 0|1 (off|on)");
                return;
            }
            cfg.time_auto = (uint8_t)(c);
        } else if (!strcmp(k, "light")) {
            int c = choice(v, 2, "off on");
            if (c < 0) {
                err("light 0|1 (off|on)");
                return;
            }
            cfg.backlight = (uint8_t)(c);
        } else if (!strcmp(k, "speaker")) {
            int c = choice(v, 2, "off on");
            if (c < 0) {
                err("speaker 0|1 (off|on)");
                return;
            }
            cfg.spk_off = (uint8_t)(c == 0);
        } else if (!strcmp(k, "signal")) {
            int c = choice(v, 2, "dbm|dBm s|S");
            if (c < 0) {
                err("signal dbm|s");
                return;
            }
            cfg.sig_s = (uint8_t)c;
        } else if (!strcmp(k, "gps")) {
            int m = choice(v, GPS_MODES, "off time locator|time+locator");
            if (m < 0) {
                err("gps off|time|locator");
                return;
            }
            cfg.gps = (uint8_t)m;
        } else if (!strcmp(k, "bat")) {
            int c = choice(v, 2, "percent volts|voltage");
            if (c < 0) {
                err("bat percent|volts");
                return;
            }
            cfg.bat_volts = (uint8_t)c;
        } else if (!strcmp(k, "uart")) {
            int c = choice(v, 2, "off on");
            if (c < 0) {
                err("uart 0|1 (off|on)");
                return;
            }
            cfg.uart_log = (uint8_t)(c);
        } else if (!strcmp(k, "freq") || !strncmp(k, "custom", 6)) {
            /* freq = custom1 (kept from before Custom 2-4) */
            int i = k[0] == 'f' ? 0 : atoi(k + 6) - 1;
            uint32_t khz = (uint32_t)strtoul(v, NULL, 10);
            if (i < 0 || i >= NCUSTOM || (khz && (khz < QRG_MIN_HZ / 1000u || khz > QRG_MAX_HZ / 1000u)) ||
                !radio_set_custom(i, khz * 1000u, false)) {
                err("custom1-4 1800-30000 (kHz; TX 18000 up); custom2-4 0: not set (not the one in use); freq = custom1");
                return;
            }
        } else if (!strcmp(k, "pick")) {
            int c = choice(v, PICK_TYPES, "best farthest strongest first");
            if (c < 0) {
                err("pick 0-3 (best|farthest|strongest|first)");
                return;
            }
            cfg.cq_pick = (uint8_t)c;
        } else if (!strcmp(k, "autocq")) {
            int c = choice(v, 2, "off on");
            if (c < 0) {
                err("autocq 0|1 (off|on)");
                return;
            }
            cfg.auto_cq = (uint8_t)(c);
        } else if (!strcmp(k, "cqslot")) {
            int c = choice(v, 3, "next 1st 2nd");
            if (c < 0) {
                err("cqslot 0|1|2 (next|1st|2nd)");
                return;
            }
            cfg.cq_slot = (uint8_t)c;
            if (c) {
                qso_set_parity(c - 1);
            }
        } else if (!strcmp(k, "agc")) {
            int c = choice(v, AGC_TYPES, "chip slot");
            if (c < 0) {
                err("agc 0|1 (chip|slot)");
                return;
            }
            cfg.agc = (uint8_t)c; /* the radio task applies it within 10 ms */
        } else if (!strcmp(k, "drift")) {
            int c = choice(v, DRIFT_TYPES, "costas line piecewise off");
            if (c < 0) {
                err("drift 0-3 (costas|line|piecewise|off)");
                return;
            }
            cfg.drift = (uint8_t)c; /* from the next slot's decode */
        } else if (!strcmp(k, "rx")) {
            int c = choice(v, RX_CHIPS, "si bk");
            if (c < 0) {
                err("rx 0|1 (si|bk)");
                return;
            }
            cfg.rx = (uint8_t)c; /* the radio task retunes within 10 ms */
        } else if (!strcmp(k, "region")) {
            int c = (v[0] >= '1' && v[0] <= '3' && !v[1]) ? v[0] - '1' : -1; /* 1-3, not choice()'s 0-based */
            if (c < 0) {
                err("region 1|2|3 (IARU region: band edges for TX)");
                return;
            }
            cfg.region = (uint8_t)c;
        } else if (!strcmp(k, "tot")) {
            int m = atoi(v);
            cfg.tot_min = (uint8_t)(m < 0 ? 0 : m > 60 ? 60 : m);
        } else {
            err("set <call|grid|power|txhz|cq|autoseq|calauto|timeauto|light|bat|speaker|signal|uart|freq|custom1-4|pick|autocq|tot|gps|cqslot|agc|rx|drift|region> <value>");
            return;
        }
    }
    OUT("call %s grid %s band %u power %s txhz %u cq %s autoseq %u calauto %u timeauto %u light %u uart %u\r\n",
        cfg.call, cfg.grid, cfg.band, power_names[cfg.power], cfg.tx_hz, cq_names[cfg.cq_type], cfg.auto_seq,
        cfg.cal_auto, cfg.time_auto, cfg.backlight, cfg.uart_log);
    OUT("pick %s autocq %u tot %u bat %s speaker %u signal %s gps %s agc %s rx %s drift %s region %d\r\n",
        pick_names[cfg.cq_pick < PICK_TYPES ? cfg.cq_pick : 0], cfg.auto_cq, cfg.tot_min,
        cfg.bat_volts ? "volts" : "percent", (unsigned)!cfg.spk_off, cfg.sig_s ? "s" : "dbm",
        cfg.gps == GPS_TIME ? "time" : cfg.gps == GPS_TIME_GRID ? "locator" : "off",
        cfg.agc == AGC_CHIP ? "chip" : "slot", cfg.rx == RX_BK4829 ? "bk" : "si",
        cfg.drift == DRIFT_LINE ? "line" : cfg.drift == DRIFT_PIECE ? "piecewise" : cfg.drift == DRIFT_OFF ? "off" : "costas", settings_region() + 1);
    ok();
}

/* get: every setting as key=value, one per line (for the web page) */
static void cmd_get(const args_t *a)
{
    (void)a;
    OUT("fw=%s %s\r\ncall=%s\r\ngrid=%s\r\nband=%u\r\nfreq=%lu\r\npower=%u\r\ntxhz=%u\r\ncq=%u\r\n", FW_NAME,
        FW_VERSION, cfg.call, cfg.grid, cfg.band, (unsigned long)(cfg.qrg_hz / 1000u), cfg.power, cfg.tx_hz,
        cfg.cq_type);
    for (int i = 1; i < NCUSTOM; i++) {
        OUT("custom%d=%lu\r\n", i + 1, (unsigned long)(cfg.custom_hz[i - 1] / 1000u));
    }
    OUT("autoseq=%u\r\ncalauto=%u\r\ntimeauto=%u\r\nlight=%u\r\nuart=%u\r\npick=%u\r\nautocq=%u\r\ntot=%u\r\n",
        cfg.auto_seq, cfg.cal_auto, cfg.time_auto, cfg.backlight, cfg.uart_log, cfg.cq_pick, cfg.auto_cq, cfg.tot_min);
    OUT("bat=%u\r\nspeaker=%u\r\nsignal=%u\r\ngps=%u\r\ncqslot=%u\r\nagc=%u\r\nrx=%u\r\ndrift=%u\r\nregion=%d\r\nlog=%lu\r\n"
        "clock=%s\r\n",
        cfg.bat_volts, (unsigned)!cfg.spk_off, cfg.sig_s, cfg.gps, cfg.cq_slot, cfg.agc, cfg.rx, cfg.drift,
        settings_region() + 1, (unsigned long)qlog_count(), utc_date_known() ? "set" : utc_valid() ? "synced" : "unset");
    ok();
}

static void cmd_save(const args_t *a)
{
    (void)a;
    if (!settings_save()) {
        err("flash");
        return;
    }
    ok();
}

static void print_msg(uint32_t seq, const rx_msg_t *m)
{
    char hms[9];
    utc_hms((uint64_t)m->slot * RX_SLOT_MS, hms);
    OUT("M %lu %s %3d %+4.1f %4u %02x %s\r\n", (unsigned long)seq, hms, m->snr, (double)m->dt10 / 10.0, m->hz,
        m->flags, m->text);
}

/* msgs [n]: the last n messages (default 20) */
static void cmd_msgs(const args_t *a)
{
    uint32_t n = a->argc > 1 ? (uint32_t)atoi(a->argv[1]) : 20u;
    uint32_t c = rx_msg_count();
    uint32_t from = c > n ? c - n : 0u;
    rx_msg_t m;
    for (uint32_t s = from; s < c; s++) {
        if (rx_msg_get(s, &m)) {
            print_msg(s, &m);
        }
    }
    ok();
}

static void print_qso(void)
{
    qso_t q = qso_get();
    OUT("qso active %u tx %u cq %u step %u parity %u hz %u rep %u dx %s grid %s sent %d rcvd %d%s done %u\r\n",
        q.active, q.tx_enabled, q.cq, q.step, q.parity, q.hz, q.repeats, q.dx[0] ? q.dx : "-",
        q.dx_grid[0] ? q.dx_grid : "-", q.rpt_sent, q.rpt_rcvd, q.have_rcvd ? "" : "(none)", q.done);
    OUT("qso from_cq %u callers %u tot_hit %u tot_left %ld last %s\r\n", q.from_cq, q.callers, q.tot_hit,
        (long)qso_tot_left_s(), q.last_dx[0] ? q.last_dx : "-");
    for (int i = 1; i <= 6; i++) {
        char t[36];
        qso_text((uint8_t)i, t);
        OUT("tx%d %s\r\n", i, t);
    }
}

/* qso [cq | reply <seq> | tx on|off | pick <1-6> | clear | hz <hz>] */
static void cmd_qso(const args_t *a)
{
    const char *s = arg(a, 1);
    if (!strcmp(s, "cq")) {
        qso_call_cq();
    } else if (!strcmp(s, "reply")) {
        rx_msg_t m;
        if (!rx_msg_get((uint32_t)atoi(arg(a, 2)), &m) || !qso_reply(&m)) {
            err("no such message, or not one to answer");
            return;
        }
    } else if (!strcmp(s, "tx")) {
        qso_set_tx(!strcmp(arg(a, 2), "on"));
    } else if (!strcmp(s, "pick")) {
        qso_pick((uint8_t)atoi(arg(a, 2)));
    } else if (!strcmp(s, "clear")) {
        qso_clear();
    } else if (!strcmp(s, "hz")) {
        qso_set_hz((uint16_t)atoi(arg(a, 2)));
    } else if (*s) {
        err("qso [cq|reply <seq>|tx on|off|pick <1-6>|clear|hz <hz>]");
        return;
    }
    print_qso();
    ok();
}

/* UTC seconds -> "YYYYMMDD" and "HHMMSS" (civil from days, H. Hinnant). */
static void ymd_hms(uint32_t t, char d[16], char h[12])
{
    int32_t z = (int32_t)(t / 86400u) + 719468;
    int32_t era = z / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int32_t y = (int32_t)yoe + era * 400;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    uint32_t dd = doy - (153u * mp + 2u) / 5u + 1u;
    uint32_t mm = mp < 10u ? mp + 3u : mp - 9u;
    y += mm <= 2u;
    uint32_t s = t % 86400u;
    snprintf(d, 16, "%04lu%02lu%02lu", (unsigned long)((uint32_t)y % 10000u), (unsigned long)(mm % 100u), (unsigned long)(dd % 100u));
    snprintf(h, 12, "%02lu%02lu%02lu", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u),
             (unsigned long)(s % 60u));
}

#define ADIF(tag, val) OUT("<%s:%u>%s ", tag, (unsigned)strlen(val), val)

/* log | log adif | log del <no.> | log clear yes */
static void cmd_log(const args_t *a)
{
    const char *s = arg(a, 1);
    if (!strcmp(s, "clear")) {
        if (strcmp(arg(a, 2), "yes") != 0) {
            err("log clear yes  (erases the whole QSO log)");
            return;
        }
        if (!qlog_clear()) {
            err("flash");
            return;
        }
        ok();
        return;
    }
    if (!strcmp(s, "del")) {
        uint32_t seq = (uint32_t)strtoul(arg(a, 2), NULL, 10);
        if (!seq) {
            err("log del <number>  (the QSO's number, as in `log`)");
            return;
        }
        if (!qlog_delete(seq)) {
            err("no such QSO, or flash");
            return;
        }
        ok();
        return;
    }
    bool adif = !strcmp(s, "adif");
    uint32_t n = qlog_count();
    if (adif) {
        OUT("ADIF export from %s %s\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:%u>%s <PROGRAMVERSION:%u>%s <EOH>\r\n", FW_NAME,
            FW_VERSION, (unsigned)strlen(FW_NAME), FW_NAME, (unsigned)strlen(FW_VERSION), FW_VERSION);
    } else {
        OUT("log %lu QSOs, last no. %lu\r\n", (unsigned long)n, (unsigned long)qlog_last_seq());
    }
    qlog_rec_t r;
    for (uint32_t i = 0; i < n && qlog_get(i, &r); i++) {
        char d[16] = "unknown", h[12] = "", d2[16], h2[12] = "", rs[8], rr[8] = "", fq[24], mg[5], no[12];
        bool tk = (r.flags & QLOG_F_TIME) != 0;
        if (tk) {
            ymd_hms(r.t_on, d, h);
            ymd_hms(r.t_off, d2, h2);
        }
        snprintf(rs, sizeof rs, "%+03d", r.rst_sent);
        if (r.flags & QLOG_F_RCVD) {
            snprintf(rr, sizeof rr, "%+03d", r.rst_rcvd);
        }
        uint32_t f = r.dial + r.tx_hz;
        snprintf(fq, sizeof fq, "%lu.%06lu", (unsigned long)(f / 1000000u), (unsigned long)(f % 1000000u));
        snprintf(mg, sizeof mg, "%.4s", r.my_grid);
        snprintf(no, sizeof no, "%lu", (unsigned long)r.seq);
        if (!adif) {
            OUT("Q %lu %s %s %-10s %-4s %s %s %s\r\n", (unsigned long)r.seq, d, tk ? h : "------", r.call,
                r.grid[0] ? r.grid : "-", rs, rr[0] ? rr : "--", fq);
            continue;
        }
        ADIF("CALL", r.call);
        if (r.grid[0]) {
            ADIF("GRIDSQUARE", r.grid);
        }
        const char *sub;
        ADIF("MODE", qlog_adif_mode(r.mode, &sub));
        if (sub) {
            ADIF("SUBMODE", sub);
        }
        if (bandplan_name(r.dial)) {
            ADIF("BAND", bandplan_name(r.dial));
        }
        ADIF("FREQ", fq);
        if (tk) {
            ADIF("QSO_DATE", d);
            ADIF("TIME_ON", h);
            ADIF("QSO_DATE_OFF", d2);
            ADIF("TIME_OFF", h2);
        }
        ADIF("RST_SENT", rs);
        if (rr[0]) {
            ADIF("RST_RCVD", rr);
        }
        ADIF("STATION_CALLSIGN", r.my_call);
        if (mg[0]) {
            ADIF("MY_GRIDSQUARE", mg);
        }
        char cm[64];
        snprintf(cm, sizeof cm, "%s no. %s%s", FW_NAME, no, tk ? "" : ", time unknown");
        ADIF("COMMENT", cm);
        OUT("<EOR>\r\n");
    }
    if (adif) {
        OUT("ADIF end\r\n");
    }
    ok();
}

static void cmd_halt(const args_t *a)
{
    (void)a;
    qso_halt();
    ok();
}

static void cmd_stat(const args_t *a)
{
    (void)a;
    rx_stat_t s = rx_stats();
    radio_status_t rs = radio_status();
    OUT("rx slots %lu last %ld dec %u cand %u ms %u late %lu lost %lu err %lu dt_med %d\r\n", (unsigned long)s.slots,
        (long)s.last_slot, s.last_dec, s.last_cands, s.last_ms, (unsigned long)s.late, (unsigned long)s.lost,
        (unsigned long)s.stream_err, s.dt_med_ms);
    OUT("adc rms %u clip %u peak_db %d\r\n", s.adc_rms, s.adc_clip, s.peak_db);
    OUT("rssi %u dBuV (%d dBm) snr %u dB\r\n", rs.rssi, (int)rs.rssi - 107, rs.rx_snr);
    OUT("tx slot %ld ms %lu rc %d start %ld text %s\r\n", (long)rs.tx_slot, (unsigned long)rs.tx_ms, rs.tx_rc,
        (long)rs.tx_start_ms, rs.tx_text);
    OUT("heap free %u min %u\r\n", (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize());
    static const char *const tn[] = {"dec", "audio", "radio", "ui", "keys", "con", "guard"};
    for (size_t i = 0; i < sizeof tn / sizeof tn[0]; i++) {
        TaskHandle_t h = xTaskGetHandle(tn[i]);
        if (h) {
            OUT("stack %s free %lu\r\n", tn[i], (unsigned long)uxTaskGetStackHighWaterMark(h) * 4u);
        }
    }
    ok();
}

/* busy [parity]: the busy map (0-7 per 25 Hz channel) and the free frequency */
static void cmd_busy(const args_t *a)
{
    int p = atoi(arg(a, 1)) & 1;
    uint8_t b[RX_WF_CH];
    rx_busy(p, b);
    char line[RX_WF_CH + 1];
    for (uint32_t i = 0; i < RX_WF_CH; i++) {
        line[i] = (char)('0' + b[i]);
    }
    line[RX_WF_CH] = 0;
    OUT("busy %d %s free %u\r\n", p, line, rx_free_hz(p));
    ok();
}

static void dump_put(const uint8_t *b, uint32_t n) { console_write(b, n); }

/* wf: the last decoded slot's waterfall as "DUMP <n>", n raw bytes, then "SLOT <slot>" */
static void cmd_wf(const args_t *a)
{
    (void)a;
    uint32_t blocks, row;
    rx_dump_dims(&blocks, &row);
    /* bytes first (as before), then the shape: blocks of `row` bytes (TSUB rows of the bins, 0.5 dB units) */
    OUT("DUMP %lu %lux%lu\r\n", (unsigned long)(blocks * row), (unsigned long)blocks, (unsigned long)row);
    int32_t s = rx_dump_last(dump_put);
    OUT("\r\nSLOT %ld\r\n", (long)s);
    ok();
}

/* wf6: the last decoded slot as stored, 6-bit, while the waterfall runs: "DUMP6 <blocks> <bytes> <values> <levels>",
 * then <blocks> floors (0.5 dB from -120 dB) and <blocks> x <bytes> (TSUB rows of the even 3.125 Hz bins, then the
 * odd ones; 4 values of 6 bits in 3 bytes, little-endian; value q = floor + level q), then "SLOT <slot> BAD <first
 * block perhaps overwritten before it was sent; <blocks> if none>". */
static void cmd_wf6(const args_t *a)
{
    (void)a;
    uint32_t blocks, bytes, values;
    rx_dump6_dims(&blocks, &bytes, &values);
    OUT("DUMP6 %lu %lu %lu", (unsigned long)blocks, (unsigned long)bytes, (unsigned long)values);
    for (int q = 0; q < FTXDEC_NLEV; q++) {
        OUT("%c%u", q ? ',' : ' ', ftxdec_level[q]);
    }
    OUT("\r\n");
    int32_t s;
    uint32_t bad = rx_dump6(dump_put, &s);
    OUT("\r\nSLOT %ld BAD %lu\r\n", (long)s, (unsigned long)bad);
    ok();
}

/* agc [<index> [<volume>] | run]: (test) the receiver gain. <index> holds the Si4732 at that AGC index (0 the most
 * gain) and <volume> (0-63, else the control's), the per-slot control paused; run: the control on again. Runs on
 * the radio task, like every Si4732 call. */
typedef struct {
    int force; /* -2 keep, -1 run, 0..: index */
    int vol;
    bool ok;
    agc_info_t i;
    si_rsq_t q;
} agc_req_t;

static void agc_call(void *arg)
{
    agc_req_t *r = arg;
    if (r->force >= -1) {
        agc_force(r->force, r->vol);
    }
    r->ok = agc_info(&r->i) && si_rsq(&r->q) == SI_OK;
}

/* siprop <prop hex> <value hex>: (test) set a Si4732 property (on the radio task, like every Si4732 call) */
typedef struct {
    uint16_t prop, val;
    si_err_t e;
} siprop_req_t;

static void siprop_call(void *arg)
{
    siprop_req_t *r = arg;
    r->e = si_set_prop(r->prop, r->val);
}

static void cmd_siprop(const args_t *a)
{
    static siprop_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    if (a->argc < 3) {
        err("siprop <prop hex> <value hex>");
        return;
    }
    r.prop = (uint16_t)strtoul(arg(a, 1), NULL, 16);
    r.val = (uint16_t)strtoul(arg(a, 2), NULL, 16);
    if (!radio_call(siprop_call, &r, 2000) || r.e != SI_OK) {
        err("si4732");
        return;
    }
    OUT("prop %04X = %04X\r\n", r.prop, r.val);
    ok();
}

typedef struct {
    uint32_t hz;
    int32_t rit, khz, bfo;
    bool full;
    int e;
} siv_req_t;

static void siv_call(void *arg)
{
    siv_req_t *r = arg;
    r->e = radio_si_vfo(r->hz, r->rit, &r->full, &r->khz, &r->bfo);
}

/* siv <Hz> [rit Hz]: (test) smooth SSB tuning of the Si4732 */
static void cmd_siv(const args_t *a)
{
    static siv_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    if (a->argc < 2) {
        err("siv <Hz> [rit Hz]");
        return;
    }
    r.hz = (uint32_t)strtoul(arg(a, 1), NULL, 10);
    r.rit = a->argc > 2 ? (int32_t)atol(arg(a, 2)) : 0;
    if (!radio_call(siv_call, &r, 2000) || r.e != SI_OK) {
        err("si4732");
        return;
    }
    OUT("siv %lu khz %ld bfo %ld %s\r\n", (unsigned long)r.hz, (long)r.khz, (long)r.bfo, r.full ? "tune" : "bfo");
    ok();
}

typedef struct {
    int32_t khz, hi, err;
    bool measure;
    int r;
} sigrid_req_t;

static void sigrid_call(void *arg)
{
    sigrid_req_t *q = arg;
    q->r = q->measure ? radio_si_grid_learn(q->khz, q->hi) : radio_si_grid(q->khz, &q->err);
}

/* sigrid [clear | <lo kHz> <hi kHz>]: (test) the Si4732's error at each grid point: list / forget / measure */
static void cmd_sigrid(const args_t *a)
{
    static sigrid_req_t q; /* static: a late call (after a timeout) must not write a dead stack frame */
    if (!strcmp(arg(a, 1), "clear")) {
        q = (sigrid_req_t){.khz = -1};
        radio_call(sigrid_call, &q, 2000);
        ok();
        return;
    }
    if (a->argc > 2) {
        q = (sigrid_req_t){.khz = atol(arg(a, 1)), .hi = atol(arg(a, 2)), .measure = true};
        int32_t n = (q.hi - q.khz) / SIVFO_GRID_KHZ + 2;
        if (!radio_call(sigrid_call, &q, (uint32_t)(n > 0 ? n : 1) * 9000u) || q.r < 0) {
            err("radio busy, relay, or no answer");
            return;
        }
        OUT("grid %d measured\r\n", q.r);
        ok();
        return;
    }
    for (int32_t k = 18000 / SIVFO_GRID_KHZ * SIVFO_GRID_KHZ; k <= 30000; k += SIVFO_GRID_KHZ) {
        q = (sigrid_req_t){.khz = k};
        if (!radio_call(sigrid_call, &q, 2000)) {
            err("radio busy, or no answer");
            return;
        }
        if (q.r == 0 && q.err != SIVFO_UNKNOWN) {
            OUT("grid %ld %+ld Hz\r\n", (long)k, (long)q.err);
        }
    }
    ok();
}

static void cmd_agc(const args_t *a)
{
    static agc_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    r = (agc_req_t){.force = -2, .vol = -1};
    const char *s = arg(a, 1);
    if (!strcmp(s, "run")) {
        r.force = -1;
    } else if (*s >= '0' && *s <= '9') {
        r.force = atoi(s);
        r.vol = *arg(a, 2) ? atoi(arg(a, 2)) : -1;
    } else if (*s) {
        err("agc [<index 0-36> [<volume 0-63>] | run]");
        return;
    }
    if (!radio_call(agc_call, &r, 2000) || !r.ok) {
        err("radio busy, or no answer");
        return;
    }
    rx_stat_t st = rx_stats();
    OUT("agc mode %s, chip %s index %u, volume %u%s, avc %s\r\n", cfg.agc == AGC_CHIP ? "chip" : "slot",
        r.i.manual ? "held" : "own", r.i.idx, r.i.vol, r.i.forced ? " (fixed by agc)" : "", r.i.avc ? "on" : "off");
    OUT("last slot noise %u dB clip %u step %d; adc rms %u, blanked %u; rssi %u dBuV snr %u dB\r\n", r.i.noise_db,
        r.i.last_clip, r.i.last_step, st.adc_rms, st.adc_blank, r.q.rssi, r.q.snr);
    ok();
}

extern float rx_meas_std;
extern volatile bool ui_hold;

/* tone <lo> <hi> <rows>: the strongest tone (mean, spread of the 80 ms rows); ui hold|run */
static void cmd_tone(const args_t *a)
{
    uint32_t f = rx_measure_tone((uint32_t)atoi(arg(a, 1)), (uint32_t)atoi(arg(a, 2)), (uint32_t)atoi(arg(a, 3)));
    extern float rx_meas_pk_db;
    OUT("tone %lu mHz std %.2f Hz pk %.1f dB\r\n", (unsigned long)f, (double)rx_meas_std, (double)rx_meas_pk_db);
    ok();
}

/* (test) budget [ms]: the decoder's time per slot */
static void cmd_budget(const args_t *a)
{
    if (a->argc > 1) {
        int ms = atoi(arg(a, 1));
        rx_budget_ms = (uint32_t)(ms < 600 ? 600 : ms > 10000 ? 10000 : ms);
    }
    OUT("budget %lu ms\r\n", (unsigned long)rx_budget_ms);
    ok();
}

/* (test) pilot on [ref Hz] | off: the BK4829 pilot that holds the Si4732's BFO on frequency */
static void cmd_pilot(const args_t *a)
{
    if (!strcmp(arg(a, 1), "on")) {
        radio_pilot(true, (uint16_t)atoi(arg(a, 2)));
    } else if (!strcmp(arg(a, 1), "off")) {
        radio_pilot(false, 0);
    } else {
        err("on [ref Hz] | off");
        return;
    }
    ok();
}

/* (test) bkrx off | <chip> <hz> [fm|ssb|raw|r13|r15|dsb] [gain12 hex]: receive on a BK4829 */
static void cmd_bkrx(const args_t *a)
{
    const char *e;
    if (!strcmp(arg(a, 1), "off")) {
        e = radio_bkrx(-1, 0, 0, 0);
    } else if (a->argc >= 3) {
        int prof = a->argc > 3 ? choice(arg(a, 3), BKRX_PROFILES, "fm|ssb|raw|r13|r15|dsb") : BKRX_SSB;
        uint16_t g = a->argc > 4 ? (uint16_t)strtoul(arg(a, 4), NULL, 16) : 0x2B8u;
        if (prof < 0) {
            err("profile");
            return;
        }
        e = radio_bkrx(atoi(arg(a, 1)), (uint32_t)strtoul(arg(a, 2), NULL, 10), prof, (uint16_t)(g & 0xFFFu));
    } else {
        OUT("bkrx chip %d\r\n", bkrx_chip());
        ok();
        return;
    }
    if (e) {
        err(e);
    } else {
        ok();
    }
}

/* (test) bkreg <chip> <reg hex> [value hex]: read / write a BK4829 register (the TX interlock still applies) */
static void cmd_bkreg(const args_t *a)
{
    int n = atoi(arg(a, 1));
    uint8_t r = (uint8_t)strtoul(arg(a, 2), NULL, 16);
    if (a->argc > 3 && !bk_write(n, r, (uint16_t)strtoul(arg(a, 3), NULL, 16))) {
        err("refused");
        return;
    }
    OUT("bk%d %02X = %04X\r\n", n, r, bk_read(n, r));
    ok();
}

/* (test) bkst <chip>: RSSI, noise, glitch */
static void cmd_bkst(const args_t *a)
{
    int n = atoi(arg(a, 1));
    bk_status_t st = bk_status(n);
    OUT("bk%d rssi %d.%d dBm noise %u glitch %u freq %lu\r\n", n, st.rssi_half_dbm / 2, (st.rssi_half_dbm & 1) * 5,
        st.noise, st.glitch, (unsigned long)bk_freq(n));
    ok();
}

static void cmd_ui(const args_t *a)
{
    ui_hold = !strcmp(arg(a, 1), "hold");
    ok();
}

static void cmd_reboot(const args_t *a)
{
    (void)a;
    txleak_stop();
    console_puts("OK\r\n");
    vTaskDelay(pdMS_TO_TICKS(50));
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}

typedef struct {
    const char *name;
    void (*fn)(const args_t *);
    const char *help;
} cmd_t;

static const cmd_t cmds[] = {
    {"help", cmd_help, "this list"},
    {"info", cmd_info, "firmware, clock, band, radio state"},
    {"cw", cmd_cw, "send <text> | wpm <n> | weight <n>  (test) CW keyer on the HF receiver's frequency (mode cw)"},
    {"mode", cmd_mode, "[ft8|ft4|wspr]  the digital mode that runs"},
    {"hfrx", cmd_hfrx, "[on|off] | <Hz> [am|usb|lsb|cw] [step Hz]  HF receiver: run it (FT8 stops), tune it, show it"},
    {"temp", cmd_temp, "MCU temperature: mV, about C, change since the first reading"},
    {"time", cmd_time, "[unix ms]  show / set the clock (UTC, ms since 1970)"},
    {"get", cmd_get, "all settings as key=value"},
    {"set", cmd_set, "[name value]  call grid power txhz cq autoseq calauto timeauto light uart freq custom1-4 pick autocq tot gps cqslot agc rx drift region"},
    {"save", cmd_save, "store the settings (the menu saves on exit)"},
    {"band", cmd_band, "[160m..10m|custom1-4|0-13] | custom [1-4] <kHz>  change band (TX 17-10 m)"},
    {"cal", cmd_cal, "[now | mode <drive>]  frequency calibration, per band"},
    {"msgs", cmd_msgs, "[n]  the last n received / sent messages"},
    {"qso", cmd_qso, "[cq | reply <msg no.> | tx on|off | pick <1-6> | clear | hz <Hz>]  QSO control"},
    {"dectune", cmd_dectune, "[min osd sub ap [nsync early [skip [side]]]]  (test) decoder knobs: min sync score, OSD, subtraction, a-priori, Costas hard-sync gate, LDPC early stop, skip repeats, half-tone retry weight"},
    {"usd", cmd_usd, "(test) MCU option bytes and flash protection status (read only)"},
    {"sfread", cmd_sfread, "<addr> <len>  read the SPI flash (factory data backup; read only)"},
    {"tune", cmd_tune, "[on|off]  steady carrier for an antenna tuner (30 s at most, any key stops)"},
    {"siprop", cmd_siprop, "<prop> <value>  (test) set a Si4732 property (hex)"},
    {"siv", cmd_siv, "<Hz> [rit Hz]  (test) smooth SSB tuning of the Si4732: BFO only, the kHz moves (28 kHz grid) at +-16 kHz"},
    {"sigrid", cmd_sigrid, "[clear | <lo kHz> <hi kHz>]  (test) Si4732 error per grid point (28 kHz): list, forget, measure with a calibration key (17-10 m)"},
    {"agc", cmd_agc, "[<index> [<volume>] | run]  receiver gain: state; (test) hold it, or the control on again"},
    {"halt", cmd_halt, "TX off now"},
    {"log", cmd_log, "[adif | del <no.> | clear yes]  QSO log; adif: for download"},
    {"key", cmd_key, "<name> [long | knob steps]  press a key (ok back up down left right 0-9 * # abc vm ptt knob)"},
    {"stat", cmd_stat, "receiver, TX, memory, task stacks"},
    {"busy", cmd_busy, "[parity]  (test) busy audio channels"},
    {"wf6", cmd_wf6, "(test) the last slot's waterfall as stored (6-bit), without stopping it: DUMP6 ..., floors, data, SLOT"},
    {"wf", cmd_wf, "(test) binary dump of the last slot's waterfall: DUMP <bytes> <blocks>x<row>, data, SLOT"},
    {"tone", cmd_tone, "<lo Hz> <hi Hz> <rows>  (test) strongest tone, mean and spread"},
    {"budget", cmd_budget, "[ms]  (test) the decoder's time per slot (1300)"},
    {"pilot", cmd_pilot, "on [ref Hz] | off  (test) BK4829 pilot at dial+2750 Hz holds the Si4732 on frequency"},
    {"bkrx", cmd_bkrx, "off | <chip> <hz> [fm|ssb|raw|r13|r15|dsb] [gain hex]  (test) receive on a BK4829"},
    {"bkreg", cmd_bkreg, "<chip> <reg> [val]  (test) BK4829 register (hex)"},
    {"bkst", cmd_bkst, "<chip>  (test) BK4829 RSSI / noise"},
    {"ram", cmd_ram, "[96 yes]  RAM size (PocketFox needs 224 KB; 96: a test at the next start, then back)"},
    {"wfosr", cmd_wfosr, "[1|2]  (test) decoder steps 6.25 / 3.125 Hz (2, the default: search 6.25, decode 3.125)"},
    {"ui", cmd_ui, "hold|run  (test) stop / resume drawing"},
    {"reboot", cmd_reboot, "restart; opens the bootloader window (flashing)"},
};

static void cmd_help(const args_t *a)
{
    (void)a;
    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        OUT("%-7s %s\r\n", cmds[i].name, cmds[i].help);
    }
    ok();
}

static void run_line(char *line)
{
    args_t a = {0};
    char *p = line;
    while (*p && a.argc < ARGS_MAX) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            break;
        }
        a.argv[a.argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = 0;
        }
    }
    if (a.argc == 0) {
        return;
    }
    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        if (!strcmp(a.argv[0], cmds[i].name)) {
            cmds[i].fn(&a);
            return;
        }
    }
    err("unknown command (help)");
}

static void console_task(void *p)
{
    (void)p;
    OUT("\r\n# %s %s ready\r\n", FW_NAME, FW_VERSION);
    char line[LINE_MAX];
    size_t len = 0;
    bool overflow = false;
    for (;;) {
        int c = console_getc(UINT32_MAX);
        if (c < 0) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (overflow) {
                err("line too long");
            } else if (len) {
                line[len] = 0;
                run_line(line);
            }
            len = 0;
            overflow = false;
            continue;
        }
        if (c < ' ' || c > 126) {
            continue;
        }
        if (len < LINE_MAX - 1) {
            line[len++] = (char)c;
        } else {
            overflow = true;
        }
    }
}

void cmd_start(void) { xTaskCreate(console_task, "con", 640, NULL, PRIO_CONSOLE, NULL); }
