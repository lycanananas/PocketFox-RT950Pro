/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The WSPR receiver on the PC: src/apps/wspr/wsprrx.c on the receiver's audio stream (src/apps/ftx/rx.c with its
 * sink, tests/host stand-ins), fed with 2-minute periods made here: WSPR signals (162 tones of 0.683 s, as WSJT-X
 * sends them: the encoder is checked against wsprd) in white noise, 12-bit, 12000 S/s.
 *
 * Checks: no false decode; every signal down to -26 dB decoded with its frequency (+-2 Hz), DT (+-0.4 s) and SNR
 * (+-3 dB); the weak period's decodes (-27 to -29 dB) are counted.
 *
 * run.sh: deps src/apps/wspr/wsprcode.c src/apps/ftx/rx.c src/apps/ftx/ftxdecode.c src/apps/ftx/ftxdec.c src/apps/ftx/ftxdec_ldpc.c src/apps/ftx/dedrift.c src/apps/ftx/tables.c tests/host/rtos.c FT8LIB/ft8/constants.c FT8LIB/ft8/crc.c FT8LIB/ft8/ldpc.c FT8LIB/ft8/message.c FT8LIB/ft8/text.c FT8LIB/ft8/encode.c
 */
#include "wsprrx.h"
#include "wsprcode.h"
#include "rx.h"
#include "app.h"
#include "console.h"
#include "ftxradio.h"
#include "mem.h"
#include "qso.h"
#include "rtos.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FS     12000
#define PERIOD (120 * FS)
#define NPER   3
#define SIGMA  100.0
#define P0     14724000 /* some period (2025-12-31) */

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
void ftxradio_recheck(int32_t s) { (void)s; }
bool mem_big(void) { return true; }
qso_t qso_get(void)
{
    qso_t q;
    memset(&q, 0, sizeof q);
    return q;
}
void qso_on_slot(int32_t slot, const rx_msg_t *m, int n)
{
    (void)slot;
    (void)m;
    (void)n;
}
/* the stream starts 3 s before period P0 */
static const uint64_t utc0 = (uint64_t)P0 * 120000u - 3000u;
uint64_t utc_at_tick(uint32_t tick) { return utc0 + tick; }
uint32_t utc_tick_of(uint64_t ms) { return (uint32_t)(ms - utc0); }
int32_t utc_adjust_auto(int32_t ms) { return ms; }
uint64_t utc_ms(void) { return utc0; }
void utc_hms(uint64_t ms, char out[9])
{
    uint32_t s = (uint32_t)(ms / 1000u % 86400u);
    snprintf(out, 9, "%02u:%02u:%02u", s / 3600u % 100u, s / 60u % 60u, s % 60u);
}

typedef struct {
    const char *text;
    float hz, snr, dt, drift;
    int opt;
} sig_t;
static const sig_t per[NPER][10] = {
    {{"K1ABC FN42 37", 1440, -15, 0.0f, 0, 0},
     {"SP9ABC KO02 23", 1470, -20, 0.5f, 0, 0},
     {"G4ABC IO91 30", 1500, -24, -0.5f, 0, 0},
     {"DL1ABC JO62 27", 1530, -26, 1.0f, 0, 0},
     {"VK2ABC QF56 33", 1560, -22, 0.2f, 0, 0},
     {"W1ABC FN31 40", 1590, -18, 0.0f, 0, 0}},
    {{"OK1ABC JO70 20", 1420, -20, 0.0f, 3, 0},
     {"F5ABC JN18 37", 1480, -22, 0.3f, -2, 0},
     {"EA3ABC JN11 23", 1540, -24, 0.0f, 1.5f, 0},
     {"I2ABC JN45 10", 1580, -26, -0.3f, -3.5f, 1}},
    {{"OZ1ABC JO65 37", 1430, -27, 0.0f, 0, 1},
     {"HA5ABC JN97 33", 1460, -28, 0.2f, 0, 1},
     {"YO3ABC KN34 30", 1490, -29, 0.0f, 0, 1},
     {"LY2ABC KO24 23", 1520, -27, 0.5f, 0, 1},
     {"ES1ABC KO29 20", 1550, -28, 0.0f, 0, 1},
     {"OH2ABC KP20 17", 1580, -29, -0.2f, 0, 1}},
};

static uint64_t rng = 0x9E3779B97F4A7C15u;
static double urand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return ((double)(rng >> 11) + 0.5) / 9007199254740992.0;
}
static double gauss(void) { return sqrt(-2.0 * log(urand())) * cos(2.0 * M_PI * urand()); }

static void add(double *x, int n, const sig_t *s)
{
    uint8_t sym[WSPR_SYMBOLS];
    if (!wspr_encode(s->text, sym)) {
        printf("FAIL cannot encode %s\n", s->text);
        exit(1);
    }
    double amp = SIGMA * sqrt(2.0 * 2500.0 / (FS / 2.0)) * pow(10.0, s->snr / 20.0), ph = 2 * M_PI * urand();
    int at = (int)lround((1.0 + s->dt) * FS), len = WSPR_SYMBOLS * 8192;
    for (int i = 0; i < len; i++) {
        double f = s->hz + s->drift * ((double)i / len - 0.5) + ((double)sym[i / 8192] - 1.5) * FS / 8192.0;
        ph += 2 * M_PI * f / FS;
        if (at + i < n) {
            x[at + i] += amp * sin(ph);
        }
    }
}

int main(void)
{
    verbose = getenv("VERBOSE") != NULL;
    cfg.uart_log = verbose;
    int lead = 3 * FS, n = lead + NPER * PERIOD + FS;
    double *x = malloc((size_t)n * sizeof *x);
    uint16_t *adc = malloc((size_t)n * sizeof *adc);
    for (int i = 0; i < n; i++) {
        x[i] = SIGMA * gauss();
    }
    for (int p = 0; p < NPER; p++) {
        for (const sig_t *s = per[p]; s->text; s++) {
            add(x + lead + p * PERIOD, n - lead - p * PERIOD, s);
        }
    }
    for (int i = 0; i < n; i++) {
        long v = lround(2048.0 + x[i]);
        adc[i] = (uint16_t)(v < 0 ? 0 : v > 4095 ? 4095 : v);
    }
    free(x);
    rx_start();
    wspr_rx_start();
    host_stream_set(adc, (uint32_t)n);
    host_stream_wait();
    int fails = 0, weak = 0, nweak = 0;
    for (int p = 0; p < NPER; p++) {
        int got = 0, nsig = 0;
        for (const sig_t *s = per[p]; s->text; s++) {
            nsig++;
            wspr_msg_t m, *hit = NULL;
            for (uint32_t i = 0; i < wspr_msg_count(); i++) {
                if (wspr_msg_get(i, &m) && m.period == P0 + p && !strcmp(m.text, s->text)) {
                    hit = &m;
                    break;
                }
            }
            if (p == 2) {
                nweak++;
                weak += hit != NULL;
            }
            if (!hit) {
                if (!s->opt) {
                    printf("FAIL period %d: lost \"%s\" at %+.0f dB\n", p, s->text, (double)s->snr);
                    fails++;
                }
                continue;
            }
            got++;
            float dhz = (float)hit->hz - s->hz, ddt = hit->dt10 / 10.0f - s->dt, dsnr = (float)hit->snr - s->snr;
            if (fabsf(dhz) > 2.0f || fabsf(ddt) > 0.4f || fabsf(dsnr) > 3.0f) {
                printf("FAIL period %d: \"%s\" %u Hz %+.1f s %+d dB, sent %.0f Hz %+.1f s %+.0f dB\n", p, s->text,
                       hit->hz, hit->dt10 / 10.0, hit->snr, (double)s->hz, (double)s->dt, (double)s->snr);
                fails++;
            }
        }
        printf("  period %d  %d/%d decoded\n", p, got, nsig);
    }
    for (uint32_t i = 0; i < wspr_msg_count(); i++) {
        wspr_msg_t m;
        if (!wspr_msg_get(i, &m)) {
            continue;
        }
        bool known = false;
        for (int p = 0; p < NPER; p++) {
            for (const sig_t *s = per[p]; s->text; s++) {
                known |= m.period == P0 + p && !strcmp(m.text, s->text);
            }
        }
        if (!known) {
            printf("FAIL false decode period %ld \"%s\"\n", (long)(m.period - P0), m.text);
            fails++;
        }
    }
    printf("  weak -27..-29 dB %d/%d decoded\n", weak, nweak);
    printf("wsprrx: %s\n", fails ? "FAILED" : "ok");
    fflush(stdout);
    _exit(fails ? 1 : 0);
}
