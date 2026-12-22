/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Console commands (cmd.c runs them): each module that has commands gives one group, listed in cmd.c's `groups`.
 * A command prints its lines with OUT and ends with cmd_ok() or one cmd_err(). Commands run on the console task:
 * the Si4732 only through radio_call, apps switched only through the UI task (ui_open_app). */
#ifndef CMD_H
#define CMD_H

#include "console.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARGS_MAX 24 /* fm mem put, log edit with several fields */

typedef struct {
    int argc;
    char *argv[ARGS_MAX];
} args_t;

typedef struct {
    const char *name;
    void (*fn)(const args_t *);
    const char *help;
} cmd_t;

typedef struct {
    const char *title; /* the heading in `help` */
    const cmd_t *cmds;
    size_t n;
} cmd_group_t;

#define CMD_GROUP(var, title, table) const cmd_group_t var = {title, table, sizeof table / sizeof table[0]}

#define OUT(...) console_printf(__VA_ARGS__)

void cmd_ok(void);
void cmd_err(const char *why);
const char *cmd_arg(const args_t *a, int i); /* argument i, "" if not given */
/* A setting's value: a number 0..n-1, or one of the words in `names` (one per value, separated by spaces; aliases
 * of one value separated by '|', e.g. "off|no on|yes"). -1 if it is neither. */
int cmd_choice(const char *v, int n, const char *names);
bool cmd_parse_u64(const char *s, uint64_t *v);

/* the groups (cmd.c lists them) */
extern const cmd_group_t cmd_group_system, cmd_group_ftx, cmd_group_wspr, cmd_group_radio, cmd_group_fm;

void cmd_start(void);

#endif
