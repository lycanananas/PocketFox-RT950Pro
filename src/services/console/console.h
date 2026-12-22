/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The programming cable's UART4 (PC10 TX, PC11 RX): a line console for the PC tools.
 *
 * Protocol: one command per line (CR or LF). Every command answers with any number of lines, then a final line
 * "OK" or "ERR <reason>". Binary blocks are announced by a text line that gives their length, sent raw, and
 * followed by a CRC-32 line (see cmd.c: "dump").
 */
#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CONSOLE_BAUD_DEFAULT 115200u

void console_init(uint32_t baud);
bool console_set_baud(uint32_t baud);
uint32_t console_baud(void);

/* Read one byte, waiting up to timeout_ms (portMAX_DELAY-like: UINT32_MAX = forever). Returns -1 on timeout.
 * Only the console task reads. */
int console_getc(uint32_t timeout_ms);
/* Bytes waiting in the receive ring (to abort long operations on any input). */
size_t console_rx_pending(void);
void console_rx_flush(void);

void console_write(const void *buf, size_t len);
void console_puts(const char *s); /* as is, no newline added */
void console_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void console_vprintf(const char *fmt, va_list ap);

/* Polled output with interrupts off, for the fault path only. */
void console_panic_write(const char *s);

/* The two pins lent to a CW paddle (PC10, PC11: inputs with pull-ups): the UART off, output dropped, input none;
 * off: the console as before. */
void console_lend_pins(bool lend);
bool console_pins_lent(void);

/* Receive overruns and ring overflows since start. */
uint32_t console_rx_errors(void);

#endif
