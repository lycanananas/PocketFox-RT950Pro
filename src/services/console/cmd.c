/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Debug console on the programming cable (115200 8N1): one command per line, replies end with "OK" or "ERR ...".
 * Decodes (D lines) and slot summaries (S lines) are printed as they come when cfg.uart_log is on.This file:
 * the line reader, the command groups (cmd.h) and the system commands (apps, settings, log, keys, memory). */
#include "cmd.h"
#include "spiflash.h"
#include "battery.h"
#include "app.h"
#include "gps.h"
#include "board.h"
#include "console.h"
#include "dsp.h"
#include "keys.h"
#include "lcd.h"
#include "iflash.h"
#include "qlog.h"
#include "qso.h"
#include "setdesc.h"
#include "freq.h"
#include "cwtx.h"
#include "cwkey.h"
#include "radio.h"
#include "bk4829.h"
#include "bkrx.h"
#include "eopb0.h"
#include "mem.h"
#include "memsetup.h"
#include "rfpath.h"
#include "rx.h"
#include "si4732.h"
#include "sivfo.h"
#include "agc.h"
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
#include <stddef.h>
#include <string.h>
#include <strings.h>

#define LINE_MAX 128

void cmd_ok(void) { console_puts("OK\r\n"); }
void cmd_err(const char *why) { OUT("ERR %s\r\n", why); }
const char *cmd_arg(const args_t *a, int i) { return i < a->argc ? a->argv[i] : ""; }

int cmd_choice(const char *v, int n, const char *names)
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

bool cmd_parse_u64(const char *s, uint64_t *v)
{
    char *e;
    if (!*s) {
        return false;
    }
    *v = strtoull(s, &e, 0);
    return *e == 0;
}

static void cmd_help(const args_t *a);


static const char *state_name(radio_state_t s)
{
    static const char *const n[] = {"init", "rx", "tx", "cal", "error"};
    return (unsigned)s < 5u ? n[s] : "?";
}

/* temp: the MCU's temperature sensor; the change since the first reading is what counts (src/drivers/capture.h) */
static void cmd_temp(const args_t *a)
{
    (void)a;
    static int first_mv = -1;
    static uint32_t first_s;
    int mv = capture_temp_mv();
    if (mv < 0) {
        cmd_err("temperature sensor not ready");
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
    cmd_ok();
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

/* app [ft8|ft4|wspr|cw|hf|log|settings|about|home]: open an app as Home + OK would (a mode app runs, the old one
 * stops; no question); app: the one running and the screen */
static const struct {
    const char *name;
    int id;
} app_names[] = {{"ft8", APP_FT8}, {"ft4", APP_FT4}, {"wspr", APP_WSPR},         {"cw", APP_CW},       {"fm", APP_FM},
                 {"hf", APP_HFRX}, {"log", APP_LOG}, {"settings", APP_SETTINGS}, {"about", APP_ABOUT}, {"home", UI_APP_HOME}};
#define NAPPS (sizeof app_names / sizeof app_names[0])

static void cmd_app(const args_t *a)
{
    if (a->argc > 1) {
        size_t i = 0;
        while (i < NAPPS && strcasecmp(a->argv[1], app_names[i].name)) {
            i++;
        }
        if (i == NAPPS) {
            cmd_err("app ft8|ft4|wspr|cw|fm|hf|log|settings|about|home");
            return;
        }
        int id = app_names[i].id;
        if (!ui_open_app(id)) {
            cmd_err(id >= 0 && !app_info[id].ready ? "app: not in this version" : "app: the UI did not answer");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(100)); /* the receiver takes the mode at its next chunk (40 ms) */
        int now = apps_running();
        if (now == APP_FT8 || now == APP_FT4 || now == APP_WSPR) {
            /* the radio takes the app's band when it is free (after a calibration key): `info band` right after
             * the reply is the app's */
            int m = now == APP_FT4 ? BAND_FT4 : now == APP_WSPR ? BAND_WSPR : BAND_FT8;
            for (int w = 0; w < 200 && cfg.band != cfg.mode_band[m]; w++) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
    }
    char app[16];
    word_of(app, sizeof app, ui_app_name());
    OUT("app %s screen %s", app, ui_screen_name());
    if (apps_running() == APP_FT8 || apps_running() == APP_FT4) {
        OUT(" slot %lu ms", (unsigned long)rx_slot_ms());
    }
    OUT("\r\n");
    cmd_ok();
}

static uint32_t con_lines; /* lines the console took (info): a lost line shows here */

#ifndef FW_COMMIT /* a version.h without the build's details (host builds) */
#define FW_COMMIT "-"
#define FW_DIRTY  0
#define FW_BRANCH "-"
#define FW_DATE   "-"
#endif

/* ver: what this build is and what its console offers, key=value (for scripts, agents and the Workbench) */
static void cmd_ver(const args_t *a)
{
    (void)a;
    OUT("name=%s\r\nversion=%s\r\nbase=%s\r\ncommit=%s\r\ndirty=%d\r\nbranch=%s\r\ndate=%s\r\n", FW_NAME,
        FW_VERSION, FW_VERSION_BASE, FW_COMMIT, FW_DIRTY, FW_BRANCH, FW_DATE);
    OUT("settings=v%d\r\nram=%s\r\n", settings_layout(), mem_big() ? "224k" : "96k");
    /* what the console takes beyond the oldest releases: a client checks a word here, not a version number */
    OUT("caps=get set ver bandname log-add log-edit fm-mem-band custom1-clear light-pct sidetone-0-5 "
        "keyer-ultimatic-bug cwswap start-app fm-vfo-menu\r\n");
    OUT("apps=");
    for (int i = 0; i < APP_COUNT; i++) {
        if (app_info[i].mode) {
            OUT("%s%s%s", i ? " " : "", app_info[i].label, app_info[i].ready ? "" : "(off)");
        }
    }
    OUT("\r\n");
    cmd_ok();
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
    OUT("gps %s%s sats %u locator %s clock set %lu times, last %+ld ms (clock from %s) rx_err %lu\r\n",
        gs.on ? (gs.fix ? "fix" : gs.heard ? "searching" : "no data") : "off", "", gs.sats, gs.grid[0] ? gs.grid : "-",
        (unsigned long)gs.sets, (long)gs.last_ms, utc_source_name(), (unsigned long)gs.overruns);
    OUT("radio %s last_err %s si_corr %ld\r\n", state_name(rs.state), rs.err ? rs.err : "-", (long)si_corr_ppb());
    char app[16], ask[16];
    word_of(app, sizeof app, ui_app_name());
    word_of(ask, sizeof ask, ui_ask_name());
    OUT("ui screen %s app %s ask %s region %d menu %s\r\n", ui_screen_name(), app, ask, settings_region() + 1,
        ui_menu_name());
    OUT("console lines %lu rx_err %lu\r\n", (unsigned long)con_lines, (unsigned long)console_rx_errors());
    cmd_ok();
}

/* time <unix ms>: set UTC; time: show */
static void cmd_time(const args_t *a)
{
    uint64_t ms;
    if (a->argc > 1) {
        if (!cmd_parse_u64(a->argv[1], &ms) || ms < 1600000000000ull) {
            cmd_err("time <unix ms>");
            return;
        }
        utc_set(ms);
    }
    char hms[9];
    utc_hms(utc_ms(), hms);
    uint64_t u = utc_ms();
    OUT("utc %s %lu.%03lu\r\n", hms, (unsigned long)(u / 1000u), (unsigned long)(u % 1000u));
    cmd_ok();
}

/* key <name> [long|release|<knob steps>] */
static void cmd_key(const args_t *a)
{
    key_id_t k;
    if (!key_parse(cmd_arg(a, 1), &k)) {
        cmd_err("key <0-9|star|hash|menu|ok|back|up|down|left|right|abc|vm|ptt|knob> [long|<steps>]");
        return;
    }
    if (k == K_KNOB) {
        int n = atoi(cmd_arg(a, 2));
        if (n == 0) {
            n = 1;
        }
        for (int i = 0; i < abs(n); i++) {
            keys_inject((key_ev_t){K_KNOB, KE_TURN, (int8_t)(n > 0 ? 1 : -1)});
        }
    } else {
        keys_inject((key_ev_t){(uint8_t)k, KE_PRESS, 0});
        if (!strcmp(cmd_arg(a, 2), "long")) {
            keys_inject((key_ev_t){(uint8_t)k, KE_LONG, 0});
        }
        keys_inject((key_ev_t){(uint8_t)k, KE_RELEASE, 0});
    }
    cmd_ok();
}

/* kscan [seconds] [settle us]: the key matrix read raw (keys_matrix); with seconds, a line at every change. */
static void cmd_kscan(const args_t *a)
{
    int secs = atoi(cmd_arg(a, 1));
    int us = cmd_arg(a, 2)[0] ? atoi(cmd_arg(a, 2)) : 10;
    if (secs < 0 || secs > 120 || us < 1 || us > 200) {
        cmd_err("kscan [seconds 0-120] [settle us 1-200]");
        return;
    }
    keys_matrix_t m, last;
    memset(&last, 0xFF, sizeof last);
    TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS((uint32_t)secs * 1000u);
    do {
        memset(&m, 0, sizeof m);
        keys_matrix(&m, (uint32_t)us);
        if (memcmp(&m, &last, sizeof m)) {
            OUT("kscan %lu g %X r %X %X %X %X all %X rec %u %u %u %u %s", (unsigned long)xTaskGetTickCount(),
                m.ground, m.row[0], m.row[1], m.row[2], m.row[3], m.all, m.recover_us[0], m.recover_us[1],
                m.recover_us[2], m.recover_us[3], m.ok ? "keys" : "rejected");
            for (int k = 0; k < K_COUNT; k++) {
                if (m.keys & (1u << k)) {
                    OUT(" %s", key_name((key_id_t)k));
                }
            }
            OUT("\r\n");
            last = m;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    } while ((int32_t)(end - xTaskGetTickCount()) > 0);
    cmd_ok();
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
    cmd_ok();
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
        cmd_ok();
        return;
    }
    if (strcmp(cmd_arg(a, 1), "96") != 0 || strcmp(cmd_arg(a, 2), "yes") != 0) {
        cmd_err("ram 96 yes");
        return;
    }
    txleak_stop();
    flash_write_begin();
    bool done = memsetup_request(false);
    flash_write_end();
    if (!done) {
        cmd_err("flash write failed");
        return;
    }
    OUT("96 KB at the next start; restarting\r\n");
    cmd_ok();
    vTaskDelay(pdMS_TO_TICKS(100));
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}

/* sfread <addr> <len>: read the radio's SPI flash (read only: the driver has no write command), for a backup of the
 * factory data. Lines "F <addr hex> <base64 of up to 48 bytes>", then "crc32 <hex> len <n>". */
static void cmd_sfread(const args_t *a)
{
    uint32_t addr = (uint32_t)strtoul(cmd_arg(a, 1), NULL, 0);
    uint32_t len = (uint32_t)strtoul(cmd_arg(a, 2), NULL, 0);
    uint32_t size = sf_size(sf_jedec());
    if (!size || !len || addr >= size || len > size - addr) {
        cmd_err("sfread <addr> <len> (inside the SPI flash)");
        return;
    }
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t crc = 0;
    uint8_t buf[48];
    char line[16 + 64 + 4];
    for (uint32_t off = 0; off < len; off += sizeof buf) {
        uint32_t n = len - off < sizeof buf ? len - off : sizeof buf;
        sf_read(addr + off, buf, n);
        crc = dsp_crc32(crc, buf, n);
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
    OUT("crc32 %08lx len %lu\r\n", (unsigned long)crc, (unsigned long)len);
    cmd_ok();
}

/* set <name> <value>; set: show all */
static void cmd_set(const args_t *a)
{
    const char *k = cmd_arg(a, 1), *v = cmd_arg(a, 2);
    if (a->argc >= 3) {
        const setdesc_t *d = setdesc_find(k);
        if (d) {
            /* a choice (setdesc.c): its names, or a stored value */
            if (!setdesc_parse(d, v)) {
                char u[96];
                setdesc_usage(d, u, sizeof u);
                cmd_err(u);
                return;
            }
            if (d->off == offsetof(settings_t, cq_slot) && cfg.cq_slot) {
                qso_set_parity(cfg.cq_slot - 1); /* a CQ being called moves now */
            } else if (d->off == offsetof(settings_t, backlight)) {
                lcd_backlight(light_pct()); /* as the menu: at once */
            }
        } else if (!strcmp(k, "call")) {
            /* as the menu takes it: up to CALL_MAX letters, digits and /, upper case; "-": none */
            char c[sizeof cfg.call] = "";
            bool ok = strlen(v) <= CALL_MAX;
            for (size_t i = 0; ok && v[i] && strcmp(v, "-"); i++) {
                c[i] = (char)toupper((unsigned char)v[i]);
                c[i + 1] = 0;
                ok = isalnum((unsigned char)c[i]) || c[i] == '/';
            }
            if (!ok) {
                cmd_err("call: up to 10 letters, digits and / (- for none)");
                return;
            }
            strcpy(cfg.call, c);
        } else if (!strcmp(k, "grid")) {
            char g[sizeof cfg.grid] = "";
            if (strcmp(v, "-") && (strlen(v) >= sizeof g || (strcpy(g, v), !locator_norm(g)))) {
                cmd_err("grid: a locator of 4 or 6 characters, like JO90 or JO90AB (- for none)");
                return;
            }
            strcpy(cfg.grid, g);
        } else if (!strcmp(k, "txhz")) {
            int hz = atoi(v);
            if (hz != 0 && (hz < 200 || hz > 2400)) {
                cmd_err("txhz 0 (auto) or 200-2400");
                return;
            }
            cfg.tx_hz = (uint16_t)hz;
            if (hz) {
                qso_set_hz((uint16_t)hz);
            }
        } else if (!strcmp(k, "freq") || !strncmp(k, "custom", 6)) {
            /* freq = custom1 (kept from before Custom 2-4) */
            int i = k[0] == 'f' ? 0 : atoi(k + 6) - 1;
            uint32_t khz = (uint32_t)strtoul(v, NULL, 10);
            if (i < 0 || i >= NCUSTOM || (khz && (khz < QRG_MIN_HZ / 1000u || khz > QRG_MAX_HZ / 1000u)) ||
                !radio_set_custom(i, khz * 1000u, false)) {
                cmd_err("custom1-4 1800-30000 (kHz; TX 18000 up); 0: not set (not the one in use); freq = custom1");
                return;
            }
        } else if (!strcmp(k, "cwpitch")) {
            int hz = atoi(v);
            if (hz < CW_PITCH_MIN || hz > CW_PITCH_MAX || hz % 10) {
                cmd_err("cwpitch 400-800 (Hz, 10 Hz steps)");
                return;
            }
            cfg.cw_pitch10 = (uint8_t)(hz / 10);
            radio_cw_rx_changed();
        } else if (!strcmp(k, "cwfilter")) {
            int c = cw_filter_by_hz(atoi(v));
            if (c < 0) {
                cmd_err("cwfilter 500|1000|1200|2200|3000 (Hz)");
                return;
            }
            cfg.cw_filter = (uint8_t)c;
            radio_cw_rx_changed();
        } else if (!strcmp(k, "cwweight")) {
            int w = atoi(v);
            if (w < CW_WEIGHT_MIN || w > CW_WEIGHT_MAX) {
                cmd_err("cwweight 30-70 (%)");
                return;
            }
            cwtx_speed(0, w);
        } else if (!strcmp(k, "hfssb") || !strcmp(k, "hfam")) {
            /* the HF receiver's filter for SSB or AM (its screen: UP / DOWN; `hf bw` sets the mode in use) */
            int mode = k[2] == 's' ? HFRX_USB : HFRX_AM;
            unsigned long want = strtoul(v, NULL, 10);
            uint8_t bw = hfrx_bw_set(cfg.hf_bw, mode, want);
            if (hfrx_bw_hz(bw, mode) != want) {
                cmd_err(mode == HFRX_AM ? "hfam 1000|1800|2000|2500|3000|4000|6000 (Hz)"
                                        : "hfssb 500|1000|1200|2200|3000|4000 (Hz)");
                return;
            }
            cfg.hf_bw = bw;
            if (radio_hfrx_on()) {
                hfrx_t h = radio_hfrx_get();
                radio_hfrx_set(&h); /* applied with the tuning */
            }
        } else if (!strcmp(k, "cwwpm")) {
            int w = atoi(v);
            if (w < 5 || w > 40) {
                cmd_err("cwwpm 5-40");
                return;
            }
            cwtx_speed(w, 0);
        } else {
            cmd_err("set <call|grid|power|txhz|cq|autoseq|calauto|timeauto|light|bat|signal|uart|freq|custom1-4|pick|autocq|tot|gps|cqslot|agc|rx|drift|region|cwpitch|cwfilter|cwwpm|cwweight|cwkeyer|cwswap|cwtot|fmtot|sidetone|start|hfssb|hfam> <value>");
            return;
        }
    }
    OUT("call %s grid %s band %u power %s txhz %u cq %s autoseq %u calauto %u timeauto %u light %u uart %u\r\n",
        cfg.call, cfg.grid, cfg.band, power_names[cfg.power], cfg.tx_hz, cq_names[cfg.cq_type], cfg.auto_seq,
        cfg.cal_auto, cfg.time_auto, cfg.backlight, cfg.uart_log);
    OUT("pick %s autocq %u tot %u bat %s signal %s gps %s agc %s rx %s drift %s region %d\r\n",
        pick_names[cfg.cq_pick < PICK_TYPES ? cfg.cq_pick : 0], cfg.auto_cq, cfg.tot_min,
        cfg.bat_volts ? "volts" : "percent", cfg.sig_s ? "s" : "dbm",
        cfg.gps == GPS_TIME ? "time" : cfg.gps == GPS_TIME_GRID ? "locator" : "off",
        cfg.agc == AGC_CHIP ? "chip" : "slot", cfg.rx == RX_BK4829 ? "bk" : "si",
        cfg.drift == DRIFT_LINE ? "line" : cfg.drift == DRIFT_PIECE ? "piecewise" : cfg.drift == DRIFT_OFF ? "off" : "costas", settings_region() + 1);
    OUT("cwpitch %d cwfilter %d\r\n", cw_pitch_hz(), cw_filter_hz());
    cmd_ok();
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
    OUT("bat=%u\r\nsignal=%u\r\ngps=%u\r\ncqslot=%u\r\nagc=%u\r\nrx=%u\r\ndrift=%u\r\nregion=%d\r\nlog=%lu\r\n"
        "clock=%s\r\ncwpitch=%d\r\ncwfilter=%u\r\n",
        cfg.bat_volts, cfg.sig_s, cfg.gps, cfg.cq_slot, cfg.agc, cfg.rx, cfg.drift,
        settings_region() + 1, (unsigned long)qlog_count(), utc_date_known() ? "set" : utc_valid() ? "synced" : "unset",
        cw_pitch_hz(), cw_filter_hz());
    int wpm, weight;
    bool busy;
    const char *e;
    cwtx_get(&wpm, &weight, &busy, &e);
    OUT("cwwpm=%d\r\ncwkeyer=%u\r\nsidetone=%u\r\ncwswap=%u\r\nstart=%u\r\n", wpm, cfg.cw_keyer, cfg.sidetone,
        cfg.cw_swap, cfg.start_app);
    OUT("cwtot=%u\r\nfmtot=%u\r\n", tx_tot_s[tx_tot_index(cfg.cw_tot, 1)], tx_tot_s[tx_tot_index(cfg.fm_tot, 3)]);
    OUT("modeband=%u,%u,%u\r\n", cfg.mode_band[0], cfg.mode_band[1], cfg.mode_band[2]);
    OUT("fmactive=%c\r\nfmmic=%u\r\n", 'a' + (cfg.fm.active & 1), cfg.fm.mic ? cfg.fm.mic : 8u);
    OUT("cwweight=%d\r\nhfssb=%u\r\nhfam=%u\r\n", weight, hfrx_bw_hz(cfg.hf_bw, HFRX_USB),
        hfrx_bw_hz(cfg.hf_bw, HFRX_AM));
    /* the band by name ("10m", "2m", "custom1"), for clients: the numbers move when bands are added */
    char bn[12];
    size_t j = 0;
    for (const char *p = band_name(cfg.band); *p && j < sizeof bn - 1u; p++) {
        if (*p != ' ') {
            bn[j++] = (char)tolower((unsigned char)*p);
        }
    }
    bn[j] = 0;
    OUT("bandname=%s\r\n", bn);
    cmd_ok();
}

static void cmd_save(const args_t *a)
{
    (void)a;
    if (!settings_save()) {
        cmd_err("flash");
        return;
    }
    cmd_ok();
}

/* UTC seconds -> "YYYYMMDD" and "HHMMSS" */
static void ymd_hms(uint32_t t, char d[16], char h[12])
{
    int y, mm, dd;
    utc_civil((int32_t)(t / 86400u), &y, &mm, &dd);
    uint32_t s = t % 86400u;
    snprintf(d, 16, "%04d%02d%02d", y % 10000, mm, dd);
    snprintf(h, 12, "%02lu%02lu%02lu", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u),
             (unsigned long)(s % 60u));
}

#define ADIF(tag, val) OUT("<%s:%u>%s ", tag, (unsigned)strlen(val), val)

/* log add <call> <mode> <kHz> [sent|-] [rcvd|-] [locator]: a QSO by hand, now (UTC) if the date is known */
static void cmd_log_add(const args_t *a)
{
    int m = qlog_mode_parse(cmd_arg(a, 3));
    double khz = atof(cmd_arg(a, 4));
    const char *call = cmd_arg(a, 2);
    char loc[8];
    snprintf(loc, sizeof loc, "%s", cmd_arg(a, 7));
    if (a->argc < 5 || m < 0 || khz < QLOG_KHZ_MIN || khz > QLOG_KHZ_MAX || !call[0] || strlen(call) > 11u ||
        strlen(cmd_arg(a, 7)) >= sizeof loc || (loc[0] && !locator_norm(loc))) {
        cmd_err("log add <call> <ft8|ft4|cw|ssb|fm|am|rtty|psk31|jt65|sstv> <kHz> [sent|-] [rcvd|-] [locator]");
        return;
    }
    if (!cfg.call[0]) {
        cmd_err("log add: set your callsign first (set call)"); /* as the Log form asks */
        return;
    }
    qlog_rec_t r;
    qlog_hand(&r, (uint8_t)m, (uint32_t)(khz * 1000.0 + 0.5), utc_date_known() ? (uint32_t)(utc_ms() / 1000u) : 0u,
              cfg.call, cfg.grid);
    snprintf(r.call, sizeof r.call, "%s", call);
    for (char *p = r.call; *p; p++) { /* as the Log form takes it: upper case, letters, digits and / */
        *p = (char)toupper((unsigned char)*p);
        if (!isalnum((unsigned char)*p) && *p != '/') {
            cmd_err("log add: the call has letters, digits and / only");
            return;
        }
    }
    for (int i = 0; i < 2; i++) {
        const char *v = cmd_arg(a, 5 + i);
        if (v[0] && !qlog_set_report(&r, i == 1, strcmp(v, "-") ? v : "")) {
            cmd_err(qlog_digital((uint8_t)m) ? "report: dB, -50..+49" : "report: RST (599) or RS (59)");
            return;
        }
    }
    snprintf(r.grid, sizeof r.grid, "%s", loc);
    if (!qlog_add(&r)) {
        cmd_err("flash");
        return;
    }
    OUT("log added no. %lu\r\n", (unsigned long)r.seq);
    cmd_ok();
}

/* log edit <no.> <field> <value> ...: call, loc, mode, khz, sent, rcvd, mycall, myloc, time <YYYYMMDD> <HHMM[SS]> | time - (unknown).
 * The fields in the order given (a new mode first, then its reports). The edited QSO is written again with the next
 * number and the old one deleted: the log is a ring in write order (qlog.c), a number never goes back. */
static void cmd_log_edit(const args_t *a)
{
    uint32_t seq = (uint32_t)strtoul(cmd_arg(a, 2), NULL, 10);
    qlog_rec_t r;
    bool found = false;
    for (uint32_t i = 0; seq && !found && qlog_get(i, &r); i++) {
        found = r.seq == seq;
    }
    if (!found) {
        cmd_err("log edit <no.> call|loc|mode|khz|sent|rcvd|mycall|myloc <value> | time <YYYYMMDD> <HHMM> | time -");
        return;
    }
    for (int k = 3; k < a->argc; k += 2) {
        const char *f = a->argv[k], *v = cmd_arg(a, k + 1);
        bool ok = k + 1 < a->argc;
        if (!ok) {
        } else if (!strcmp(f, "call")) {
            ok = v[0] && strlen(v) < sizeof r.call;
            snprintf(r.call, sizeof r.call, "%s", v);
            for (char *p = r.call; *p; p++) {
                *p = (char)toupper((unsigned char)*p);
                ok = ok && (isalnum((unsigned char)*p) || *p == '/');
            }
        } else if (!strcmp(f, "mycall")) {
            ok = v[0] && strlen(v) < sizeof r.my_call;
            snprintf(r.my_call, sizeof r.my_call, "%s", v);
            for (char *p = r.my_call; *p; p++) {
                *p = (char)toupper((unsigned char)*p);
                ok = ok && (isalnum((unsigned char)*p) || *p == '/');
            }
        } else if (!strcmp(f, "myloc")) { /* kept to 4 characters, as the radio logs it */
            char g[sizeof r.grid] = "";
            ok = !strcmp(v, "-") || (strlen(v) < sizeof g && (strcpy(g, v), locator_norm(g)));
            memcpy(r.my_grid, g, sizeof r.my_grid);
        } else if (!strcmp(f, "loc")) {
            char g[sizeof r.grid] = "";
            ok = !strcmp(v, "-") || (strlen(v) < sizeof g && (strcpy(g, v), locator_norm(g)));
            memcpy(r.grid, g, sizeof r.grid);
        } else if (!strcmp(f, "mode")) {
            int m = qlog_mode_parse(v);
            char rs[8], rr[8];
            qlog_report(&r, false, rs);
            qlog_report(&r, true, rr);
            ok = m >= 0;
            if (ok && m != r.mode) {
                r.mode = (uint8_t)m;
                r.tx_hz = qlog_digital(r.mode) ? r.tx_hz : 0u;
                /* the reports kept where they still mean something in the new mode, else none */
                if (!qlog_set_report(&r, false, rs)) {
                    qlog_set_report(&r, false, "");
                }
                if (!qlog_set_report(&r, true, rr)) {
                    qlog_set_report(&r, true, "");
                }
            }
        } else if (!strcmp(f, "khz")) {
            double khz = atof(v);
            ok = khz >= QLOG_KHZ_MIN && khz <= QLOG_KHZ_MAX;
            if (ok) {
                r.dial = (uint32_t)(khz * 1000.0 + 0.5);
                r.tx_hz = 0;
                r.band = 0xFFu; /* the frequency typed: no band index of a mode app */
            }
        } else if (!strcmp(f, "sent") || !strcmp(f, "rcvd")) {
            ok = qlog_set_report(&r, f[0] == 'r', strcmp(v, "-") ? v : "");
        } else if (!strcmp(f, "time")) {
            if (!strcmp(v, "-")) {
                r.flags &= (uint8_t)~QLOG_F_TIME;
                r.t_on = r.t_off = 0;
                k--; /* one value */
            } else {
                const char *h = cmd_arg(a, k + 2);
                size_t hl = strlen(h);
                int y = 0, mo = 0, d = 0, hh = 0, mi = 0, ss = 0;
                ok = strlen(v) == 8 && strspn(v, "0123456789") == 8 && (hl == 4 || hl == 6) &&
                     strspn(h, "0123456789") == hl && sscanf(v, "%4d%2d%2d", &y, &mo, &d) == 3 &&
                     sscanf(h, "%2d%2d", &hh, &mi) == 2 && (hl == 4 || sscanf(h + 4, "%2d", &ss) == 1) &&
                     utc_date_ok(y, mo, d) && hh < 24 && mi < 60 && ss < 60;
                if (ok) {
                    uint32_t len = (r.flags & QLOG_F_TIME) && r.t_off >= r.t_on ? r.t_off - r.t_on : 0u;
                    r.t_on = (uint32_t)utc_days(y, mo, d) * 86400u + (uint32_t)(hh * 3600 + mi * 60 + ss);
                    r.t_off = r.t_on + len;
                    r.flags |= QLOG_F_TIME;
                }
                k++; /* two values */
            }
        } else {
            ok = false;
        }
        if (!ok) {
            char e[64];
            snprintf(e, sizeof e, "log edit: bad %s", f);
            cmd_err(e);
            return;
        }
    }
    r.flags |= QLOG_F_HAND; /* changed by hand */
    if (!qlog_add(&r)) {
        cmd_err("flash");
        return;
    }
    if (!qlog_delete(seq)) {
        cmd_err("flash: the old QSO is still there");
        return;
    }
    OUT("log edited no. %lu is now no. %lu\r\n", (unsigned long)seq, (unsigned long)r.seq);
    cmd_ok();
}

/* log | log adif | log add ... | log del <no.> | log clear yes */
static void cmd_log(const args_t *a)
{
    const char *s = cmd_arg(a, 1);
    if (!strcmp(s, "add")) {
        cmd_log_add(a);
        return;
    }
    if (!strcmp(s, "edit")) {
        cmd_log_edit(a);
        return;
    }
    if (!strcmp(s, "clear")) {
        if (strcmp(cmd_arg(a, 2), "yes") != 0) {
            cmd_err("log clear yes  (erases the whole QSO log)");
            return;
        }
        if (!qlog_clear()) {
            cmd_err("flash");
            return;
        }
        cmd_ok();
        return;
    }
    if (!strcmp(s, "del")) {
        uint32_t seq = (uint32_t)strtoul(cmd_arg(a, 2), NULL, 10);
        if (!seq) {
            cmd_err("log del <number>  (the QSO's number, as in `log`)");
            return;
        }
        if (!qlog_delete(seq)) {
            cmd_err("no such QSO, or flash");
            return;
        }
        cmd_ok();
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
        qlog_report(&r, false, rs);
        qlog_report(&r, true, rr);
        uint32_t f = r.dial + r.tx_hz;
        freq_mhz(f, 6, fq, sizeof fq);
        snprintf(mg, sizeof mg, "%.4s", r.my_grid);
        snprintf(no, sizeof no, "%lu", (unsigned long)r.seq);
        if (!adif) {
            OUT("Q %lu %s %s %-10s %-4s %s %s %s %s %s %s\r\n", (unsigned long)r.seq, d, tk ? h : "------", r.call,
                r.grid[0] ? r.grid : "-", rs[0] ? rs : "--", rr[0] ? rr : "--", fq, qlog_mode_name(r.mode),
                r.my_call[0] ? r.my_call : "-", mg[0] ? mg : "-");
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
        if (rs[0]) {
            ADIF("RST_SENT", rs);
        }
        if (rr[0]) {
            ADIF("RST_RCVD", rr);
        }
        ADIF("STATION_CALLSIGN", r.my_call);
        if (mg[0]) {
            ADIF("MY_GRIDSQUARE", mg);
        }
        char cm[96];
        snprintf(cm, sizeof cm, "%s no. %s%s%s", FW_NAME, no, r.flags & QLOG_F_HAND ? ", entered by hand" : "",
                 tk ? "" : ", time unknown");
        ADIF("COMMENT", cm);
        OUT("<EOR>\r\n");
    }
    if (adif) {
        OUT("ADIF end\r\n");
    }
    cmd_ok();
}

static void cmd_halt(const args_t *a)
{
    (void)a;
    qso_halt();
    cmd_ok();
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
    cmd_ok();
}
extern volatile bool ui_hold;

static void cmd_ui(const args_t *a)
{
    ui_hold = !strcmp(cmd_arg(a, 1), "hold");
    cmd_ok();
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

static const cmd_t cmds[] = {
    {"help", cmd_help, "this list"},
    {"info", cmd_info, "firmware, clock, band, radio state"},
    {"ver", cmd_ver, "the build: version, commit, branch, date, settings layout, console capabilities, apps"},
    {"app", cmd_app, "[ft8|ft4|wspr|cw|hf|log|settings|about|home]  open an app (as Home + OK); the one running"},
    {"stat", cmd_stat, "receiver, TX, memory, task stacks"},
    {"temp", cmd_temp, "MCU temperature: mV, about C, change since the first reading"},
    {"time", cmd_time, "[unix ms]  show / set the clock (UTC, ms since 1970)"},
    {"key", cmd_key, "<name> [long | knob steps]  press a key (ok back up down left right 0-9 * # abc vm ptt knob)"},
    {"kscan", cmd_kscan, "[seconds] [settle us]  (test) key matrix raw: columns low per row, recovery us, keys read"},
    {"ui", cmd_ui, "hold|run  (test) stop / resume drawing"},
    {"get", cmd_get, "all settings as key=value"},
    {"set", cmd_set, "[name value]  call grid power txhz cq autoseq calauto timeauto light uart freq custom1-4 pick autocq tot gps cqslot agc rx drift region cwpitch cwfilter cwwpm cwweight cwkeyer cwswap sidetone cwtot fmtot start hfssb hfam"},
    {"save", cmd_save, "store the settings (the menu saves on exit)"},
    {"log", cmd_log, "[adif | add <call> <mode> <kHz> [sent] [rcvd] [loc] | edit <no.> <field> <value>... | del <no.> | clear yes]  QSO log"},
    {"halt", cmd_halt, "TX off now"},
    {"ram", cmd_ram, "[96 yes]  RAM size (PocketFox needs 224 KB; 96: a test at the next start, then back)"},
    {"usd", cmd_usd, "(test) MCU option bytes and flash protection status (read only)"},
    {"sfread", cmd_sfread, "<addr> <len>  read the SPI flash (factory data backup; read only)"},
    {"reboot", cmd_reboot, "restart; opens the bootloader window (flashing)"},
};
CMD_GROUP(cmd_group_system, "System", cmds);


static const cmd_group_t *const groups[] = {&cmd_group_system, &cmd_group_ftx, &cmd_group_wspr, &cmd_group_radio, &cmd_group_fm};
#define NGROUPS (sizeof groups / sizeof groups[0])

static void cmd_help(const args_t *a)
{
    (void)a;
    for (size_t g = 0; g < NGROUPS; g++) {
        OUT("-- %s\r\n", groups[g]->title);
        for (size_t i = 0; i < groups[g]->n; i++) {
            OUT("%-7s %s\r\n", groups[g]->cmds[i].name, groups[g]->cmds[i].help);
        }
    }
    cmd_ok();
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
    for (size_t g = 0; g < NGROUPS; g++) {
        for (size_t i = 0; i < groups[g]->n; i++) {
            if (!strcmp(a.argv[0], groups[g]->cmds[i].name)) {
                groups[g]->cmds[i].fn(&a);
                return;
            }
        }
    }
    cmd_err("unknown command (help)");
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
                cmd_err("line too long");
            } else if (len) {
                line[len] = 0;
                con_lines++;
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
