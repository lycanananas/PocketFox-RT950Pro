/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host stand-in for FreeRTOS, just enough for the UI simulator (single thread, simulated clock). */
#ifndef SIM_FREERTOS_H
#define SIM_FREERTOS_H
#include <stddef.h>
#include <stdint.h>
typedef uint32_t TickType_t;
typedef long BaseType_t;
typedef unsigned long UBaseType_t;
typedef void *TaskHandle_t;
typedef void *SemaphoreHandle_t;
#define configASSERT(x) ((void)(x))
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portTICK_PERIOD_MS 1u
#define portMAX_DELAY 0xFFFFFFFFu
#define pdPASS 1
#define pdTRUE 1
#define pdFALSE 0
extern uint32_t sim_ms;
static inline TickType_t xTaskGetTickCount(void) { return sim_ms; }
static inline void vTaskDelay(TickType_t t) { sim_ms += t; }
static inline size_t xPortGetFreeHeapSize(void) { return 6144; }
static inline size_t xPortGetMinimumEverFreeHeapSize(void) { return 960; }
#endif
