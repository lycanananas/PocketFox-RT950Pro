/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* BK4829 transceivers (two on one bit-banged 3-wire bus).
 *
 * Register meanings: Beken's BK4829 register table (PDF). Start-up and receive values: the ones
 * the stock firmware writes, as documented by other open RT-950 projects.
 *
 * Transmit interlock: bk_write refuses any write that could key the chip (REG_30 bits 3:1, REG_36 non-zero,
 * REG_51 bit 15). In the RX image always; in the TXLEAK image unless txleak has armed it.
 */
#ifndef BK4829_H
#define BK4829_H

#include <stdbool.h>
#include <stdint.h>

#define BK_CHIPS 2
#define BK_ID    0x4829u

typedef enum { BK_FM, BK_AM } bk_demod_t;

/* REG_47 bits 11:8 (AF output): 0 mute, 1 normal, 2 tone, 3 beep, 6 CTCSS test, 8 FSK test, others reserved. */
#define BK_AF_MUTE   0u
#define BK_AF_NORMAL 1u

void bk_bus_init(void);
void bk_set_speed(uint32_t read_half_ns, uint32_t write_half_ns);
void bk_get_speed(uint32_t *read_half_ns, uint32_t *write_half_ns);

/* Reads the chip ID with both read alignments and keeps the one that works. */
bool bk_detect(int n);
bool bk_present(int n);
/* Stock start-up sequence; the chip is left powered with receive off. */
bool bk_init(int n);

uint16_t bk_read(int n, uint8_t reg);
bool bk_write(int n, uint8_t reg, uint16_t value); /* false: refused by the transmit interlock */
uint32_t bk_refused(void);                         /* refusals since start */

/* Receive on `hz` (multiple of 10 Hz): stock's order, AF muted. */
void bk_rx_tune(int n, uint32_t hz, bk_demod_t demod, bool narrow);
void bk_af(int n, uint8_t route);
void bk_off(int n); /* REG_30 = 0 and the LDOs to sleep */
uint32_t bk_freq(int n);

typedef struct {
    int16_t rssi_half_dbm; /* dBm x 2 */
    uint8_t noise;
    uint8_t glitch;
    bool squelch_open;
} bk_status_t;
bk_status_t bk_status(int n);

/* Transmit interlock hook (implemented by txleak.c in the TXLEAK image). */
bool txleak_armed(void);

#endif
