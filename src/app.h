/* PocketFoxFT8-RT950Pro: shared state (settings, bands, UTC) and the task layout. */
#ifndef APP_H
#define APP_H
#include <stdbool.h>
#include <stdint.h>

#define FW_NAME    "PocketFoxFT8-RT950Pro"
#define FW_VERSION "0.1"

/* Task priorities (configMAX_PRIORITIES 5) */
#define PRIO_GUARD  4
#define PRIO_RADIO  3 /* TX symbols every 2 ms, calibration, tuning */
#define PRIO_AUDIO  3 /* one 40 ms chunk at a time */
#define PRIO_UI     2
#define PRIO_DECODE 1
#define PRIO_CONSOLE 1

#define NBANDS 4
typedef struct {
    const char *name;
    uint32_t dial; /* Hz, USB */
} band_t;
extern const band_t bands[NBANDS];

typedef enum { CQ_PLAIN = 0, CQ_DX, CQ_POTA, CQ_TEST, CQ_TYPES } cq_type_t;
extern const char *const cq_names[CQ_TYPES];

typedef enum { PWR_LOW = 0, PWR_QRP, PWR_LEVELS } power_t;
extern const char *const power_names[PWR_LEVELS];
extern const uint8_t power_drive[PWR_LEVELS];

typedef struct {
    uint32_t magic;
    char call[12];
    char grid[8];
    uint8_t band;
    uint8_t power;
    uint16_t tx_hz;   /* audio frequency of our tone 0; 0 = auto (free) */
    uint8_t cq_type;
    uint8_t auto_seq;
    uint8_t cal_auto;
    uint8_t time_auto;
    uint8_t backlight; /* 0 off, 1 on */
    uint8_t uart_log;  /* decodes on the console */
    uint8_t rsv[2];
    uint32_t crc;
} settings_t;
extern settings_t cfg;

void settings_defaults(void);
bool settings_load(void);  /* false: none or bad, defaults set */
bool settings_save(void);  /* erases and writes the settings page */

/* UTC: tick (ms) + offset. Valid once set from the PC or adjusted from decodes. */
uint64_t utc_ms(void);
void utc_set(uint64_t ms);
void utc_adjust(int32_t ms);
bool utc_valid(void);
int32_t utc_slot(void);                  /* current 15 s slot number */
uint32_t utc_tick_of(uint64_t ms);       /* the tick at which UTC is ms */
uint64_t utc_at_tick(uint32_t tick);
void utc_hms(uint64_t ms, char out[9]);  /* "hh:mm:ss" */

/* Per-band receive correction (Si4732 against the BK4829 reference): ppb, and when it was measured. */
typedef struct {
    int32_t ppb;
    int16_t hz;      /* the same as Hz at the dial */
    uint8_t valid;
    uint32_t when_s; /* UTC seconds of the day */
} bandcal_t;
extern bandcal_t bandcal[NBANDS];

#endif
