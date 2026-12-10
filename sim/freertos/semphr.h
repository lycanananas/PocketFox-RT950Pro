/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "FreeRTOS.h"
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void) { return (void *)1; }
#define xSemaphoreTake(s, t) (pdTRUE)
#define xSemaphoreGive(s) (pdTRUE)
