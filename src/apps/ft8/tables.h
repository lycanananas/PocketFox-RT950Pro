/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#ifndef TABLES_H
#define TABLES_H

#include <stdint.h>

/* Constant tables in flash (src/apps/ft8/tables.c, made by tools/gen_tables.py). */
extern const float dsp_sin_q[513];   /* sin(2 pi k / 2048), k = 0..512 */
extern const float ft8tx_pulse[240]; /* FT8 GFSK frequency pulse, BT 2, every 2 ms over 3 symbols */
extern const float ft4tx_pulse[72];  /* FT4's, BT 1, every 2 ms over 3 symbols of 48 ms */
#define FT8DEC_PHI_N 157
extern const uint8_t ft8dec_phi[FT8DEC_PHI_N]; /* -ln(tanh(x / 2)), x and value in 1/32 */

#endif
