/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The radio's GPS module: NMEA in on USART3 (PB11, 9600 baud), power on PA8 (low = on). Nothing is sent to it: its
 * TX line (PB10) stays low, as the original firmware holds it while transmitting.
 *
 * The sentences are checked and read in the UART interrupt (RMC: time, date, status, position; GGA: satellites),
 * so no task and no buffer beyond one line. The module sends a burst of sentences once a second, starting a little
 * after the second; there is no pulse-per-second line, so the clock is taken from the start of the burst (within a
 * few tenths of a second; Follow signals does the rest). */
#include "gps.h"

#include "app.h"
#include "at32f403a_407.h"
#include "board.h"
#include "radio.h"
#include "FreeRTOS.h"
#include "task.h"

#include <string.h>

const char *const gps_mode_names[GPS_MODES] = {"off", "time", "time+locator"};

#define GPS_IRQ_PRIO 6u
#define LINE_MAX     82u
#define BURST_GAP_MS 300u  /* quiet before a burst */
#define GPS_LAG_MS   0     /* the burst's start after the second (unmeasured) */
#define RESET_MS     500   /* the clock is corrected when it is further off than this */
#define GRID_SAVE_MS (10u * 60u * 1000u)

/* ---- interrupt side ---- */
static char line[LINE_MAX + 1];
static uint8_t len;
static uint32_t last_byte, burst_tick, cur_burst;
static volatile struct {
    uint32_t seq;     /* +1 per RMC with a fix */
    uint32_t tick;    /* its burst's start */
    uint32_t tod_ms;  /* time of day */
    uint32_t date;    /* ddmmyy */
    int32_t lat, lon; /* minutes x 10000, north and east positive */
    uint32_t heard;   /* tick of the last good sentence */
    uint32_t fixed;   /* tick of the last fix */
    uint8_t sats;
} g;

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* Field i (0: the sentence name) of a checked line; NULL if missing. Fields end at ',' or '*'. */
static const char *field(int i)
{
    const char *p = line;
    while (i > 0 && *p && *p != '*') {
        if (*p++ == ',') {
            i--;
        }
    }
    return i == 0 ? p : NULL;
}

static bool digits(const char *p, int n, uint32_t *v)
{
    uint32_t x = 0;
    for (int i = 0; i < n; i++) {
        if (p[i] < '0' || p[i] > '9') {
            return false;
        }
        x = x * 10u + (uint32_t)(p[i] - '0');
    }
    *v = x;
    return true;
}

/* "ddmm.mmmm" (dd: deg digits) -> minutes x 10000 */
static bool coord(const char *p, int deg, int32_t *out)
{
    uint32_t d, m;
    if (!p || !digits(p, deg, &d) || !digits(p + deg, 2, &m) || m > 59u || d > (deg == 2 ? 90u : 180u)) {
        return false;
    }
    p += deg + 2;
    uint32_t f = 0, scale = 10000u;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (scale > 1u) {
                scale /= 10u;
                f += (uint32_t)(*p - '0') * scale;
            }
            p++;
        }
    }
    *out = (int32_t)((d * 60u + m) * 10000u + f);
    return true;
}

static void sentence(void)
{
    /* "$..*hh" checked; line holds what is between '$' and '*' and the checksum */
    char *star = strchr(line, '*');
    if (!star || hexv(star[1]) < 0 || hexv(star[2]) < 0) {
        return;
    }
    uint8_t x = 0;
    for (const char *p = line; p < star; p++) {
        x ^= (uint8_t)*p;
    }
    if (x != (uint8_t)(hexv(star[1]) << 4 | hexv(star[2])) || star - line < 6) {
        return;
    }
    uint32_t now = xTaskGetTickCountFromISR();
    g.heard = now;
    const char *t = line + 2; /* after the talker ("GP", "GN", "BD"...) */
    if (!strncmp(t, "GGA,", 4)) {
        uint32_t s;
        const char *f = field(7);
        if (f && digits(f, f[1] >= '0' && f[1] <= '9' ? 2 : 1, &s)) {
            g.sats = (uint8_t)s;
        }
        return;
    }
    if (strncmp(t, "RMC,", 4) != 0) {
        return;
    }
    const char *ft = field(1), *fs = field(2), *fd = field(9), *ns = field(4), *ew = field(6);
    uint32_t hh, mm, ss, ms = 0, date;
    if (!ft || !fs || !fd || *fs != 'A' || !digits(ft, 2, &hh) || !digits(ft + 2, 2, &mm) || !digits(ft + 4, 2, &ss) ||
        !digits(fd, 6, &date) || hh > 23u || mm > 59u || ss > 60u) {
        return;
    }
    if (ft[6] == '.') {
        uint32_t d;
        if (digits(ft + 7, 1, &d)) {
            ms = d * 100u;
        }
    }
    int32_t lat, lon;
    if (!coord(field(3), 2, &lat) || !coord(field(5), 3, &lon) || !ns || !ew || (*ns != 'N' && *ns != 'S') ||
        (*ew != 'E' && *ew != 'W')) {
        return;
    }
    g.tick = cur_burst;
    g.tod_ms = ((hh * 60u + mm) * 60u + ss) * 1000u + ms;
    g.date = date;
    g.lat = *ns == 'S' ? -lat : lat;
    g.lon = *ew == 'W' ? -lon : lon;
    g.fixed = now;
    g.seq++;
}

void USART3_IRQHandler(void)
{
    if (usart_flag_get(USART3, USART_ROERR_FLAG) == SET) {
        (void)usart_data_receive(USART3);
        len = 0;
    }
    while (usart_flag_get(USART3, USART_RDBF_FLAG) == SET) {
        char c = (char)usart_data_receive(USART3);
        uint32_t now = xTaskGetTickCountFromISR();
        if (c == '$') {
            if (now - last_byte > pdMS_TO_TICKS(BURST_GAP_MS)) {
                burst_tick = now;
            }
            cur_burst = burst_tick;
            len = 0;
            line[0] = 0;
        } else if (c == '\r' || c == '\n') {
            if (len) {
                line[len] = 0;
                sentence();
                len = 0;
            }
        } else if (len < LINE_MAX) {
            line[len++] = c;
        } else {
            len = 0; /* too long: not NMEA */
        }
        last_byte = now;
    }
}

/* ---- task side ---- */
static bool powered;
static uint32_t seen_seq, sets, last_save;
static int32_t last_corr;
static bool clock_done; /* set once since the module came on */

static void power(bool on)
{
    if (on == powered) {
        return;
    }
    powered = on;
    if (on) {
        crm_periph_clock_enable(CRM_USART3_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
        pin_input_pullup(PIN(GPIOB, 11));
        usart_init(USART3, 9600, USART_DATA_8BITS, USART_STOP_1_BIT);
        usart_receiver_enable(USART3, TRUE);
        usart_interrupt_enable(USART3, USART_RDBF_INT, TRUE);
        usart_enable(USART3, TRUE);
        nvic_irq_enable(USART3_IRQn, GPS_IRQ_PRIO, 0);
        pin_output(PIN_GPS_PWR_N, false);
        clock_done = false;
    } else {
        pin_output(PIN_GPS_PWR_N, true);
        nvic_irq_disable(USART3_IRQn);
        usart_enable(USART3, FALSE);
        pin_input_float(PIN(GPIOB, 11)); /* no pull-up into the unpowered module */
        g.heard = g.fixed = 0;
        g.sats = 0;
    }
}

/* days since 1970-01-01 of a civil date (Gregorian) */
static int32_t days_civil(int y, int m, int d)
{
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* 6-character locator of a position in minutes x 10000 */
static void locator(int32_t lat, int32_t lon, char out[7])
{
    const int32_t D = 600000; /* one degree */
    int32_t x = lon + 180 * D, y = lat + 90 * D;
    x = x < 0 ? 0 : x >= 360 * D ? 360 * D - 1 : x;
    y = y < 0 ? 0 : y >= 180 * D ? 180 * D - 1 : y;
    out[0] = (char)('A' + x / (20 * D));
    out[1] = (char)('A' + y / (10 * D));
    out[2] = (char)('0' + x % (20 * D) / (2 * D));
    out[3] = (char)('0' + y % (10 * D) / D);
    out[4] = (char)('a' + x % (2 * D) / 50000);  /* 5 minutes */
    out[5] = (char)('a' + y % D / 25000);        /* 2.5 minutes */
    out[6] = 0;
}

static bool fresh(uint32_t tick, uint32_t now) { return tick && now - tick < pdMS_TO_TICKS(3000); }

void gps_poll(void)
{
    power(cfg.gps != GPS_OFF && cfg.gps < GPS_MODES);
    if (!powered) {
        return;
    }
    taskENTER_CRITICAL();
    uint32_t seq = g.seq, tick = g.tick, tod = g.tod_ms, date = g.date;
    int32_t lat = g.lat, lon = g.lon;
    taskEXIT_CRITICAL();
    if (seq == seen_seq) {
        return;
    }
    seen_seq = seq;
    /* the clock */
    int dd = (int)(date / 10000u), mo = (int)(date / 100u % 100u), yy = (int)(date % 100u);
    /* yy < 25: a module that lost its almanac or has the week-number rollover (2006...): not a date to trust */
    if (dd >= 1 && dd <= 31 && mo >= 1 && mo <= 12 && yy >= 25) {
        uint64_t ms = (uint64_t)days_civil(2000 + yy, mo, dd) * 86400000ull + tod + GPS_LAG_MS;
        int64_t diff = (int64_t)ms - (int64_t)utc_at_tick(tick);
        if (!clock_done || !utc_valid() || diff > RESET_MS || diff < -RESET_MS) {
            utc_set_at(ms, tick, UTC_SRC_GPS);
            clock_done = true;
            sets++;
            last_corr = (int32_t)(diff > INT32_MAX ? INT32_MAX : diff < INT32_MIN ? INT32_MIN : diff);
        }
    }
    /* the locator: the user's length (4 or 6); saved when the 4-character square changes, at most every 10 min */
    if (cfg.gps == GPS_TIME_GRID) {
        char loc[7];
        locator(lat, lon, loc);
        size_t n = strlen(cfg.grid) >= 6u ? 6u : 4u;
        if (strncmp(cfg.grid, loc, n) != 0 || strlen(cfg.grid) != n) {
            bool square = strncmp(cfg.grid, loc, 4) != 0;
            taskENTER_CRITICAL(); /* the radio and decode tasks read it for messages */
            memcpy(cfg.grid, loc, n);
            cfg.grid[n] = 0;
            taskEXIT_CRITICAL();
            uint32_t now = xTaskGetTickCount();
            if (square && !radio_busy() && (last_save == 0 || now - last_save >= pdMS_TO_TICKS(GRID_SAVE_MS))) {
                settings_save();
                last_save = now;
            }
        }
    }
}

gps_status_t gps_status(void)
{
    gps_status_t s = {0};
    uint32_t now = xTaskGetTickCount();
    taskENTER_CRITICAL();
    s.on = powered;
    s.heard = powered && fresh(g.heard, now);
    s.fix = powered && fresh(g.fixed, now);
    s.sats = g.sats;
    int32_t lat = g.lat, lon = g.lon;
    bool any = g.seq != 0;
    taskEXIT_CRITICAL();
    if (any) {
        locator(lat, lon, s.grid);
    }
    s.sets = sets;
    s.last_ms = last_corr;
    return s;
}
