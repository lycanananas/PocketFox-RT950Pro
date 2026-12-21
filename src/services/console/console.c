/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "console.h"
#include "board.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <stdio.h>

/* Received by DMA (DMA2 channel 1, flexible request UART4_RX) into a ring: with an interrupt per byte, now and then
 * one waited past the next byte (87 us at 115200, even at a priority above FreeRTOS' critical sections) and the UART
 * overran: a command line was lost (HIL app_state). The console task looks at the ring every 2 ms. */
#define RX_RING 1024u /* power of two; 89 ms of bytes at 115200 */
#define RX_POLL_MS 2u
#define RX_DMA DMA2_CHANNEL1

static uint8_t rx_ring[RX_RING];
static uint32_t rx_tail;            /* the console task's; the DMA writes ahead of it */
static volatile uint32_t rx_errors; /* overruns seen (a byte lost in the UART) */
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

    crm_periph_clock_enable(CRM_DMA2_PERIPH_CLOCK, TRUE);
    dma_reset(RX_DMA);
    dma_init_type d;
    dma_default_para_init(&d);
    d.peripheral_base_addr = (uint32_t)&UART4->dt;
    d.memory_base_addr = (uint32_t)rx_ring;
    d.direction = DMA_DIR_PERIPHERAL_TO_MEMORY;
    d.buffer_size = (uint16_t)RX_RING;
    d.peripheral_inc_enable = FALSE;
    d.memory_inc_enable = TRUE;
    d.peripheral_data_width = DMA_PERIPHERAL_DATA_WIDTH_BYTE;
    d.memory_data_width = DMA_MEMORY_DATA_WIDTH_BYTE;
    d.loop_mode_enable = TRUE;
    d.priority = DMA_PRIORITY_MEDIUM;
    dma_init(RX_DMA, &d);
    dma_flexible_config(DMA2, FLEX_CHANNEL1, DMA_FLEXIBLE_UART4_RX); /* DMA2 only: DMA1 keeps its fixed requests */
    rx_tail = 0;
    dma_channel_enable(RX_DMA, TRUE);
    usart_dma_receiver_enable(UART4, TRUE);
    usart_enable(UART4, TRUE);
    cur_baud = baud;

    if (!tx_lock) {
        tx_lock = xSemaphoreCreateMutex();
    }
    started = true;
}

/* where the DMA writes next */
static uint32_t rx_head(void) { return (RX_RING - dma_data_number_get(RX_DMA)) & (RX_RING - 1u); }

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
        usart_enable(UART4, FALSE);
        pin_input_pullup(PIN_UART_TX);
        pin_input_pullup(PIN_UART_RX);
        lent = true;
    } else {
        pin_set(PIN_UART_TX);
        pin_mode(PIN_UART_TX, PIN_CFG_AF_PP);
        pin_input_pullup(PIN_UART_RX);
        usart_enable(UART4, TRUE);
        rx_tail = rx_head(); /* what the paddle's pins made of it */
        lent = false;
    }
    if (rtos) {
        xSemaphoreGive(tx_lock);
    }
}

bool console_pins_lent(void) { return lent; }

int console_getc(uint32_t timeout_ms)
{
    uint32_t waited = 0;
    for (;;) {
        if (usart_flag_get(UART4, USART_ROERR_FLAG) == SET && usart_flag_get(UART4, USART_RDBF_FLAG) == RESET) {
            (void)UART4->dt; /* the status, then the data register (the DMA took its byte): clears the overrun */
            rx_errors++;
        }
        if (rx_tail != rx_head()) {
            uint8_t b = rx_ring[rx_tail];
            rx_tail = (rx_tail + 1u) & (RX_RING - 1u);
            return b;
        }
        if (timeout_ms != UINT32_MAX && waited >= timeout_ms) {
            return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(RX_POLL_MS)); /* the ring holds 512 bytes: 44 ms at 115200 */
        waited += RX_POLL_MS;
    }
}

size_t console_rx_pending(void) { return (rx_head() - rx_tail) & (RX_RING - 1u); }

void console_rx_flush(void) { rx_tail = rx_head(); }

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
