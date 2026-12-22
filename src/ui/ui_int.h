/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* What the GUI's files share: ui.c (the frame, the FT8 / FT4 screens, menus, Home, the keys' dispatch) and each
 * app's screen (ui_wspr.c, ui_fm.c, ui_hfrx.c). Not for anything outside src/ui/. */
#ifndef UI_INT_H
#define UI_INT_H
#include "apps.h"
#include "appops.h"
#include "battery.h"
#include "ui.h"
#include "gps.h"
#include "app.h"
#include "keys.h"
#include "console.h"
#include "cwdec.h"
#include "cwrx.h"
#include "fmradio.h"
#include "fmtone.h"
#include "fmmem.h"
#include "fmvfo.h"
#include "freq.h"
#include "numentry.h"
#include "bandplan.h"
#include "lcd.h"
#include "logo.h"
#include "textedit.h"
#include "qlog.h"
#include "qso.h"
#include "cwtx.h"
#include "radio.h"
#include "ftxradio.h"
#include "rx.h"
#include "setdesc.h"
#include "wsprrx.h"

#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COLS 30
#define ROWS 20
#define CW   8
#define CH   16

#define C_HEAD   RGB(16, 40, 96)
#define C_SEL    RGB(50, 50, 90)
#define C_DGRAY  RGB(25, 25, 25)
#define C_CHIP   RGB(200, 200, 200)
#define C_ORANGE RGB(255, 140, 0)
#define C_LGREEN RGB(0, 220, 0)
#define C_LRED   RGB(255, 60, 60)
#define C_TXDARK RGB(170, 20, 20)
#define C_RXBAR  RGB(0, 90, 160)
#define C_DECWIN RGB(70, 40, 0)
#define C_CY     RGB(0, 210, 230)

typedef enum { SC_RX = 0, SC_WF, SC_QSO, SC_DETAIL, SC_MENU, SC_STATUS, SC_HELP, SC_ABOUT, SC_CLOCK, SC_LOG, SC_LOGD,
               SC_HOME, SC_HFRX, SC_WSPR, SC_FM } screen_t;

#define UI_RAM2 __attribute__((section(".ram2")))

typedef struct {
    const char *key, *label;
} chip_t;

/* The row cache: a text row is drawn only when it changes */
typedef struct {
    char t[COLS + 1];
    uint16_t fg, bg;
    uint8_t seg0, segn; /* a part in its own colour: columns seg0..seg0+segn-1 */
    uint16_t segfg;
    bool chip; /* the part is a key name, drawn as a key chip */
    bool valid;
} ui_row_t;
extern ui_row_t rc[ROWS];
extern screen_t scr, scr_drawn;
extern const uint16_t pal[16]; /* the waterfall's colours */
extern char toast_text[COLS + 1];
extern int band_save; /* save the settings once the radio has taken this band */

/* The menu's items (ui.c) */
typedef enum {
    MI_CALL, MI_GRID, MI_BAND, MI_QRG, MI_POWER, MI_FT8, MI_DISP, MI_FTRX,
    MI_CLOCK, MI_ABOUT, MI_TXHZ, MI_CQ, MI_PICK, MI_AUTOCQ, MI_TOT, MI_AUTOSEQ,
    MI_CAL, MI_SIG, MI_LIGHT, MI_BATT, MI_UART, MI_TUNE, MI_GPS, MI_CQSLOT,
    MI_AGC, MI_RX, MI_DRIFT, MI_REGION, MI_CUST1, MI_CUST2, MI_CUST3, MI_CUST4,
    MI_CW, MI_CWPITCH, MI_CWFILT, MI_CWWPM, MI_CWWEIGHT, MI_CWKEYER, MI_CWSIDE, MI_FM,
    MI_FMSQL, MI_FMSHIFT, MI_FMTTX, MI_FMTRX, MI_FMWIDE, MI_FMSTEP, MI_FMMIC, MI_CWTOT,
    MI_FMTOT, MI_START, MI_CWSWAP, MI_CWMSG, MI_CWMSG1, MI_CWMSG2, MI_CWMSG3, MI_CWMSG4,
    MI_FMVA, MI_FMVB, MI_COUNT
} menu_item_t;

/* The menu's levels (ui.c) */
typedef enum {
    ML_MAIN = 0, ML_CUSTOM, ML_FT8, ML_CW, ML_GEN, ML_FTRX, ML_FM, ML_FMA, ML_FMB, ML_CWMSG, ML_COUNT
} menu_level_t;

/* A line of the help screen */
typedef struct {
    const char *key, *what;
} help_t;
#define HELP(a) a, (uint8_t)(sizeof a / sizeof a[0])

/* What ui.c draws and does for a mode app without naming it: one per app (ui_ftx in ui.c, ui_wspr.c, ui_fm.c,
 * ui_hfrx.c), found by ui_app(app_id). */
typedef struct {
    screen_t screen;                  /* its screen: Home opens it */
    const char *name;                 /* the help's title */
    const help_t *help;               /* its screen's keys */
    uint8_t nhelp;
    uint8_t menu;                     /* menu_level_t of its settings (OK long); ML_MAIN: all of them */
    uint8_t log_mode;                 /* QLOG_*: a QSO added by hand starts with it */
    const char *side_help;            /* "Side1/2" in the help; NULL: the common text */
    uint32_t (*hz)(void);             /* its frequency (Home tile, a QSO added by hand) */
    void (*title)(char *t, size_t n); /* the header's text */
    bool (*txbar)(int r);             /* row 17 drawn by the app before the common TX states; false: not drawn */
    void (*idle)(int r);              /* row 17 when nothing goes out */
    bool (*side)(const key_ev_t *e);  /* side keys and PTT before the common ones; true: handled */
} ui_app_t;
const ui_app_t *ui_app(int id); /* app_id_t; NULL: a tool, or none */
extern const ui_app_t ui_ft8, ui_ft4, ui_wspr, ui_hfrx, ui_cw, ui_fm;

/* ui.c's drawing and screen helpers */
#define CHIPS(a, b) chips2(a, (int)(sizeof a / sizeof a[0]), b, (int)(sizeof b / sizeof b[0]))
void row_seg(int r, const char *s, uint16_t fg, uint16_t bg, int seg0, int segn, uint16_t segfg);
void row(int r, const char *s, uint16_t fg, uint16_t bg);
void row_gfx(int r);
void title_row(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void big_text(int r, uint16_t x, const char *t, uint16_t fg);
#define METER_X 4
#define METER_W 232
void meter_bar(uint16_t y, uint16_t h, int v, int lo, int hi, uint16_t c);
void rowf(int r, uint16_t fg, uint16_t bg, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
void sig_text(char *b, size_t n, uint8_t dbuv);
uint16_t sig_colour(uint8_t dbuv);
void waterfall(uint16_t y0, int lines, int lh, int agg, int cursor, bool force, int lo, int nch);
void axis(int r, int rec_ch, int tx_ch);
void chip_row(int r, const chip_t *c, int n);
void chips2(const chip_t *a, int na, const chip_t *b, int nb);
void step_text(uint32_t hz, char *b, size_t n);
void toast(const char *t);
bool toast_on(void);
bool tedit_key(tedit_t *t, const key_ev_t *e);
void go(screen_t s);
void quick_menu(int pos);
void ui_state_changed(void); /* an app's state changed: settings saved a little later */

/* Each app's screen: drawn by draw(), its keys from on_key(); reset: typing ends (go()); typing: digits or a name
 * being typed (# and OK long belong to it). */
void ui_wspr_screen(void);
void ui_wspr_key(const key_ev_t *e);
void ui_fm_screen(void);
void ui_fm_key(const key_ev_t *e);
void ui_fm_reset(void);
bool ui_fm_typing(void);
void ui_fm_item_value(int i, char *b, size_t n); /* the FM settings in the menu */
void ui_fm_menu_vfo(int v);                       /* the VFO (0 A, 1 B) the menu's VFO items set */
void ui_fm_item_change(int i, int d);
void ui_cw_item_value(int i, char *b, size_t n); /* the CW settings in the menu */
void ui_cw_msg_text(int n, char *t, size_t sz);   /* CW message n (0-3) as side key 2 sends it, or why not */
void ui_cw_item_change(int i, int d);
void ui_hfrx_screen(void); /* the HF receiver's and the CW app's */
void ui_hfrx_key(const key_ev_t *e);
void ui_hfrx_reset(void);
bool ui_hfrx_typing(void);

#endif
