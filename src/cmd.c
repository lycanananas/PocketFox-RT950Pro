/* Debug console on the programming cable (115200 8N1): one command per line, replies end with "OK" or "ERR ...".
 * Decodes (D lines) and slot summaries (S lines) are printed as they come when cfg.uart_log is on. */
#include "app.h"
#include "board.h"
#include "console.h"
#include "keys.h"
#include "qso.h"
#include "radio.h"
#include "rfpath.h"
#include "rx.h"
#include "si4732.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LINE_MAX 128
#define ARGS_MAX 8

typedef struct {
    int argc;
    char *argv[ARGS_MAX];
} args_t;

#define OUT(...) console_printf(__VA_ARGS__)

static void ok(void) { console_puts("OK\r\n"); }
static void err(const char *why) { OUT("ERR %s\r\n", why); }
static const char *arg(const args_t *a, int i) { return i < a->argc ? a->argv[i] : ""; }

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
    OUT("band %u %s %lu path %s relay_sw %lu\r\n", cfg.band, bands[cfg.band].name, (unsigned long)bands[cfg.band].dial,
        path_name(path_get()), (unsigned long)path_relay_switches());
    OUT("radio %s err %s si_corr %ld\r\n", state_name(rs.state), rs.err ? rs.err : "-", (long)si_corr_ppb());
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

static void cmd_band(const args_t *a)
{
    if (a->argc > 1) {
        int b = -1;
        for (int i = 0; i < NBANDS; i++) {
            if (!strcasecmp(a->argv[1], bands[i].name)) {
                b = i;
            }
        }
        if (b < 0) {
            b = atoi(a->argv[1]);
        }
        if (b < 0 || b >= NBANDS) {
            err("band <17m|15m|12m|10m|0-3>");
            return;
        }
        radio_set_band(b);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    OUT("band %u %s %lu\r\n", cfg.band, bands[cfg.band].name, (unsigned long)bands[cfg.band].dial);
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
    for (int b = 0; b < NBANDS; b++) {
        OUT("cal %s valid %u ppb %ld hz %d when %lu\r\n", bands[b].name, bandcal[b].valid, (long)bandcal[b].ppb,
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
            cfg.power = (uint8_t)(atoi(v) % PWR_LEVELS);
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
            cfg.cq_type = (uint8_t)(atoi(v) % CQ_TYPES);
        } else if (!strcmp(k, "autoseq")) {
            cfg.auto_seq = (uint8_t)(atoi(v) != 0);
        } else if (!strcmp(k, "calauto")) {
            cfg.cal_auto = (uint8_t)(atoi(v) != 0);
        } else if (!strcmp(k, "timeauto")) {
            cfg.time_auto = (uint8_t)(atoi(v) != 0);
        } else if (!strcmp(k, "light")) {
            cfg.backlight = (uint8_t)(atoi(v) != 0);
        } else if (!strcmp(k, "uart")) {
            cfg.uart_log = (uint8_t)(atoi(v) != 0);
        } else {
            err("set <call|grid|power|txhz|cq|autoseq|calauto|timeauto|light|uart> <value>");
            return;
        }
    }
    OUT("call %s grid %s band %u power %s txhz %u cq %s autoseq %u calauto %u timeauto %u light %u uart %u\r\n",
        cfg.call, cfg.grid, cfg.band, power_names[cfg.power], cfg.tx_hz, cq_names[cfg.cq_type], cfg.auto_seq,
        cfg.cal_auto, cfg.time_auto, cfg.backlight, cfg.uart_log);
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
    OUT("DUMP %lu\r\n", 89ul * 738ul);
    int32_t s = rx_dump_last(dump_put);
    OUT("\r\nSLOT %ld\r\n", (long)s);
    ok();
}

extern float rx_meas_std;
extern volatile bool ui_hold;

/* tone <lo> <hi> <rows>: the strongest tone (mean, spread of the 80 ms rows); ui hold|run */
static void cmd_tone(const args_t *a)
{
    uint32_t f = rx_measure_tone((uint32_t)atoi(arg(a, 1)), (uint32_t)atoi(arg(a, 2)), (uint32_t)atoi(arg(a, 3)));
    OUT("tone %lu mHz std %.2f Hz\r\n", (unsigned long)f, (double)rx_meas_std);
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
    {"info", cmd_info, "firmware, time, band, radio state"},
    {"time", cmd_time, "[unix ms]  UTC (set from the PC)"},
    {"key", cmd_key, "<key> [long|<knob steps>]  inject a key"},
    {"band", cmd_band, "[17m|15m|12m|10m]"},
    {"cal", cmd_cal, "[now]  per-band calibration"},
    {"set", cmd_set, "[<name> <value>]  settings"},
    {"save", cmd_save, "settings to the flash page"},
    {"msgs", cmd_msgs, "[n]  last decoded / sent messages"},
    {"qso", cmd_qso, "[cq|reply <seq>|tx on|off|pick <n>|clear|hz <hz>]"},
    {"halt", cmd_halt, "TX off now"},
    {"stat", cmd_stat, "receiver, TX, heap, stacks"},
    {"busy", cmd_busy, "[parity]  busy map"},
    {"wf", cmd_wf, "the last decoded slot's waterfall (binary dump)"},
    {"tone", cmd_tone, "<lo> <hi> <rows>  strongest tone, mean and spread"},
    {"ui", cmd_ui, "hold|run  stop / resume drawing (noise tests)"},
    {"reboot", cmd_reboot, "reset (bootloader window, for flash.py)"},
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

void cmd_start(void) { xTaskCreate(console_task, "con", 768, NULL, PRIO_CONSOLE, NULL); }
