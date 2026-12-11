/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "memsetup.h"
#include "board.h"
#include "eopb0.h"

#define TRIED_MAGIC 0x53524D32u /* "SRM2" */
static uint32_t tried __attribute__((section(".noinit")));

void memsetup_boot(bool want_big)
{
    bool was_tried = tried == TRIED_MAGIC;
    tried = 0;
    if (eopb0_big() == want_big) {
        return;
    }
    if (was_tried) {
        board_fault(want_big ? "sram 224 KB written, no change" : "sram 96 KB written, no change", 0);
    }
    const char *e = eopb0_set(want_big, false);
    if (e) {
        board_fault(e, 0);
    }
    tried = TRIED_MAGIC;
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}
