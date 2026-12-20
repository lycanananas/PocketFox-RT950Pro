/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host stand-ins for FreeRTOS and the ADC stream (tests/host), for tests that run the firmware's tasks on the PC.
 *
 * Tasks are pthreads. The tick (host_ms) is simulated: it moves only when the audio task takes the next 40 ms
 * chunk, and a chunk is handed out only when every other task waits for a notification with none pending. So a
 * decode runs at a frozen clock, start to end, exactly as if the MCU were infinitely fast: the result depends on
 * the input only, never on the PC's load. */
#include "rtos.h"
#include "capture.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

volatile uint32_t host_ms;

struct host_task {
    pthread_t th;
    void (*fn)(void *);
    void *arg;
    uint32_t notify;
    int waiting; /* in ulTaskNotifyTake */
    int feeder;  /* takes stream chunks: never counted as busy */
};
struct host_sem {
    pthread_mutex_t m;
};

#define MAXT 8
static struct host_task tasks[MAXT];
static int ntask;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static __thread struct host_task *self;

/* the stream */
static const uint16_t *src;
static uint32_t src_n, src_pos, half, rate, idx, t0;
static int done;

static void *run(void *p)
{
    struct host_task *t = p;
    self = t;
    t->fn(t->arg);
    return NULL;
}

BaseType_t xTaskCreate(void (*f)(void *), const char *n, uint32_t s, void *a, UBaseType_t p, TaskHandle_t *h)
{
    (void)n;
    (void)s;
    (void)p;
    pthread_mutex_lock(&mx);
    struct host_task *t = &tasks[ntask++];
    t->fn = f;
    t->arg = a;
    pthread_mutex_unlock(&mx);
    if (h) {
        *h = t;
    }
    pthread_create(&t->th, NULL, run, t);
    return pdPASS;
}

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return self; }

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait)
{
    (void)wait; /* every wait is for good: the clock does not move while a task is busy */
    pthread_mutex_lock(&mx);
    self->waiting = 1;
    pthread_cond_broadcast(&cv);
    while (!self->notify) {
        pthread_cond_wait(&cv, &mx);
    }
    self->waiting = 0;
    uint32_t v = self->notify;
    self->notify = clear ? 0 : v - 1;
    pthread_mutex_unlock(&mx);
    return v;
}

BaseType_t xTaskNotifyGive(TaskHandle_t t)
{
    pthread_mutex_lock(&mx);
    t->notify++;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
    return pdPASS;
}

UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t)
{
    (void)t;
    return 0;
}

void vTaskDelay(TickType_t t)
{
    (void)t;
    usleep(1000);
}

void vTaskDelayUntil(TickType_t *prev, TickType_t inc) { *prev += inc; }

size_t xPortGetFreeHeapSize(void) { return 0; }
size_t xPortGetMinimumEverFreeHeapSize(void) { return 0; }
void *pvPortMalloc(size_t n) { return malloc(n); }
void vPortFree(void *p) { free(p); }

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    struct host_sem *s = calloc(1, sizeof *s);
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s->m, &a);
    return s;
}
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return xSemaphoreCreateMutex(); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
    (void)wait;
    pthread_mutex_lock(&s->m);
    return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    pthread_mutex_unlock(&s->m);
    return pdTRUE;
}

/* every task but the feeder waits with nothing pending (mx held) */
static int all_idle(void)
{
    for (int i = 0; i < ntask; i++) {
        if (!tasks[i].feeder && (!tasks[i].waiting || tasks[i].notify)) {
            return 0;
        }
    }
    return 1;
}

void host_stream_set(const uint16_t *s, uint32_t n)
{
    pthread_mutex_lock(&mx);
    src = s;
    src_n = n;
    src_pos = 0;
    done = 0;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
}

void host_stream_wait(void)
{
    pthread_mutex_lock(&mx);
    while (!done) {
        pthread_cond_wait(&cv, &mx);
    }
    pthread_mutex_unlock(&mx);
}

static uint32_t div_; /* TMR_HZ / rate, 0: rate in whole Hz */

int capture_stream_start(uint32_t rate_hz, uint8_t channel, uint32_t half_n)
{
    return capture_stream_start_div(0, rate_hz, channel, half_n);
}

int capture_stream_start_div(uint32_t divider, uint32_t rate_hz, uint8_t channel, uint32_t half_n)
{
    (void)channel;
    pthread_mutex_lock(&mx);
    self->feeder = 1;
    half = half_n;
    rate = rate_hz;
    div_ = divider;
    idx = 0;
    t0 = host_ms;
    pthread_mutex_unlock(&mx);
    return 0;
}

const uint16_t *capture_stream_next(uint32_t timeout_ms, uint32_t *lost)
{
    (void)timeout_ms;
    *lost = 0;
    pthread_mutex_lock(&mx);
    while (!all_idle()) {
        pthread_cond_wait(&cv, &mx);
    }
    while (!src || src_pos + half > src_n) {
        /* the input is used up and every task idle: the test may read the results */
        done = 1;
        pthread_cond_broadcast(&cv);
        pthread_cond_wait(&cv, &mx);
    }
    const uint16_t *b = src + src_pos;
    src_pos += half;
    idx++;
    /* the end of this chunk (240 MHz timer ticks with a divider) */
    host_ms = t0 + (uint32_t)(div_ ? (uint64_t)idx * half * div_ / 240000u : (uint64_t)idx * half * 1000u / rate);
    pthread_mutex_unlock(&mx);
    return b;
}

void capture_stream_stop(void) {}
uint32_t capture_stream_index(void) { return idx; }
uint32_t capture_stream_t0(void) { return t0; }
