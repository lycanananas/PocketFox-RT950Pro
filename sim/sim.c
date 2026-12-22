/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* UI simulator: builds the real src/ui/ui.c on a PC against a made-up band and writes every screen as an image.
 *
 *     sim/build.sh            (images go to docs/img/screens)
 *
 * The radio, decoder, QSO sequencer and clock are stand-ins below; the drawing code is the firmware's own. */
#include "../src/ui/ui.c"
#include "../src/ui/ui_wspr.c"
#include "../src/ui/ui_fm.c"
#include "../src/ui/ui_hfrx.c"
#include "../src/ui/numentry.c"
#include "../src/ui/textedit.c"
#include "../src/services/qlog/qlogfmt.c"
#include "../src/radio/bandplan.c"
#include "../src/core/apps.c"
#include "../src/core/appops.c"
#include "../src/core/setdesc.c"
#include "../src/core/freq.c"
#include "../src/apps/ftx/ftxapp.c"
#include "../src/apps/wspr/wsprapp.c"
#include "../src/apps/cw/cwapp.c"
#include "../src/apps/fm/fmapp.c"
#include "../src/apps/fm/fmvfo.c"
#include "../src/apps/hfrx/hfrxapp.c"
#include "../src/radio/hfrx.c"
#include "../src/radio/tuning.c"
#include "../src/apps/fm/fmtone.c"
#include "../src/core/civil.c"

#include <ctype.h>
#include <stdio.h>

uint32_t sim_ms;

#include "lcdsim.h"

/* ---- settings, bands, clock ---- */
settings_t cfg = {.call = "SP9ABC", .grid = "JO90", .band = 3, .power = PWR_HIGH, .tx_hz = 0, .cq_type = 0, .auto_seq = 1,
                  .cal_auto = 1, .time_auto = 1, .backlight = 100, .bat_volts = 1, .uart_log = 0, .cq_pick = 0, .auto_cq = 1,
                  .tot_min = 6, .qrg_hz = 0, .sidetone = ST_DEFAULT, .gps = 2,
                  .custom_hz = {28180000, 0, 0}, .mode_band = {3, 3, 3}};
const band_t bands[NBANDS] = {{"17m", 18100000}, {"15m", 21074000}, {"12m", 24915000}, {"10m", 28074000},
                              {"160m", 1840000},  {"80m", 3573000},   {"60m", 5357000},   {"40m", 7074000},
                              {"30m", 10136000},  {"20m", 14074000},  {"2m", 144174000},  {"70cm", 432174000}};
bool band_custom(int b) { return b >= BAND_QRG && b < NBAND_SEL; }
static int sim_mode; /* band_set_mode: 10 m's preset per mode, enough for the screens */
uint32_t band_dial(int b)
{
    if (b == 3 && sim_mode != BAND_FT8) {
        return sim_mode == BAND_FT4 ? 28180000u : 28124600u;
    }
    return b == BAND_QRG ? cfg.qrg_hz : band_custom(b) ? cfg.custom_hz[b - BAND_QRG - 1] : bands[b].dial;
}
int band_step(int b, int d)
{
    static const uint8_t order[NBAND_SEL] = {4, 5, 6, 7, 8, 9, 0, 1, 2, 3, 10, 11, BAND_QRG, BAND_QRG + 1, BAND_QRG + 2,
                                             BAND_QRG + 3};
    int i = 0;
    while (i < NBAND_SEL - 1 && order[i] != b) {
        i++;
    }
    for (int k = 0; k < NBAND_SEL; k++) {
        i = ((i + (d < 0 ? -1 : 1)) % NBAND_SEL + NBAND_SEL) % NBAND_SEL;
        if (band_dial(order[i])) {
            return order[i];
        }
    }
    return b;
}
const char *const cq_names[CQ_TYPES] = {"CQ", "CQ DX", "CQ POTA", "CQ TEST"};
const char *const pick_names[PICK_TYPES] = {"best", "farthest", "strongest", "first"};
const char *const power_names[PWR_LEVELS] = {"Low", "Medium", "High"};
bandcal_t bandcal[NBAND_SEL] = {{0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}, {48000, 0, 12, 1, 43200}, {55375, 0, -122, 1, 45120}};
static const uint64_t T0 = 1796990096000ull; /* 12:34:56 UTC */

const char *band_name(int b)
{
    static const char *const custom[NCUSTOM] = {"Custom 1", "Custom 2", "Custom 3", "Custom 4"};
    return band_custom(b) ? custom[b - BAND_QRG] : bands[b].name;
}
bool band_tx_ok(int b) { return !band_custom(b) || (band_dial(b) >= 28000000 && band_dial(b) < 29700000); }
bool dial_tx_ok(uint32_t d) { return d >= 28000000u && d < 29700000u; }
int settings_region(void) { return cfg.region < REGIONS ? cfg.region : REGION_1; }
const char *const cw_filter_names[CWF_TYPES] = {"500 Hz", "1.0 kHz", "1.2 kHz", "2.2 kHz", "3.0 kHz"};
const char *const cw_keyer_names[CWK_TYPES] = {"Off", "Iambic B", "Iambic A", "Straight", "Ultimatic", "Bug"};
const uint16_t tx_tot_s[TX_TOTS] = {30, 60, 120, 180, 300, 600};
int tx_tot_index(uint8_t v, int dflt) { return v >= 1u && v <= TX_TOTS ? v - 1 : dflt; }
unsigned light_pct(void) { return cfg.backlight >= 10u && cfg.backlight <= 100u ? cfg.backlight : 100u; }
/* the CW app: its decoder and calibration */
static const char *cwrx_sim = "";
void cwrx_start(void) {}
void cwrx_stop(void) {}
void cwrx_clear(void) {}
int cwrx_text(char *out, int n, uint32_t *count)
{
    snprintf(out, (size_t)n + 1u, "%s", cwrx_sim);
    *count = (uint32_t)strlen(out);
    return (int)strlen(out);
}
int cwrx_wpm(void) { return cwrx_sim[0] ? 22 : 0; }
static int32_t cw_fix_sim;
void radio_cw_calibrate(void) {}
bool radio_cw_fix(int32_t *hz) { *hz = cw_fix_sim; return cw_fix_sim != 0; }
void cwtx_speed(int wpm, int weight) { (void)wpm; (void)weight; }
void radio_halt(void) {}
static fm_stat_t fm_sim = {.dbm = {-93, -127}, .open = {true, false}, .ant = {true, true}, .heard = 0};
void fm_changed(void) {}
void fm_ptt(bool down) { (void)down; }
void fm_ptt_key(bool down) { (void)down; }
void fm_monitor(bool on) { (void)on; }
void fm_vfo_default(int v) { (void)v; }
fm_stat_t fm_stat(void) { return fm_sim; }
bool fmmem_get(int band, int i, fm_mem_t *m)
{
    if (band == FMB_70CM && i == 4) {
        *m = (fm_mem_t){439100000u, -7600000, FM_DCS | 023, 9, 0, 0, 5, 0, "RPT1"};
        return true;
    }
    return false;
}
int fmmem_next(int band, int i, int d) { (void)i; (void)d; return band == FMB_70CM ? 4 : -1; }
bool fmmem_put(int band, int i, const fm_mem_t *m) { (void)band; (void)i; (void)m; return true; }
int cw_pitch_hz(void) { return cfg.cw_pitch10 ? cfg.cw_pitch10 * 10 : CW_PITCH_DEFAULT; }
int cw_filter_hz(void)
{
    static const int w[CWF_TYPES] = {500, 1000, 1200, 2200, 3000};
    return w[cfg.cw_filter < CWF_TYPES ? cfg.cw_filter : 0];
}
bool settings_save(void) { return true; }
uint64_t utc_ms(void) { return T0 + sim_ms; }
bool utc_valid(void) { return true; }
bool utc_date_known(void) { return true; }
void utc_set_manual(uint64_t ms) { (void)ms; }
const char *utc_source_name(void) { return "signals"; }
int32_t utc_slot(void) { return (int32_t)(utc_ms() / RX_SLOT_MS); }
void utc_hms(uint64_t ms, char out[9])
{
    uint32_t s = (uint32_t)(ms / 1000u % 86400u);
    snprintf(out, 9, "%02u:%02u:%02u", s / 3600u, s / 60u % 60u, s % 60u);
}
bool locator_norm(char *g) /* the sim types only valid ones */
{
    size_t n = strlen(g);
    for (size_t i = 0; i < n; i++) {
        g[i] = (char)toupper((unsigned char)g[i]);
    }
    return n == 4 || n == 6;
}
bool grid_dist(const char *a, const char *b, int *km, int *az)
{
    if (strlen(a) < 4 || strlen(b) < 4) {
        return false;
    }
    double la1 = (a[1] - 'A') * 10 + (a[3] - '0') + 0.5 - 90, lo1 = (a[0] - 'A') * 20 + (a[2] - '0') * 2 + 1 - 180;
    double la2 = (b[1] - 'A') * 10 + (b[3] - '0') + 0.5 - 90, lo2 = (b[0] - 'A') * 20 + (b[2] - '0') * 2 + 1 - 180;
    double r = M_PI / 180, p1 = la1 * r, p2 = la2 * r, dl = (lo2 - lo1) * r;
    double d = acos(sin(p1) * sin(p2) + cos(p1) * cos(p2) * cos(dl));
    double t = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl));
    *km = (int)(d * 6371);
    *az = ((int)(t / r) + 360) % 360;
    return true;
}
void console_printf(const char *fmt, ...) { (void)fmt; }
uint16_t battery_mv(void) { return 8040; }
uint16_t battery_read_mv(void) { return 8040; }
uint8_t battery_pct(uint16_t mv) { return mv <= 6800 ? 0 : mv >= 8300 ? 100 : (uint8_t)((mv - 6800) / 15); }
/* the QSO log: 37 made-up QSOs, oldest first (neutral calls) */
uint32_t qlog_count(void) { return 37; }
uint32_t qlog_last_seq(void) { return 37; }
bool qlog_get(uint32_t i, qlog_rec_t *r)
{
    static const char *const calls[] = {"OZ1ABC", "DL1ABC", "G4ABC", "EA8ABC", "PA1ABC", "LZ1ABC", "OK1ABC",
                                        "ZL1ABC", "F5ABC",  "M0ABC", "PJ4/SP9ABC", "JA1ABC"};
    static const char *const grids[] = {"JO55", "JO50", "IO91", "IL18", "JO22", "KN22", "JN79", "RF73", "JN18",
                                        "IO93", "FK52", "PM95"};
    if (i >= 37u) {
        return false;
    }
    memset(r, 0, sizeof *r);
    r->seq = i + 1u;
    r->t_on = (uint32_t)(T0 / 1000u) - (36u - i) * 1260u;
    r->t_off = r->t_on + 75u;
    r->flags = QLOG_F_TIME | QLOG_F_RCVD;
    r->dial = i % 3u ? 28074000u : 24915000u;
    r->tx_hz = (uint16_t)(1000u + i * 37u % 1200u);
    r->rst_sent = (int8_t)(-20 + (int)(i * 7u % 25u));
    r->rst_rcvd = (int8_t)(-18 + (int)(i * 5u % 22u));
    snprintf(r->call, sizeof r->call, "%s", calls[i % 12u]);
    snprintf(r->grid, sizeof r->grid, "%s", grids[i % 12u]);
    snprintf(r->my_call, sizeof r->my_call, "SP9ABC");
    memcpy(r->my_grid, "JO90", 4);
    return true;
}
bool qlog_clear(void) { return true; }
bool qlog_delete(uint32_t seq) { (void)seq; return true; }
bool qlog_add(qlog_rec_t *r) { r->seq = 38; return true; }
bool keys_get(key_ev_t *e, uint32_t t) { (void)e; (void)t; return false; }

/* ---- radio ---- */
static radio_status_t rs_now = {.state = RS_RX, .cal_hz = {-121, -122, -122}, .rssi = 18};
radio_status_t radio_status(void) { return rs_now; }
static hfrx_t hf_sim = {14195000, HFRX_USB, 2};
static radio_mode_t mode_sim;
void radio_mode(radio_mode_t m) { mode_sim = m; }
radio_mode_t radio_mode_get(void) { return mode_sim; }
bool radio_hfrx_on(void) { return mode_sim == RM_HF; }
bool radio_band_pending(void) { return false; }
bool radio_busy(void) { return false; }
const char *key_name(key_id_t k) { (void)k; return "?"; }
bool radio_hfrx_set(const hfrx_t *h)
{
    hf_sim = *h;
    return true;
}
hfrx_t radio_hfrx_get(void) { return hf_sim; }
void radio_cw_rx_changed(void) {}
int radio_hfrx_err(void) { return 0; }
bool cwtx_send(const char *t) { (void)t; return true; }
void cwtx_get(int *wpm, int *weight, bool *busy, const char **err)
{
    *wpm = 20;
    *weight = 50;
    *busy = false;
    *err = NULL;
}
void radio_set_band(int b) { cfg.band = (uint8_t)b; }
bool radio_set_custom(int i, uint32_t hz, bool use)
{
    if (!hz && (i == 0 || cfg.band == BAND_QRG + i)) {
        return false;
    }
    if (i == 0) {
        cfg.qrg_hz = hz;
    } else {
        cfg.custom_hz[i - 1] = hz;
    }
    if (use && hz) {
        cfg.band = (uint8_t)(BAND_QRG + i);
    }
    return true;
}
void radio_set_qrg(uint32_t hz) { radio_set_custom(0, hz, true); }
void radio_calibrate(void) {}
bool radio_cal_here(int band) { return band >= 0 && band < NBAND_SEL && bandcal[band].valid; }
static int32_t tune_ms = -1;
void radio_tune(bool on) { tune_ms = on ? 30000 : -1; }
int32_t radio_tune_left_ms(void) { return tune_ms; }
bool radio_tx_pending(void) { return false; }
uint32_t ftxradio_tx_wait_ms(int parity)
{
    uint64_t now = utc_ms();
    int32_t slot = (int32_t)(now / RX_SLOT_MS);
    if ((slot & 1) == parity && now % RX_SLOT_MS < 11000u) {
        return 0;
    }
    int32_t next = slot + 1 + (((slot + 1) & 1) != parity);
    return (uint32_t)((uint64_t)next * RX_SLOT_MS + 500u - now);
}

/* ---- decoder ---- */
static rx_msg_t msgs[RX_MSGS];
static uint32_t nmsgs;
static void msg(int32_t slot, int snr, int dt10, int hz, const char *t, uint8_t fl)
{
    rx_msg_t *m = &msgs[nmsgs++];
    m->slot = slot;
    m->snr = (int8_t)snr;
    m->dt10 = (int8_t)dt10;
    m->hz = (uint16_t)hz;
    m->score = 40;
    snprintf(m->text, sizeof m->text, "%s", t);
    m->flags = fl;
    if (!strncmp(t, "CQ ", 3)) {
        m->flags |= MSG_CQ;
    }
    if (!strncmp(t, cfg.call, strlen(cfg.call)) && t[strlen(cfg.call)] == ' ') {
        m->flags |= MSG_TOME;
    }
}
uint32_t rx_msg_count(void) { return nmsgs; }
bool rx_msg_get(uint32_t seq, rx_msg_t *out)
{
    if (seq >= nmsgs) {
        return false;
    }
    *out = msgs[seq];
    return true;
}
rx_stat_t rx_stats(void)
{
    rx_stat_t s = {.slots = 412, .last_slot = utc_slot() - 1, .last_dec = 11, .last_cands = 26, .last_ms = 910,
                   .dt_med_ms = 120, .adc_rms = 224, .peak_db = -37};
    return s;
}
uint16_t rx_free_hz(int parity) { return parity ? 1675 : 1325; }
uint32_t rx_wf_count(void) { return 4000; }
uint32_t rx_slot_ms(void) { return 15000u; }
bool rx_ft4(void) { return false; }
void rx_set_ft4(bool on) { (void)on; }
void band_set_mode(int m) { sim_mode = m; }
static bool wspr_sim_on;
void wspr_rx_start(void) { wspr_sim_on = true; }
void wspr_rx_stop(void) { wspr_sim_on = false; }
bool wspr_rx_on(void) { return wspr_sim_on; }
static const wspr_msg_t wspr_sim[] = {
    {0, -21, 3, 0, 1462, "K1ABC FN42 37"}, {0, -14, -1, 1, 1531, "SP9ABC KO02 23"},
    {1, -26, 2, -1, 1497, "W1ABC FN31 33"}, {1, -8, 0, 0, 1588, "DL1ABC JO62 30"},
    {2, -18, 1, 0, 1420, "G4ABC IO91 37"}, {2, -24, 4, 2, 1544, "<PJ4/K1ABC> FK52"},
};
uint32_t wspr_msg_count(void) { return 6; }
bool wspr_msg_get(uint32_t seq, wspr_msg_t *out)
{
    if (seq >= 6u) {
        return false;
    }
    *out = wspr_sim[seq];
    out->period += (int32_t)(utc_ms() / WSPR_PERIOD_MS) - 3;
    return true;
}
/* WSPR's waterfall: noise and three slow signals at 1462, 1531, 1588 Hz */
uint16_t wspr_wf_rows(void) { return 200; }
bool wspr_wf_row(uint32_t r, uint8_t *out, int n)
{
    static const int sig_hz[3] = {1462, 1531, 1588}, sig_db[3] = {10, 16, 22};
    for (int c = 0; c < n; c++) {
        uint32_t h = (uint32_t)(r * 7919u + (uint32_t)c * 104729u) * 2654435761u;
        int v = (int)((h >> 24) % 10u);
        int hz = 1390 + c * 220 / n;
        for (int k = 0; k < 3; k++) {
            int f = sig_hz[k] + (int)((r / 2u) % 4u) * 1 - 2; /* 4-FSK, 1.46 Hz apart */
            if (hz >= f - 1 && hz <= f + 1) {
                v += sig_db[k] * 2;
            }
        }
        out[c] = (uint8_t)v;
    }
    return r < 200u;
}
void rx_wf_floor_band(uint16_t lo_hz, uint16_t hi_hz) { (void)lo_hz; (void)hi_hz; }
wspr_stat_t wspr_stats(void)
{
    int32_t p = (int32_t)(utc_ms() / WSPR_PERIOD_MS);
    return (wspr_stat_t){.period = p, .rows = 120, .last_period = p - 1, .last_dec = 2, .last_cands = 9, .last_ms = 2140};
}
const char *const gps_mode_names[GPS_MODES] = {"off", "time", "time+locator"};
gps_status_t gps_status(void) { return (gps_status_t){.on = true, .heard = true, .fix = true, .sats = 9, .grid = "JO90ab"}; }
void gps_poll(void) {}
bool rx_wf_line(uint32_t n, uint8_t out[RX_WF_CH])
{
    /* noise plus the traces of the last two slots' messages; 160 ms lines, the newest is n = count - 1 */
    uint32_t age = 4000u - 1u - n;
    uint32_t seed = n * 2654435761u;
    for (uint32_t c = 0; c < RX_WF_CH; c++) {
        seed = seed * 1103515245u + 12345u;
        out[c] = (uint8_t)(1 + (seed >> 28) % 3);
    }
    int32_t ms_ago = (int32_t)(age * 160u);
    int32_t pos = (int32_t)(utc_ms() % RX_SLOT_MS);
    for (uint32_t i = 0; i < nmsgs; i++) {
        int32_t start_ago = pos + (int32_t)(utc_slot() - msgs[i].slot) * (int32_t)RX_SLOT_MS - 500 - msgs[i].dt10 * 100;
        if (ms_ago <= start_ago && ms_ago >= start_ago - 12640) {
            int tone = (int)((uint32_t)(n * 7u + i * 13u) % 8u);
            int c = (msgs[i].hz + tone * 6 - (int)RX_HZ_MIN) / 25;
            if (c >= 0 && c < (int)RX_WF_CH) {
                int v = 8 + (msgs[i].snr + 20) / 4;
                out[c] = (uint8_t)(v < 3 ? 3 : v > 15 ? 15 : v);
            }
        }
    }
    return true;
}

/* ---- QSO sequencer ---- */
static qso_t q_now;
qso_t qso_get(void) { return q_now; }
void qso_call_cq(void) {}
bool qso_reply(const rx_msg_t *m) { (void)m; return true; }
void qso_pick(uint8_t s) { q_now.step = s; }
void qso_set_tx(bool on) { q_now.tx_enabled = on; }
void qso_toggle_tx(void) { q_now.tx_enabled = !q_now.tx_enabled; }
void qso_halt(void) { q_now.tx_enabled = false; }
void qso_set_hz(uint16_t hz) { q_now.hz = hz; }
bool qso_set_parity(int parity) { q_now.parity = (uint8_t)parity; return true; }
int32_t qso_tot_left_s(void) { return q_now.tx_enabled ? 287 : -1; }
void qso_text(uint8_t step, char out[36])
{
    switch (step) {
    case 1: snprintf(out, 36, "%s %s %s", q_now.dx, cfg.call, cfg.grid); break;
    case 2: snprintf(out, 36, "%s %s %+03d", q_now.dx, cfg.call, q_now.rpt_sent); break;
    case 3: snprintf(out, 36, "%s %s R%+03d", q_now.dx, cfg.call, q_now.rpt_sent); break;
    case 4: snprintf(out, 36, "%s %s RR73", q_now.dx, cfg.call); break;
    case 5: snprintf(out, 36, "%s %s 73", q_now.dx, cfg.call); break;
    default: snprintf(out, 36, "CQ %s %s", cfg.call, cfg.grid); break;
    }
}

/* ---- the band ---- */
static void band_scene(void)
{
    int32_t s = utc_slot();
    msg(s - 3, -8, 1, 418, "CQ LZ1ABC KN22", 0);
    msg(s - 3, -15, 2, 606, "DL2ABC LY1ABC -12", 0);
    msg(s - 3, 2, 0, 806, "I1ABC S51ABC RR73", MSG_RR73);
    msg(s - 3, -14, 1, 1118, "CQ DX SQ2ABC KO04", 0);
    msg(s - 2, 5, -1, 1206, "CQ EU OH1ABC KP20", 0);
    msg(s - 2, -11, 3, 1768, "M0ABC ZL1ABC R-05", 0);
    msg(s - 2, -17, 2, 1925, "CQ POTA EA8ABC IL18", 0);
    msg(s - 2, -9, 1, 2050, "F5ABC G4ABC -09", 0);
    msg(s - 1, -12, 0, 1625, "CQ SP9ABC JO90", MSG_MINE);
    msg(s, -6, 1, 1630, "SP9ABC OZ1ABC JO55", 0);
    msg(s, -19, 4, 742, "SP9ABC DL1ABC JO50", 0);
    msg(s, -3, 0, 2210, "CQ TEST PA1ABC JO22", 0);
    msg(s, -10, 2, 1402, "LZ1ABC OK1ABC JN79", 0);
}

static const char *out_dir = "docs/img/screens";

static void shot(const char *name)
{
    scr_drawn = (screen_t)-1;
    row_invalidate_all();
    draw();
    save(out_dir, name);
}

static void key(key_id_t k)
{
    key_ev_t e = {(uint8_t)k, KE_PRESS, 0};
    on_key(&e);
    e.kind = KE_RELEASE;
    on_key(&e);
}

/* An animated QSO for the docs: frames qso-NN in out_dir/frames, assembled into a GIF by build.sh. */
static int frame_no;
static void frame(void)
{
    char d[200], n[32];
    snprintf(d, sizeof d, "%s/frames", out_dir);
    snprintf(n, sizeof n, "qso-%02d", frame_no++);
    scr_drawn = (screen_t)-1;
    row_invalidate_all();
    draw();
    save(d, n);
}

static void qso_movie(void)
{
    nmsgs = 0;
    q_now = (qso_t){0};
    rs_now.state = RS_RX;
    sim_ms = 60000u * 3u + 11000u;
    int32_t s0 = utc_slot();
    msg(s0, -8, 1, 418, "CQ LZ1ABC KN22", 0);
    msg(s0, 2, 0, 806, "I1ABC S51ABC RR73", MSG_RR73);
    msg(s0, -14, 1, 1118, "CQ DX SQ2ABC KO04", 0);
    go(SC_RX);
    frame();                                         /* listening */
    q_now = (qso_t){.active = true, .tx_enabled = true, .cq = true, .step = 6, .parity = 1, .hz = 1625};
    frame();                                         /* * : CQ armed */
    sim_ms += 4500;                                  /* next slot: we transmit CQ */
    rs_now.state = RS_TX;
    snprintf(rs_now.tx_text, sizeof rs_now.tx_text, "CQ SP9ABC JO90");
    msg(utc_slot(), -12, 0, 1625, "CQ SP9ABC JO90", MSG_MINE);
    sim_ms += 5000;
    frame();
    sim_ms += 6500;                                  /* their slot: two stations answer */
    rs_now.state = RS_RX;
    msg(utc_slot(), -6, 1, 1630, "SP9ABC OZ1ABC JO55", 0);
    msg(utc_slot(), -19, 4, 742, "SP9ABC DL1ABC JO50", 0);
    sim_ms += 8000;
    q_now = (qso_t){.active = true, .tx_enabled = true, .step = 2, .parity = 1, .hz = 1625, .dx = "OZ1ABC",
                    .dx_grid = "JO55", .rpt_sent = -6, .from_cq = true, .callers = 2};
    frame();                                         /* the pick: the farther, stronger one */
    go(SC_QSO);
    frame();
    sim_ms += 7000;                                  /* we send the report */
    rs_now.state = RS_TX;
    snprintf(rs_now.tx_text, sizeof rs_now.tx_text, "OZ1ABC SP9ABC -06");
    msg(utc_slot(), -12, 0, 1625, "OZ1ABC SP9ABC -06", MSG_MINE);
    go(SC_RX);
    frame();
    sim_ms += 15000;                                 /* they confirm */
    rs_now.state = RS_RX;
    msg(utc_slot(), -7, 1, 1630, "SP9ABC OZ1ABC R-09", 0);
    q_now.step = 4;
    q_now.rpt_rcvd = -9;
    q_now.have_rcvd = true;
    frame();
    sim_ms += 15000;                                 /* RR73 */
    rs_now.state = RS_TX;
    snprintf(rs_now.tx_text, sizeof rs_now.tx_text, "OZ1ABC SP9ABC RR73");
    msg(utc_slot(), -12, 0, 1625, "OZ1ABC SP9ABC RR73", MSG_MINE);
    frame();
    sim_ms += 15000;                                 /* 73: logged, back to CQ */
    rs_now.state = RS_RX;
    msg(utc_slot(), -8, 1, 1630, "SP9ABC OZ1ABC 73", MSG_RR73);
    q_now = (qso_t){.active = true, .tx_enabled = true, .cq = true, .step = 6, .parity = 1, .hz = 1625,
                    .last_dx = "OZ1ABC"};
    frame();
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        out_dir = argv[1];
    }
    lcd_init(C_HEAD);
    splash();
    save(out_dir, "splash");

    sim_ms = 9400; /* 9.4 s into the slot */
    band_scene();
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    go(SC_HOME);
    shot("home"); /* at start nothing runs */
    /* FM: A on a 2 m simplex channel, heard; B on a 70 cm repeater from memory 5 */
    cfg.fm.vfo[0] = (fm_vfo_cfg_t){145512500u, 0, 0, 0, FMV_ACTIVE, 5, 3, 0};  /* squelch 3; 12.5 kHz off the MHz grid: the longest frequency */
    cfg.fm.vfo[1] = (fm_vfo_cfg_t){439100000u, -7600000, FM_DCS | 023, 9, FMV_ACTIVE, 5, 1, 0}; /* squelch 1, DCS 023N in */
    ui_run_app(APP_FM);
    fmvfo_load(1, 4); /* memory 5 (sim: fmmem_get stub) */
    go(SC_FM);
    shot("fm");
    cfg.fm.active = 1; /* B selected: its memory's name big */
    shot("fm-b");
    cfg.fm.active = 0;
    key(K_1);
    key(K_4);
    key(K_5);
    key(K_6);
    shot("fm-entry");
    key(K_BACK);
    key(K_STAR); /* store in a memory, then its name typed as on a phone: RPT2 */
    key(K_MENU);
    static const key_id_t nm[] = {K_7, K_7, K_7, K_RIGHT, K_7, K_8, K_2, K_2, K_2, K_2};
    for (size_t i = 0; i < sizeof nm / sizeof nm[0]; i++) {
        key(nm[i]);
    }
    shot("fm-name");
    key(K_BACK);
    key(K_BACK);
    fm_sim.tx = true;
    fm_sim.tx_ms = 4000;
    fm_sim.tx_hz = 145512500u;
    fm_sim.heard = -1;
    fm_sim.open[0] = false;
    shot("fm-tx");
    fm_sim.tx = false;
    menu_goto(ML_FM, 0);
    go(SC_MENU);
    shot("menu-fm");
    menu_goto(ML_FMA, 0);
    shot("menu-fm-vfo");
    toast_text[0] = 0;
    home_sel = 0;
    ui_run_app(APP_FT8);
    home_ask = APP_HFRX; /* switching asks */
    shot("home-switch");
    home_ask = -1;
    /* the HF receiver: FT8 stops while it runs */
    toast_text[0] = 0;
    home_sel = 5;
    cfg.hf_rx = (hfrx_t){14195000, HFRX_USB, 2, 0}; /* where it was left */
    ui_run_app(APP_HFRX);
    rs_now.rssi = 38;
    rs_now.rx_snr = 14;
    go(SC_HFRX);
    shot("hfrx");
    key(K_1);
    key(K_5);
    key(K_4);
    shot("hfrx-entry");
    key(K_BACK);
    go(SC_HOME);
    shot("home-hfrx");
    ui_run_app(APP_CW);
    go(SC_HFRX);
    hf_sim.rit = 120; /* a station 120 Hz up, heard at the pitch */
    cwrx_sim = "CQ CQ DE DL1ABC DL1ABC K SP9ABC DE DL1ABC GM UR 599 TNX FER CALL NAME JOHN QTH BERLIN HW?";
    shot("cw");
    key(K_HASH);
    shot("help-cw");
    key(K_HASH);
    key(K_SIDE2); /* the messages */
    key(K_DOWN);
    shot("cw-messages");
    key(K_BACK);
    cwrx_sim = "";
    hf_sim.rit = 0;
    hfrx_t keep = hf_sim;
    ui_run_app(APP_FT8);
    hf_sim = keep;
    hf_sim.mode = HFRX_USB;
    hf_sim.hz = 14195000;
    rs_now.rssi = 18;
    rs_now.rx_snr = 0;
    home_sel = 0;
    toast_text[0] = 0;

    go(SC_RX);
    shot("rx");
    ui_run_app(APP_FT4); /* the same receive screen: the header names the mode */
    hf_sim = keep;
    shot("rx-ft4");
    ui_run_app(APP_FT8);
    hf_sim = keep;
    hf_sim.mode = HFRX_USB;
    hf_sim.hz = 14195000;

    /* a QSO answering our CQ */
    q_now = (qso_t){.active = true, .tx_enabled = true, .cq = false, .step = 2, .parity = 1, .hz = 1625, .repeats = 1,
                    .dx = "OZ1ABC", .dx_grid = "JO55", .rpt_sent = -6, .from_cq = true, .callers = 2};
    rs_now.state = RS_RX;
    go(SC_QSO);
    shot("qso");

    go(SC_RX);
    key(K_UP);
    key(K_UP);
    key(K_RIGHT);
    shot("detail");

    wf_from = SC_MENU;
    go(SC_WF);
    shot("waterfall");

    go(SC_RX);
    key(K_0);
    shot("rx-cq-only");
    key(K_0);

    menu_goto(ML_MAIN, 0);
    go(SC_MENU);
    shot("menu");
    menu_goto(ML_FT8, 0);
    shot("menu-ft8");
    menu_goto(ML_CW, 0);
    shot("menu-cw");
    menu_goto(ML_CWMSG, 0);
    shot("menu-cw-messages");
    menu_goto(ML_GEN, 0);
    shot("menu-general");
    menu_goto(ML_CUSTOM, 1);
    shot("menu-custom");
    menu_goto(ML_FTRX, 0);
    shot("menu-receiver");

    /* tuning an antenna tuner, from the menu */
    menu_goto(ML_GEN, list_index(menu_gen, (int)sizeof menu_gen, MI_TUNE));
    tune_ms = 21400;
    shot("tune");
    tune_ms = -1;
    menu_goto(ML_MAIN, 0);

    clk_sel = 0;
    clk_edit = -1;
    go(SC_CLOCK);
    shot("clock");
    key(K_MENU);
    key(K_RIGHT);
    key(K_RIGHT);
    key(K_RIGHT);
    key(K_RIGHT);
    key(K_UP);
    shot("clock-set");
    clk_edit = -1;

    go(SC_STATUS);
    shot("status");

    go(SC_RX);
    key(K_HASH);
    shot("help");
    key(K_HASH);

    go(SC_ABOUT);
    shot("about");

    /* QSO log (Home, 7): the list, one QSO, deleting */
    log_open(SC_HOME);
    shot("log");
    key(K_DOWN);
    key(K_MENU);
    shot("log-qso");
    key(K_STAR);
    shot("log-delete-one");
    key(K_BACK);
    key(K_BACK);
    key(K_STAR);
    shot("log-delete");
    key(K_BACK);
    /* a QSO by hand (0): the call typed as on a phone, DL1ABC, then the mode */
    key(K_0);
    key(K_MENU);
    static const key_id_t lc[] = {K_3, K_5, K_5, K_5, K_1, K_2, K_RIGHT, K_2, K_2, K_RIGHT, K_2, K_2, K_2};
    for (size_t i = 0; i < sizeof lc / sizeof lc[0]; i++) {
        key(lc[i]);
    }
    shot("log-add-typing");
    key(K_MENU);
    key(K_DOWN);
    while (la_mode != QLOG_CW) {
        key(K_RIGHT);
    }
    shot("log-add");
    key(K_BACK);
    menu_goto(ML_MAIN, 0);

    rs_now.state = RS_TX;
    rs_now.tx_slot = utc_slot();
    snprintf(rs_now.tx_text, sizeof rs_now.tx_text, "OZ1ABC SP9ABC -06");
    go(SC_RX);
    shot("rx-tx");

    /* the TX line's 2 s in every 6 that say how to stop: on any screen (here the menu), and for a waiting message */
    while ((utc_ms() / 2000u) % 3u != 0u) {
        sim_ms += 500;
    }
    menu_goto(ML_MAIN, 0);
    go(SC_MENU);
    shot("tx-stop");
    rs_now.state = RS_RX;
    sim_ms += 30000; /* a slot of theirs: our message waits for the next one */
    while ((utc_ms() / 2000u) % 3u != 0u) {
        sim_ms += 500;
    }
    go(SC_RX);
    shot("tx-cancel");
    qso_movie();
    return 0;
}
