#include "FreeRTOS.h"
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void) { return (void *)1; }
#define xSemaphoreTake(s, t) (pdTRUE)
#define xSemaphoreGive(s) (pdTRUE)
