/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FT8 receiver on the PC: src/apps/ftx/rx.c as it is (audio task, waterfall, decode task) on host stand-ins for
 * FreeRTOS and the ADC stream (tests/host), fed with FT8 slots made here: GFSK signals in white noise from a fixed
 * seed, at the ADC's 6400 S/s and 12 bits. The tasks run at a frozen clock while they work (tests/host/rtos.c), so
 * the decodes are the same on every PC.
 *
 * Checks: no false decode, ever; every signal down to -16 dB decoded, with its frequency, DT and SNR right; and
 * every message in tests/rx_baseline.txt (what the receiver decoded when it was written) decoded again. The weak
 * scenes (40 signals at -18 dB, 40 at -19 dB) are where a small loss of sensitivity shows. A change that decodes
 * more is reported: write the new baseline with UPDATE=1 build-sim/tests/rx and commit it with the change.
 *
 * The noise is rounded to the ADC's 12 bits, so a last-bit difference in another C library's sin or log almost
 * never reaches a sample: the decodes are the same on any x86-64 PC with this compiler setting (no FMA, no
 * fast-math).
 *
 * run.sh: deps src/apps/ftx/ftxdecode.c src/apps/ftx/ftxdec.c src/apps/ftx/ftxdec_ldpc.c src/apps/ftx/dedrift.c src/apps/ftx/tables.c tests/host/rtos.c FT8LIB/ft8/constants.c FT8LIB/ft8/crc.c FT8LIB/ft8/ldpc.c FT8LIB/ft8/message.c FT8LIB/ft8/text.c FT8LIB/ft8/encode.c
 */
#include "rx.h"
#include "app.h"
#include "console.h"
#include "ftxradio.h"
#include "mem.h"
#include "qso.h"
#include "rtos.h"
#include <ft8/constants.h>
#include <ft8/encode.h>
#include <ft8/message.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RATE  6400
#define NSPS  1024 /* samples per symbol: 0.16 s */
#define SLOT  (15 * RATE)
#define LEAD  RATE /* the stream starts 1 s before the first slot */
#define SLOT0 117910080 /* some slot (2026-01-23): only the printed times depend on it */
#define SIGMA 100.0 /* noise rms, ADC counts */

/* ---- the firmware's other parts, as far as rx.c needs them ---- */
settings_t cfg;
static int verbose;
void console_printf(const char *fmt, ...)
{
    if (verbose) {
        va_list a;
        va_start(a, fmt);
        vprintf(fmt, a);
        va_end(a);
    }
}
void ftxradio_recheck(int32_t decoded_slot) { (void)decoded_slot; }
bool mem_big(void) { return true; }
qso_t qso_get(void)
{
    /* in a QSO with DL1ABC: the decoder also tries "SP5ABC DL1ABC ..." a priori (main sets our call) */
    qso_t q;
    memset(&q, 0, sizeof q);
    q.active = true;
    strcpy(q.dx, "DL1ABC");
    return q;
}
/* UTC is the tick plus this: stream start (tick 0) = 1 s before SLOT0 */
static const uint64_t utc0 = (uint64_t)SLOT0 * 15000u - 1000u;
uint64_t utc_at_tick(uint32_t tick) { return utc0 + tick; }
uint32_t utc_tick_of(uint64_t ms) { return (uint32_t)(ms - utc0); }
int32_t utc_adjust_auto(int32_t ms) { return ms; }
uint64_t utc_ms(void) { return utc0; } /* rx_pause, not called here */
void utc_hms(uint64_t ms, char out[9])
{
    uint32_t s = (uint32_t)(ms / 1000u % 86400u);
    snprintf(out, 9, "%02u:%02u:%02u", s / 3600u % 100u, s / 60u % 60u, s % 60u);
}

#define MAXD 256
static rx_msg_t got[MAXD];
static int ngot;
void qso_on_slot(int32_t slot, const rx_msg_t *m, int n)
{
    (void)slot;
    for (int i = 0; i < n && ngot < MAXD; i++) {
        got[ngot++] = m[i];
    }
}

/* ---- the signals ---- */
typedef struct {
    const char *text;
    float hz;    /* tone 0 */
    float snr;   /* dB in 2500 Hz */
    float dt;    /* s: the start is 0.5 s + dt into the slot */
    float drift; /* Hz over the 12.64 s */
    int opt;     /* may be lost at any level (overlaps another) */
} sig_t;

typedef struct {
    const char *name;
    sig_t s[32];
} scene_t;

/* Neutral example calls only. */
#define WEAK {"weak", {{0}}}
static scene_t scenes[] = {
    {"mixed",
     {{"CQ SP9ABC FN42", 520, -4, 0.0f, 0, 0},
      {"SP9ABC DL1ABC -12", 780, -8, 0.3f, 0, 0},
      {"CQ DX G4ABC FN31", 1040, -12, -0.4f, 0, 0},
      {"DL1ABC SP9ABC R-07", 1310, -14, 0.8f, 0, 0},
      {"G4ABC OZ1ABC RR73", 1590, -16, 0.1f, 0, 0},
      {"OZ1ABC DL1ABC 73", 1860, -17, 0.5f, 0, 0},
      {"CQ F5ABC JO62", 2130, -18, -0.2f, 0, 0},
      {"I2ABC SP9ABC KO02", 2400, -19, 0.0f, 0, 0},
      {"CQ EA3ABC JN11", 2670, -21, 0.2f, 0, 0},
      {"TNX 73 GL", 330, -10, 0.0f, 0, 0}}},
    {"noise", {{0}}},
    {"drift",
     {{"CQ SP9ABC FN42", 600, -14, 0.0f, 12, 0},       {"SP9ABC DL1ABC -12", 1000, -15, 0.2f, 12, 0},
      {"CQ G4ABC FN31", 1400, -16, 0.0f, 12, 0},        {"DL1ABC SP9ABC R-07", 1800, -17, 0.4f, 12, 1},
      {"G4ABC OZ1ABC RR73", 2200, -18, 0.0f, 12, 1},    {"CQ F5ABC JO62", 2600, -18, -0.3f, 12, 1},
      {"CQ EA3ABC IM98", 400, -17, 0.1f, 12, 1},       {"CQ OK1ABC JO70", 2800, -18, 0.0f, 12, 1}}},
    {"strong neighbour",
     {{"CQ SP9ABC FN42", 1000, 18, 0.0f, 0, 0},
      {"SP9ABC DL1ABC -12", 1060, -12, 0.2f, 0, 0},
      {"CQ G4ABC FN31", 940, -12, 0.0f, 0, 0},
      {"CQ F5ABC JO62", 2000, -14, 0.0f, 0, 0}}},
    {"crowded",
     {{"CQ SP2ABA FN42", 300, -6, 0.0f, 0, 0},   {"CQ SP2ABB FN42", 400, -12, 0.1f, 0, 0},
      {"CQ SP2ABC FN42", 480, -8, 0.2f, 0, 0},   {"CQ SP2ABD FN42", 570, -14, 0.0f, 0, 0},
      {"CQ SP2ABE FN42", 650, -10, 0.3f, 0, 0},  {"CQ SP2ABF FN42", 740, -6, -0.1f, 0, 0},
      {"CQ SP2ABG FN42", 830, -13, 0.0f, 0, 0},  {"CQ SP2ABH FN42", 910, -9, 0.4f, 0, 0},
      {"CQ SP2ABI FN42", 1000, -11, 0.0f, 0, 0}, {"CQ SP2ABJ FN42", 1090, -15, 0.2f, 0, 0},
      {"CQ SP2ABK FN42", 1170, -7, 0.0f, 0, 0},  {"CQ SP2ABL FN42", 1260, -12, 0.1f, 0, 0},
      {"CQ SP2ABM FN42", 1350, -10, 0.0f, 0, 0}, {"CQ SP2ABN FN42", 1430, -14, 0.5f, 0, 0},
      {"CQ SP2ABO FN42", 1520, -8, 0.0f, 0, 0},  {"CQ SP2ABP FN42", 1610, -13, 0.2f, 0, 0},
      {"CQ SP2ABQ FN42", 1700, -9, 0.0f, 0, 0},  {"CQ SP2ABR FN42", 1780, -16, 0.1f, 0, 0},
      {"CQ SP2ABS FN42", 1870, -11, 0.0f, 0, 0}, {"CQ SP2ABT FN42", 1960, -12, 0.3f, 0, 1},
      {"CQ SP2ABU FN42", 1985, -12, 1.1f, 0, 1}, {"CQ SP2ABV FN42", 2140, -10, 0.0f, 0, 0},
      {"CQ SP2ABW FN42", 2230, -15, 0.2f, 0, 0}, {"CQ SP2ABX FN42", 2320, -7, 0.0f, 0, 0},
      {"CQ SP2ABY FN42", 2500, -13, 0.1f, 0, 0}}},
    {"overlap",
     {{"CQ SP3ABC JO82", 800, -4, 0.0f, 0, 0},     {"SP3ABC DL3ABC JO62", 812, -10, 0.4f, 0, 1},
      {"CQ G3ABC IO91", 1400, 0, 0.1f, 0, 0},      {"G3ABC OZ3ABC JO65", 1420, -8, -0.3f, 0, 1},
      {"CQ F3ABC JN18", 2000, -6, 0.0f, 0, 0},     {"F3ABC EA3ABC JN11", 2006, -9, 0.6f, 0, 1},
      {"CQ I3ABC JN45", 2500, -2, 0.0f, 0, 0},     {"I3ABC OK3ABC JO70", 2525, -12, 0.2f, 0, 1}}},
    /* to us (SP5ABC), below the level a plain decode reaches: the a-priori decodes */
    {"to us",
     {{"SP5ABC DL1ABC R-15", 500, -21, 0.0f, 0, 1},  {"SP5ABC DL1ABC RR73", 900, -22, 0.2f, 0, 1},
      {"SP5ABC G4ABC JO01", 1300, -21, 0.1f, 0, 1},  {"SP5ABC OZ1ABC -10", 1700, -22, -0.2f, 0, 1},
      {"SP5ABC F5ABC R-12", 2100, -20, 0.3f, 0, 1},  {"SP5ABC I2ABC 73", 2500, -21, 0.0f, 0, 1},
      {"G4ABC DL1ABC -13", 700, -21, 0.0f, 0, 1},   {"CQ EA3ABC IM98", 1500, -21, 0.4f, 0, 1}}},
    /* filled in main: WEAK_N scenes of 10 at -18 dB, then WEAK_N at -19 dB */
#define WEAK_N 4
    WEAK, WEAK, WEAK, WEAK, WEAK, WEAK, WEAK, WEAK,
};
#define NSCENE (int)(sizeof scenes / sizeof scenes[0])
#define WEAK0  (NSCENE - 2 * WEAK_N)

static void make_weak(void)
{
    static const float dt[10] = {0.0f, 0.2f, -0.3f, 0.5f, 0.1f, -0.1f, 0.3f, 0.0f, 0.7f, -0.2f};
    static const char *const pfx[8] = {"OK", "OE", "HA", "YO", "LY", "ES", "OH", "SM"};
    static char text[2 * WEAK_N][10][20];
    for (int k = 0; k < 2 * WEAK_N; k++) {
        scene_t *sc = &scenes[WEAK0 + k];
        static char name[2 * WEAK_N][16];
        snprintf(name[k], sizeof name[k], "weak %d #%d", k < WEAK_N ? -18 : -19, k % WEAK_N + 1);
        sc->name = name[k];
        for (int i = 0; i < 10; i++) {
            snprintf(text[k][i], sizeof text[k][i], "CQ %s%dABC JO%d%d", pfx[k], i, 2 + k % 6, i);
            sc->s[i] = (sig_t){text[k][i], 350.0f + 250.0f * (float)i + 13.0f * (float)k, k < WEAK_N ? -18.0f : -19.0f,
                               dt[(i + k) % 10], 0, 0};
        }
    }
}

static uint64_t rng = 0x9E3779B97F4A7C15u;
static double urand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return ((double)(rng >> 11) + 0.5) / 9007199254740992.0;
}
static double gauss(void) { return sqrt(-2.0 * log(urand())) * cos(2.0 * M_PI * urand()); }

/* What a receiver that never heard the calls prints for s: hashed ones show as <...> */
static bool no_lookup(ftx_callsign_hash_type_t t, uint32_t h, char *call)
{
    (void)t;
    (void)h;
    (void)call;
    return false;
}
static void no_save(const char *call, uint32_t n22)
{
    (void)call;
    (void)n22;
}
static void expect_text(const sig_t *s, char out[40])
{
    static ftx_callsign_hash_interface_t none = {no_lookup, no_save};
    ftx_message_t m;
    ftx_message_offsets_t off;
    if (ftx_message_encode(&m, &none, s->text) != FTX_MESSAGE_RC_OK ||
        ftx_message_decode(&m, &none, out, &off) != FTX_MESSAGE_RC_OK) {
        printf("FAIL cannot encode \"%s\"\n", s->text);
        exit(1);
    }
}

/* GFSK, BT 2 (as WSJT-X), tones 6.25 Hz apart, the first and last 1/8 symbol ramped; added to x */
static void add_ft8(double *x, int n, const sig_t *s)
{
    ftx_message_t m;
    if (ftx_message_encode(&m, NULL, s->text) != FTX_MESSAGE_RC_OK) {
        printf("FAIL cannot encode \"%s\"\n", s->text);
        exit(1);
    }
    uint8_t tones[FT8_NN];
    ft8_encode(m.payload, tones);
    static double pulse[3 * NSPS], dev[(FT8_NN + 2) * NSPS];
    const double k = M_PI * sqrt(2.0 / log(2.0)) * 2.0;
    for (int i = 0; i < 3 * NSPS; i++) {
        double t = (i + 0.5) / NSPS - 1.5;
        pulse[i] = 0.5 * (erf(k * (t + 0.5)) - erf(k * (t - 0.5)));
    }
    memset(dev, 0, sizeof dev);
    for (int i = 0; i < FT8_NN + 2; i++) {
        int v = tones[i == 0 ? 0 : i > FT8_NN ? FT8_NN - 1 : i - 1];
        for (int j = 0; j < 3 * NSPS; j++) {
            int a = (i - 1) * NSPS + j;
            if (a >= 0 && a < (FT8_NN + 2) * NSPS) {
                dev[a] += v * pulse[j];
            }
        }
    }
    double amp = SIGMA * sqrt(2.0 * 2500.0 / (RATE / 2.0)) * pow(10.0, s->snr / 20.0);
    int len = FT8_NN * NSPS, ramp = NSPS / 8, at = (int)lround((0.5 + s->dt) * RATE);
    double ph = 2.0 * M_PI * urand();
    for (int i = 0; i < len; i++) {
        double f = s->hz + s->drift * ((double)i / len - 0.5) + 6.25 * dev[NSPS + i];
        ph += 2.0 * M_PI * f / RATE;
        double w = i < ramp ? pow(sin(M_PI / 2 * i / ramp), 2) : i >= len - ramp ? pow(sin(M_PI / 2 * (len - 1 - i) / ramp), 2) : 1.0;
        if (at + i >= 0 && at + i < n) {
            x[at + i] += amp * w * sin(ph);
        }
    }
}

/* "scene<TAB>text" for every decode of a sent message, in decode order per scene */
#define BASELINE "tests/rx_baseline.txt"
static bool sent(int s, const char *text)
{
    for (const sig_t *g = scenes[s].s; g->text; g++) {
        char want[40];
        expect_text(g, want);
        if (!strcmp(text, want)) {
            return true;
        }
    }
    return false;
}
static bool decoded(int s, const char *text)
{
    for (int i = 0; i < ngot; i++) {
        if (got[i].slot == SLOT0 + s && !strcmp(got[i].text, text)) {
            return true;
        }
    }
    return false;
}

/* Compares with (UPDATE set: writes) the baseline; returns the failures. */
static int baseline(void)
{
    if (getenv("UPDATE")) {
        FILE *f = fopen(BASELINE, "w");
        if (!f) {
            printf("FAIL cannot write %s\n", BASELINE);
            return 1;
        }
        /* the tags split so that reuse lint does not read them as this file's own */
        fprintf(f, "# SPDX-" "FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)\n"
                   "# SPDX-" "License-Identifier: GPL-3.0-only\n"
                   "# tests/rx_test.c: messages the receiver decoded (scene, tab, text); written by UPDATE=1\n");
        for (int s = 0; s < NSCENE; s++) {
            for (int i = 0; i < ngot; i++) {
                if (got[i].slot == SLOT0 + s && sent(s, got[i].text)) {
                    fprintf(f, "%s\t%s\n", scenes[s].name, got[i].text);
                }
            }
        }
        fclose(f);
        printf("  baseline written: %s\n", BASELINE);
        return 0;
    }
    FILE *f = fopen(BASELINE, "r");
    if (!f) {
        printf("FAIL no %s (UPDATE=1 writes it)\n", BASELINE);
        return 1;
    }
    char line[80];
    int fails = 0, n = 0;
    static bool listed[MAXD];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *text = strchr(line, '\t');
        if (line[0] == '#' || !text) {
            continue;
        }
        *text++ = 0;
        int s = 0;
        while (s < NSCENE && strcmp(scenes[s].name, line)) {
            s++;
        }
        n++;
        if (s == NSCENE || !decoded(s, text)) {
            printf("FAIL %s: \"%s\" not decoded (it was in the baseline)\n", line, text);
            fails++;
            continue;
        }
        for (int i = 0; i < ngot; i++) {
            if (got[i].slot == SLOT0 + s && !strcmp(got[i].text, text)) {
                listed[i] = true;
            }
        }
    }
    fclose(f);
    int more = 0;
    for (int i = 0; i < ngot; i++) {
        int s = (int)(got[i].slot - SLOT0);
        if (!listed[i] && s >= 0 && s < NSCENE && sent(s, got[i].text)) {
            printf("  new: %s \"%s\" %+d dB\n", scenes[s].name, got[i].text, got[i].snr);
            more++;
        }
    }
    printf("  baseline: %d messages, %d lost, %d new%s\n", n, fails, more,
           more ? " (UPDATE=1 build-sim/tests/rx writes the new baseline)" : "");
    return fails;
}

int main(void)
{
    verbose = getenv("VERBOSE") != NULL;
    strcpy(cfg.call, "SP5ABC");
    strcpy(cfg.grid, "KO02");
    cfg.uart_log = verbose;
    make_weak();
    int n = LEAD + NSCENE * SLOT + RATE;
    double *x = calloc((size_t)n, sizeof *x);
    uint16_t *adc = malloc((size_t)n * sizeof *adc);
    /* each scene its own noise and phases, from its name: adding a scene leaves the others as they were */
    rng = 0x9E3779B97F4A7C15u;
    for (int i = 0; i < n; i++) {
        x[i] = SIGMA * gauss();
    }
    for (int s = 0; s < NSCENE; s++) {
        rng = 0xCBF29CE484222325u; /* FNV-1a of the name */
        for (const char *c = scenes[s].name; *c; c++) {
            rng = (rng ^ (uint8_t)*c) * 0x100000001B3u;
        }
        for (int i = LEAD + s * SLOT; i < LEAD + (s + 1) * SLOT; i++) {
            x[i] = SIGMA * gauss();
        }
        for (const sig_t *g = scenes[s].s; g->text; g++) {
            add_ft8(x + LEAD + s * SLOT, n - LEAD - s * SLOT, g);
        }
    }
    for (int i = 0; i < n; i++) {
        long v = lround(2048.0 + x[i]);
        adc[i] = (uint16_t)(v < 0 ? 0 : v > 4095 ? 4095 : v);
    }
    free(x);

    rx_start();
    host_stream_set(adc, (uint32_t)n);
    host_stream_wait();

    int fails = 0, total = 0, weak_got[2] = {0, 0};
    for (int s = 0; s < NSCENE; s++) {
        const scene_t *sc = &scenes[s];
        int nd = 0, nsig = 0, weak_lost = 0;
        for (const sig_t *g = sc->s; g->text; g++) {
            nsig++;
            const rx_msg_t *hit = NULL;
            char want[40];
            expect_text(g, want);
            for (int i = 0; i < ngot; i++) {
                if (got[i].slot == SLOT0 + s && !strcmp(got[i].text, want)) {
                    hit = &got[i];
                }
            }
            if (!hit) {
                if (g->snr >= -16 && !g->opt) {
                    printf("FAIL %s: lost \"%s\" at %+.0f dB\n", sc->name, g->text, (double)g->snr);
                    fails++;
                } else {
                    weak_lost++;
                }
                continue;
            }
            nd++;
            float dhz = (float)hit->hz - (g->hz - g->drift / 2.0f), ddt = hit->dt10 / 10.0f - g->dt,
                  dsnr = (float)hit->snr - g->snr;
            /* drift: reported near where the signal starts */
            if (fabsf(dhz) > 3.5f + fabsf(g->drift) / 2.0f || fabsf(ddt) > 0.15f || (g->snr < 10 && fabsf(dsnr) > 3.5f)) {
                printf("FAIL %s: \"%s\" %u Hz %+.1f s %+d dB, sent %.0f Hz %+.1f s %+.0f dB\n", sc->name, g->text,
                       hit->hz, hit->dt10 / 10.0, hit->snr, (double)g->hz, (double)g->dt, (double)g->snr);
                fails++;
            }
        }
        /* anything else decoded in this slot is false */
        for (int i = 0; i < ngot; i++) {
            if (got[i].slot != SLOT0 + s) {
                continue;
            }
            bool known = false;
            for (const sig_t *g = sc->s; g->text; g++) {
                char want[40];
                expect_text(g, want);
                known |= !strcmp(got[i].text, want);
            }
            if (!known) {
                printf("FAIL %s: false decode \"%s\" %u Hz %+d dB\n", sc->name, got[i].text, got[i].hz, got[i].snr);
                fails++;
            }
        }
        if (s >= WEAK0) {
            weak_got[s >= WEAK0 + WEAK_N] += nd;
            continue;
        }
        printf("  %-16s %2d/%2d decoded (weak or overlapped lost %d)\n", sc->name, nd, nsig, weak_lost);
        total += nd;
    }
    for (int l = 0; l < 2; l++) {
        printf("  weak %d dB      %2d/%2d decoded\n", l ? -19 : -18, weak_got[l], 10 * WEAK_N);
        total += weak_got[l];
    }
    for (int i = 0; i < ngot; i++) {
        if (got[i].slot < SLOT0 || got[i].slot >= SLOT0 + NSCENE) {
            printf("FAIL decode in slot %d, outside the scenes\n", (int)got[i].slot);
            fails++;
        }
    }
    fails += baseline();
    rx_stat_t st = rx_stats();
    if (st.slots != (uint32_t)NSCENE || st.late || st.lost) {
        printf("FAIL slots decoded %u (want %d), late %u, lost %u\n", st.slots, NSCENE, st.late, st.lost);
        fails++;
    }
    printf("rx: %d decoded, %s\n", total, fails ? "FAILED" : "ok");
    fflush(stdout);
    _exit(fails ? 1 : 0); /* the tasks wait for good */
}
