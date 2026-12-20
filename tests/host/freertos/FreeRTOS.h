/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host stand-in for FreeRTOS (tests/host): tasks are pthreads, notifications a counter under a mutex, the tick a
 * simulated millisecond clock (host_ms) that only the test moves. */
#ifndef HOST_FREERTOS_H
#define HOST_FREERTOS_H
#include <stddef.h>
#include <stdint.h>
typedef uint32_t TickType_t;
typedef long BaseType_t;
typedef unsigned long UBaseType_t;
typedef struct host_task *TaskHandle_t;
typedef struct host_sem *SemaphoreHandle_t;
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portTICK_PERIOD_MS 1u
#define configTICK_RATE_HZ 1000u
#define portMAX_DELAY 0xFFFFFFFFu
#define pdPASS 1
#define pdTRUE 1
#define pdFALSE 0
#define configMINIMAL_STACK_SIZE 128
extern volatile uint32_t host_ms;
static inline TickType_t xTaskGetTickCount(void) { return host_ms; }
void vTaskDelay(TickType_t t);
size_t xPortGetFreeHeapSize(void);
size_t xPortGetMinimumEverFreeHeapSize(void);
void *pvPortMalloc(size_t n);
void vPortFree(void *p);
#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()
#endif
