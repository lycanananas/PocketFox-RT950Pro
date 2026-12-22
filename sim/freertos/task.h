/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "FreeRTOS.h"
static inline BaseType_t xTaskCreate(void (*f)(void *), const char *n, uint32_t s, void *a, UBaseType_t p, TaskHandle_t *h) { (void)f; (void)n; (void)s; (void)a; (void)p; (void)h; return pdPASS; }
static inline void vTaskDelayUntil(TickType_t *p, TickType_t t) { *p += t; sim_ms = *p; }
static inline void vTaskStartScheduler(void) {}
static inline void taskENTER_CRITICAL(void) {}
static inline void taskEXIT_CRITICAL(void) {}
