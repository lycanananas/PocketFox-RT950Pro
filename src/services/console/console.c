/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "console.h"
#include "board.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <stdio.h>

#define RX_RING 512u /* power of two */
#define UART4_IRQ_PRIO 6u

static volatile uint8_t rx_ring[RX_RING];
static volatile uint32_t rx_head, rx_tail; /* head written by the ISR, tail by the console task */
static volatile uint32_t rx_errors;
static TaskHandle_t rx_waiter;
static SemaphoreHandle_t tx_lock;
static uint32_t cur_baud;
static bool started;
static volatile bool lent; /* PC10 / PC11 are the paddle's */

void console_init(uint32_t baud)
{
    crm_periph_clock_enable(CRM_UART4_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    pin_set(PIN_UART_TX);
    pin_mode(PIN_UART_TX, PIN_CFG_AF_PP);
    pin_input_pullup(PIN_UART_RX);

    usart_init(UART4, baud, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_transmitter_enable(UART4, TRUE);
    usart_receiver_enable(UART4, TRUE);
    usart_interrupt_enable(UART4, USART_RDBF_INT, TRUE);
    usart_enable(UART4, TRUE);
    cur_baud = baud;

    if (!tx_lock) {
        tx_lock = xSemaphoreCreateMutex();
    }
    nvic_irq_enable(UART4_IRQn, UART4_IRQ_PRIO, 0);
    started = true;
}

bool console_set_baud(uint32_t baud)
{
    if (baud < 9600u || baud > 921600u) {
        return false;
    }
    /* Let the last byte (the "OK" line) leave first. */
    while (usart_flag_get(UART4, USART_TDC_FLAG) == RESET) {
    }
    usart_enable(UART4, FALSE);
    usart_init(UART4, baud, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_transmitter_enable(UART4, TRUE);
    usart_receiver_enable(UART4, TRUE);
    usart_enable(UART4, TRUE);
    cur_baud = baud;
    return true;
}

uint32_t console_baud(void) { return cur_baud; }

void console_lend_pins(bool lend)
{
    if (lend == lent) {
        return;
    }
    bool rtos = started && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
    if (rtos) {
        xSemaphoreTake(tx_lock, portMAX_DELAY); /* no line half sent */
    }
    if (lend) {
        while (usart_flag_get(UART4, USART_TDC_FLAG) == RESET) {
        }
        nvic_irq_disable(UART4_IRQn);
        usart_enable(UART4, FALSE);
        pin_input_pullup(PIN_UART_TX);
        pin_input_pullup(PIN_UART_RX);
        lent = true;
    } else {
        pin_set(PIN_UART_TX);
        pin_mode(PIN_UART_TX, PIN_CFG_AF_PP);
        pin_input_pullup(PIN_UART_RX);
        usart_enable(UART4, TRUE);
        rx_tail = rx_head;
        nvic_irq_enable(UART4_IRQn, UART4_IRQ_PRIO, 0);
        lent = false;
    }
    if (rtos) {
        xSemaphoreGive(tx_lock);
    }
}

bool console_pins_lent(void) { return lent; }

void UART4_IRQHandler(void)
{
    BaseType_t woken = pdFALSE;
    if (usart_flag_get(UART4, USART_ROERR_FLAG) == SET) {
        (void)usart_data_receive(UART4); /* reading the data register after the status clears the overrun */
        rx_errors++;
    }
    while (usart_flag_get(UART4, USART_RDBF_FLAG) == SET) {
        uint8_t b = (uint8_t)usart_data_receive(UART4);
        uint32_t next = (rx_head + 1u) & (RX_RING - 1u);
        if (next == rx_tail) {
            rx_errors++;
        } else {
            rx_ring[rx_head] = b;
            rx_head = next;
        }
    }
    if (rx_waiter) {
        vTaskNotifyGiveFromISR(rx_waiter, &woken);
    }
    portYIELD_FROM_ISR(woken);
}

int console_getc(uint32_t timeout_ms)
{
    rx_waiter = xTaskGetCurrentTaskHandle(); /* before the check: a byte arriving now still notifies */
    for (;;) {
        if (rx_tail != rx_head) {
            uint8_t b = rx_ring[rx_tail];
            rx_tail = (rx_tail + 1u) & (RX_RING - 1u);
            return b;
        }
        if (timeout_ms == 0) {
            return -1;
        }
        TickType_t t = (timeout_ms == UINT32_MAX) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
        uint32_t got = ulTaskNotifyTake(pdTRUE, t);
        if (!got && rx_tail == rx_head) {
            return -1;
        }
    }
}

size_t console_rx_pending(void) { return (rx_head - rx_tail) & (RX_RING - 1u); }

void console_rx_flush(void) { rx_tail = rx_head; }

uint32_t console_rx_errors(void) { return rx_errors; }

static void put_raw(const uint8_t *p, size_t n)
{
    while (n--) {
        while (usart_flag_get(UART4, USART_TDBE_FLAG) == RESET) {
        }
        usart_data_transmit(UART4, *p++);
    }
}

void console_write(const void *buf, size_t len)
{
    bool rtos = started && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
    if (rtos) {
        xSemaphoreTake(tx_lock, portMAX_DELAY);
    }
    if (!lent) {
        put_raw(buf, len);
    }
    if (rtos) {
        xSemaphoreGive(tx_lock);
    }
}

void console_puts(const char *s)
{
    size_t n = 0;
    while (s[n]) {
        n++;
    }
    console_write(s, n);
}

void console_vprintf(const char *fmt, va_list ap)
{
    char buf[256];
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    if (n > 0) {
        console_write(buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1);
    }
}

void console_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    console_vprintf(fmt, ap);
    va_end(ap);
}

void console_panic_write(const char *s)
{
    /* The UART may not be set up (a fault before console_init): then nothing can be said. */
    if (!(CRM->apb1en & (1u << 19)) || !(UART4->ctrl1 & (1u << 13))) {
        return;
    }
    while (*s) {
        for (uint32_t n = 0; usart_flag_get(UART4, USART_TDBE_FLAG) == RESET && n < 100000u; n++) {
        }
        usart_data_transmit(UART4, (uint8_t)*s++);
    }
    for (uint32_t n = 0; usart_flag_get(UART4, USART_TDC_FLAG) == RESET && n < 100000u; n++) {
    }
}
