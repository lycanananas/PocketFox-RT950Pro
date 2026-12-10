/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RF receive paths and the band relay. The only code that moves the receive selects, the relay and the Si4732
 * input selects. Transmit selects and the PA drive are never set here (or anywhere in the RX image).
 *
 * Rules (as documented by other open RT-950 projects): break before make; the relay moves only with both
 * chips' AF muted and every select cleared, then 10 ms to settle; at most 10 relay switches a minute.
 */
#ifndef RFPATH_H
#define RFPATH_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PATH_OFF = 0,
    PATH_VHF,   /* chip 0, VHF LNA (PB0), relay released */
    PATH_UHF,   /* chip 1, UHF LNA (PE12), relay released */
    PATH_HF,    /* chip 1, HF path (PE13), relay energised */
    PATH_BOTH,  /* VHF and UHF LNAs together (bench), relay released */
    PATH_SI_AM, /* Si4732 AM/SW/SSB input (PA7/PC5 = 1/1), relay released */
    PATH_SI_FM, /* Si4732 FM broadcast input (0/0), relay released */
    /* Test matrix B4-B6: the relay in the other position (does it matter for that path?). */
    PATH_VHF_R, /* as PATH_VHF, relay energised */
    PATH_UHF_R, /* as PATH_UHF, relay energised */
    PATH_HF_NR, /* as PATH_HF, relay released */
    PATH_COUNT
} path_t;

typedef enum { PATH_OK = 0, PATH_ETOOOFTEN, PATH_EARG } path_err_t;

path_err_t path_set(path_t p);
path_t path_get(void);
bool path_relay(void);
const char *path_name(path_t p);
bool path_parse(const char *s, path_t *out);
uint32_t path_relay_switches(void);

#endif
