/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* PocketFox-RT950Pro: shared state (settings, bands, UTC) and the task layout. */
#ifndef APP_H
#define APP_H
#include <stdbool.h>
#include <stdint.h>

#define FW_NAME    "PocketFox-RT950Pro"
#include "hfrx.h"
#include "version.h" /* FW_VERSION "0.9.0-<commit>[-dirty]", FW_VERSION_BASE (generated) */

/* Task priorities (configMAX_PRIORITIES 5) */
#define PRIO_GUARD  4
#define PRIO_RADIO  3 /* TX symbols every 2 ms, calibration, tuning */
#define PRIO_AUDIO  3 /* one 40 ms chunk at a time */
#define PRIO_DECODE 2 /* above the screen: the decoder gets the CPU at the end of each slot (radio, audio first) */
#define PRIO_UI     1
#define PRIO_CONSOLE 1

#define NBANDS 12            /* preset FT8 frequencies: 0-3 the TX bands 17-10 m, 4-9 receive only 160-20 m,
                              * 10-11 2 m and 70 cm (the BK4829s receive and transmit there) */
#define BAND_2M 10
#define BAND_70CM 11
#define NCUSTOM 4            /* the user's own dial frequencies: Custom 1-4 */
#define BAND_QRG NBANDS      /* Custom 1 (cfg.qrg_hz); Custom 2-4 follow (cfg.custom_hz); 0 Hz: not used */
#define BAND_DEFAULT 3       /* 10 m: the band at the first start, and when a Custom one in use is gone */
#define NBAND_SEL (NBANDS + NCUSTOM)
#define QRG_MIN_HZ 1800000u     /* receive from 1.8 MHz (the Si4732 tunes from 149 kHz) */
#define QRG_TX_MIN_HZ 18000000u /* below: receive only, nothing keys (calibration neither; txleak refuses too) */
#define QRG_MAX_HZ 30000000u
#define QRG_TESTED_HZ 24000000u /* below: untested (the HF path is built for 12 m / 10 m) */
typedef struct {
    const char *name;
    uint32_t dial; /* Hz, USB */
} band_t;
extern const band_t bands[NBANDS];
uint32_t band_dial(int b);    /* dial of a preset, or of a Custom frequency (0: that one is not set) */
enum { BAND_FT8 = 0, BAND_FT4, BAND_WSPR };
void band_set_mode(int m);    /* the presets' frequencies of that mode (the app that runs) */
const char *band_name(int b); /* "10m", ..., "Custom 1" ... "Custom 4" */
/* The band d steps up or down: the presets in frequency order (160 m ... 10 m, 2 m, 70 cm), then the Custom frequencies that
 * are set (Custom 1 always is). */
int band_step(int b, int d);
bool band_custom(int b);      /* b is one of Custom 1-4 */
/* Custom frequency i (0-3): set it (QRG_MIN_HZ..QRG_MAX_HZ; 0 clears Custom 2-4, never Custom 1). False: refused. */
bool custom_set(int i, uint32_t hz);
bool band_tx_ok(int b);       /* the dial is in a ham band we may transmit in */
bool dial_tx_ok(uint32_t dial); /* the same for any dial frequency */
int settings_region(void);     /* cfg.region checked: a region_t (bandplan.h) */

typedef enum { CQ_PLAIN = 0, CQ_DX, CQ_POTA, CQ_TEST, CQ_TYPES } cq_type_t;
extern const char *const cq_names[CQ_TYPES];

/* Answering our CQ: several stations may call in one slot. */
typedef enum { PICK_AUTO = 0, PICK_FAR, PICK_STRONG, PICK_FIRST, PICK_TYPES } pick_t;
/* Automatic calibration (cfg.cal_auto). 0 and 1 kept from the old off/on setting: on was every 30 min. */
typedef enum { CAL_OFF = 0, CAL_30, CAL_START, CAL_15, CAL_60, CAL_TYPES } cal_auto_t;
/* Receiver gain (cfg.agc): set between slots (src/radio/agc.c), or the Si4732's own AGC. */
typedef enum { AGC_CHIP = 0, AGC_SLOT, AGC_TYPES } agc_mode_t;
/* Receiver (cfg.rx): the Si4732 (SSB), or BK4829 chip 1 (DSB, 18-30 MHz; below that the Si4732 receives). */
typedef enum { RX_SI4732 = 0, RX_BK4829, RX_CHIPS } rx_chip_t;
/* The slot's common drift taken out before decoding (cfg.drift; src/apps/ftx/dedrift.c): from the Costas arrays
 * (the default), or the older segment methods, or off. */
typedef enum { DRIFT_COSTAS = 0, DRIFT_LINE, DRIFT_PIECE, DRIFT_OFF, DRIFT_TYPES } drift_fix_t;
extern const char *const pick_names[PICK_TYPES];

/* CW receive filter (cfg.cw_filter): the Si4732's SSB audio filters (si4732.h); 500 Hz is the default. */
typedef enum { CWF_500 = 0, CWF_1000, CWF_1200, CWF_2200, CWF_3000, CWF_TYPES } cw_filter_t;
extern const char *const cw_filter_names[CWF_TYPES]; /* "500 Hz", "1.0 kHz", ... */
/* CW pitch: a station on the frequency shown is heard at this tone. Inside the 500 Hz filter (300-850 Hz). */
#define CW_PITCH_MIN     400
#define CW_PITCH_MAX     800
#define CW_PITCH_DEFAULT 600
int cw_pitch_hz(void); /* cfg.cw_pitch10 checked */
/* TX timeouts of the voice / hand modes (Settings > CW, Settings > FM): 30 s .. 10 min. The digital modes have
 * fixed ones (FT8 15 s, FT4 7 s, WSPR 112 s, tune 30 s: the message and a margin). */
#define TX_TOTS 6
extern const uint16_t tx_tot_s[TX_TOTS]; /* 30, 60, 120, 180, 300, 600 */
int tx_tot_index(uint8_t v, int dflt);   /* a cw_tot / fm_tot value as a tx_tot_s index */
uint32_t cw_tot_ms(void);
uint32_t fm_tot_ms(void);
int cw_filter_by_hz(int hz); /* 500, 1000, 1200, 2200, 3000 -> cw_filter_t; -1 none */
int cw_filter_hz(void);      /* cfg.cw_filter's width, Hz */

typedef enum { PWR_LOW = 0, PWR_MED, PWR_HIGH, PWR_LEVELS } power_t;
extern const char *const power_names[PWR_LEVELS];
/* PA drive (DAC2) for a level at a frequency: the radio's own factory HF table (SPI flash 0xF190, read once by
 * power_table_load), or the stock values 0x64 / 0x96 / 0xFA if that table is missing. From 64 MHz: the VHF / UHF
 * table (SPI 0xF000), 0 where it has no value (no TX). */
uint8_t power_drive(int level, uint32_t hz);
void power_table_load(void);
bool power_table_factory(void); /* true: the radio's own table is in use */

/* FM (one VFO): the frequency, the repeater shift and the tones. Tones: 0 none, 1..FM_CTCSS_N a CTCSS tone (fmtone.h),
 * FM_DCS | code (octal code as a number, FM_DCS_INV: inverted) a DCS code. Saved with the settings (the last state);
 * all 0: the FM app's defaults. */
#define FM_DCS     0x8000u
#define FM_DCS_INV 0x4000u
typedef enum { FMV_ACTIVE = 0, FMV_MUTE, FMV_OFF, FMV_STATES } fm_vfo_state_t;
typedef struct {
    uint32_t hz;
    int32_t shift_hz;  /* TX = RX + shift_hz (0: simplex) */
    uint16_t tone_rx;  /* squelch opens only with this tone (0: carrier) */
    uint16_t tone_tx;
    uint8_t state;     /* fm_vfo_state_t */
    uint8_t step;      /* index into the FM steps */
    uint8_t squelch;   /* 0 open .. 9 (strong signals only); FM_SQL_DEFAULT at first */
    uint8_t wide;      /* 1: 25 kHz channel (5 kHz deviation), 0: 12.5 kHz */
} fm_vfo_cfg_t;
#define FM_SQL_DEFAULT 3 /* a new VFO's squelch */
typedef struct {
    fm_vfo_cfg_t vfo[2]; /* A, B */
    uint8_t active;      /* the VFO PTT keys */
    uint8_t rsv0;
    uint8_t mic;         /* microphone gain 1..9, 0: 8 */
    uint8_t rsv;
} fm_cfg_t;

/* CW keyer (cfg.cw_keyer): the paddle on the programming cable's pins (PC10 dit, PC11 dah, to ground); while the
 * CW app runs with a keyer chosen, the console is off. Numbers as CWP_* (cwkey.h). */
typedef enum { CWK_OFF = 0, CWK_IAMBIC_B, CWK_IAMBIC_A, CWK_STRAIGHT, CWK_ULTIMATIC, CWK_BUG, CWK_TYPES } cw_keyer_t;
extern const char *const cw_keyer_names[CWK_TYPES]; /* "Off", "Iambic B", "Iambic A", "Straight", ... */
/* CW sidetone (cfg.sidetone): the key heard from the speaker while sending */
/* the level: 0 off, 1 (quiet) .. 5 (full scale, the default) */
#define ST_LEVELS 6
#define ST_DEFAULT 5

/* Settings, one 2 KB flash page. During development a new layout is not migrated: another magic, and an older page
 * reads as no settings (the defaults). Fields 0 mean the default where a comment says so. */
#define CALL_MAX 10 /* the longest callsign the menu and the console take */
#define IDLE_STOP_MIN 0, 2, 4, 6, 10, 15, 30 /* Idle stop (cfg.tot_min) choices, minutes; 0 off */
typedef struct {
    uint32_t magic;
    char call[12];
    char grid[8];
    uint8_t band;
    uint8_t power;
    uint16_t tx_hz;   /* audio frequency of our tone 0; 0 = auto (free) */
    uint8_t cq_type;
    uint8_t auto_seq;
    uint8_t cal_auto;  /* cal_auto_t */
    uint8_t time_auto;
    uint8_t backlight; /* display brightness, percent: 10 25 50 75 100 */
    uint8_t uart_log;  /* decodes on the console */
    uint8_t cq_pick;   /* which caller to answer when calling CQ: pick_t */
    uint8_t auto_cq;   /* after a QSO that answered our CQ: call CQ again */
    uint8_t tot_min;   /* TX watchdog: minutes without activity, then TX off; 0 off */
    uint8_t bat_volts; /* top line battery: 0 percent, 1 voltage (the default) */
    uint8_t rsv0;
    uint8_t sig_s;     /* signal level shown as 0: dBm, 1: S units (was padding: 0 in old settings) */
    uint32_t qrg_hz;   /* Custom 1 dial frequency, QRG_MIN_HZ..QRG_MAX_HZ (band BAND_QRG); 0 not set */
    uint8_t gps;       /* gps_mode_t (v3) */
    uint8_t cq_slot;   /* our CQ's slot: 0 the next one, 1 1st (even), 2 2nd (odd) (was reserved 0) */
    uint8_t agc;       /* agc_mode_t (was reserved 0: old settings get AGC_CHIP) */
    uint8_t rx;        /* rx_chip_t (was reserved 0: old settings get the Si4732) */
    uint8_t drift;     /* drift_fix_t (v5) */
    uint8_t region;    /* region_t, the band plan (was reserved 0: old settings get region 1) */
    uint8_t cw_pitch10; /* CW pitch, 10 Hz units, CW_PITCH_MIN..MAX / 10; 0: CW_PITCH_DEFAULT */
    uint8_t cw_filter;  /* cw_filter_t */
    uint32_t custom_hz[NCUSTOM - 1]; /* Custom 2-4 dial frequencies, Hz; 0 not set */
    /* the apps' last state (v7) */
    uint8_t mode_band[3]; /* FT8, FT4, WSPR (BAND_FT8...): the band each one last used; cfg.band is the one in use */
    uint8_t cw_wpm;       /* 0: 20 */
    hfrx_t hf_rx;         /* the HF receiver (hz 0: its default) */
    hfrx_t hf_cw;         /* the CW app (hz 0: its default) */
    fm_cfg_t fm;
    uint8_t cw_weight;    /* 0: 50 */
    uint8_t cw_keyer;     /* cw_keyer_t */
    uint8_t hf_bw;        /* the HF receiver's filters, SSB and AM (hfrx_bw_hz; 0: the defaults) */
    uint8_t sidetone;     /* 0 off, 1-5 (ST_DEFAULT) */
    uint8_t cw_tot;       /* CW TX timeout: tx_tot_s index + 1; 0: 1 minute */
    uint8_t fm_tot;       /* FM TX timeout: tx_tot_s index + 1; 0: 3 minutes */
    uint8_t cw_swap;      /* 1: the paddle's dit and dah contacts swapped (a left-handed paddle) */
    uint8_t start_app;    /* the app opened at power-on: start_app_t */
    uint8_t last_app;     /* the mode app that ran last (app_id_t + 1; 0 none), for START_LAST */
    uint8_t rsv[3];
    uint32_t crc;
} settings_t;
extern settings_t cfg;

unsigned light_pct(void); /* the display backlight, percent (cfg.backlight) */
/* cfg.start_app: what power-on opens */
typedef enum { START_HOME = 0, START_LAST, START_FT8, START_FT4, START_CW, START_FM, START_HFRX, START_TYPES } start_app_t;
int settings_layout(void); /* the settings page's layout version (a new one starts from the defaults) */
void settings_defaults(void);
bool settings_load(void);  /* false: none or bad, defaults set */
bool settings_save(void);  /* erases and writes the settings page */

/* A Maidenhead locator: 4 or 6 characters (JO90, JO90AB), letters A-R, digits, then A-X. locator_norm upper-cases
 * g in place and says whether it is one (the settings, the menu, the console and FT8 messages use it). */
bool locator_norm(char *g);
/* Our locator for a message: its first 4 characters, or "" when cfg.grid is not a locator. */
const char *my_locator4(void);
/* Great-circle distance (km) and azimuth (deg) between two 4-character grids. False if either is not a grid. */
bool grid_dist(const char *a, const char *b, int *km, int *az);

/* UTC: tick (ms) + offset. Valid once set from the PC or adjusted from decodes. */
uint64_t utc_ms(void);
typedef enum { UTC_SRC_NONE = 0, UTC_SRC_PC, UTC_SRC_HAND, UTC_SRC_SIGNALS, UTC_SRC_GPS } utc_src_t;
void utc_set(uint64_t ms);               /* from the PC (console) */
void utc_set_at(uint64_t ms, uint32_t tick, utc_src_t src); /* UTC was ms at that tick */
void utc_set_manual(uint64_t ms);        /* by hand (Clock screen); a value below 1 day sets only the time of day */
const char *utc_source_name(void);       /* who set the clock: "the PC", "hand", "signals", "GPS", "nobody" */
void utc_adjust(int32_t ms);
bool utc_valid(void);
bool utc_date_known(void);              /* a real date set (PC, GPS or by hand), not only adjusted from decodes */
int32_t utc_slot(void);
/* From decodes ("Follow signals"): at most UTC_AUTO_STEP_MS a call, and at most UTC_AUTO_MAX_MS in all from a
 * time set by the PC, GPS or hand. Returns the ms applied. */
#define UTC_AUTO_STEP_MS 100
#define UTC_AUTO_MAX_MS  1000
int32_t utc_adjust_auto(int32_t ms);                  /* current 15 s slot number */
uint32_t utc_tick_of(uint64_t ms);       /* the tick at which UTC is ms */
uint64_t utc_at_tick(uint32_t tick);
void utc_hms(uint64_t ms, char out[9]);  /* "hh:mm:ss" */
/* Civil dates (Gregorian, UTC): days since 1970-01-01 and back; a date the radio takes (2000-2099, leap years) */
int32_t utc_days(int y, int m, int d);
void utc_civil(int32_t days, int *y, int *m, int *d);
bool utc_date_ok(int y, int m, int d);

/* Per-band receive correction (Si4732 against the BK4829 reference): ppb, and where and when it was measured. It
 * holds only at that dial (radio_cal_here): it takes in the error of the chip's kHz there, up to about +-10 ppm
 * (agent-docs/si4732-khz-grid.md), which is wrong for every other kHz (FT8 / FT4 / WSPR use other dials). */
typedef struct {
    int32_t ppb;
    uint32_t dial;   /* Hz */
    int16_t hz;      /* the same as Hz at the dial */
    uint8_t valid;
    uint32_t when_s; /* UTC seconds of the day */
} bandcal_t;
extern bandcal_t bandcal[NBAND_SEL];

#endif
