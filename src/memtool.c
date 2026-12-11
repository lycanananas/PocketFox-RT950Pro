/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* PocketFox memory tool: a small firmware image that sets the processor back to 96 KB of RAM, the factory setting,
 * before the original firmware is installed (PocketFox runs only with 224 KB and switches by itself: src/mem.h).
 * Installed like PocketFox (the install page's "Prepare for the original firmware", or tools/flash.py); the screen,
 * the battery rules and the console are src/memsetup.h. It keys nothing and sets up no radio chip. */
#include "battery.h"
#include "board.h"
#include "clock.h"
#include "console.h"
#include "memsetup.h"

#include "at32f403a_407.h"

static const char tool_name[] __attribute__((used)) = "PocketFox memory tool"; /* the install page looks for it */

bool radio_busy(void); /* eopb0_set(): nothing transmits here */
bool radio_busy(void) { return false; }

int main(void)
{
    nvic_priority_group_config(NVIC_PRIORITY_GROUP_4);
    if (!clock_init()) {
        board_fault("clock", 0);
    }
    board_init();
    console_init(CONSOLE_BAUD_DEFAULT);
    battery_init();
    memsetup_run(false, false);
}
