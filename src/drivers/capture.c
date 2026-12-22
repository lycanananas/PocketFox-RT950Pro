/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "capture.h"
#include "board.h"
#include "clock.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#define DMA_IRQ_PRIO 5u

uint16_t cap_buf[CAP_BUF_N];
static cap_info_t info;
static SemaphoreHandle_t done;
static volatile bool streaming;
static volatile uint32_t produced, consumed;
static uint32_t stream_half;
static volatile uint32_t stream_t1; /* tick when the first half completed */

void capture_init(void)
{
    if (!done) {
        done = xSemaphoreCreateBinary();
    }
    crm_periph_clock_enable(CRM_ADC1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR4_PERIPH_CLOCK, TRUE);
    crm_adc_clock_div_set(CRM_ADC_DIV_12); /* 120 MHz / 12 = 10 MHz, as stock */

    adc_base_config_type b;
    adc_base_default_para_init(&b);
    b.sequence_mode = FALSE;
    b.repeat_mode = FALSE;
    b.data_align = ADC_RIGHT_ALIGNMENT;
    b.ordinary_channel_length = 1;
    adc_base_config(ADC1, &b);
    adc_enable(ADC1, TRUE);
    delay_us(20);
    adc_calibration_init(ADC1);
    while (adc_calibration_init_status_get(ADC1)) {
    }
    adc_calibration_start(ADC1);
    while (adc_calibration_status_get(ADC1)) {
    }
    nvic_irq_enable(DMA1_Channel1_IRQn, DMA_IRQ_PRIO, 0);
}

void DMA1_Channel1_IRQHandler(void)
{
    BaseType_t woken = pdFALSE;
    if (streaming) {
        if (dma_flag_get(DMA1_HDT1_FLAG) == SET || dma_flag_get(DMA1_FDT1_FLAG) == SET) {
            if (produced == 0) {
                stream_t1 = xTaskGetTickCountFromISR();
            }
            produced++; /* odd: first half done, even: second half done */
            xSemaphoreGiveFromISR(done, &woken);
        }
        dma_flag_clear(DMA1_GL1_FLAG);
        portYIELD_FROM_ISR(woken);
        return;
    }
    if (dma_flag_get(DMA1_FDT1_FLAG) == SET) {
        dma_flag_clear(DMA1_GL1_FLAG);
        xSemaphoreGiveFromISR(done, &woken);
    } else {
        dma_flag_clear(DMA1_GL1_FLAG);
    }
    portYIELD_FROM_ISR(woken);
}

static void stop(void)
{
    tmr_counter_enable(TMR4, FALSE);
    dma_channel_enable(DMA1_CHANNEL1, FALSE);
    adc_ordinary_conversion_trigger_set(ADC1, ADC12_ORDINARY_TRIG_SOFTWARE, FALSE);
    adc_dma_mode_enable(ADC1, FALSE);
}

static int setup(uint32_t n, uint32_t rate_hz, uint8_t channel, bool loop);

int capture_temp_mv(void)
{
    static bool ready;
    if (!done) {
        return -1;
    }
    if (!ready) {
        taskENTER_CRITICAL(); /* ctrl2 is read-modify-written; the audio task may change it too */
        adc_tempersensor_vintrv_enable(TRUE);
        adc_preempt_channel_length_set(ADC1, 1);
        adc_preempt_channel_set(ADC1, ADC_CHANNEL_16, 1, ADC_SAMPLETIME_239_5); /* 24 us, >= 5.1 us */
        adc_preempt_conversion_trigger_set(ADC1, ADC12_PREEMPT_TRIG_SOFTWARE, TRUE);
        taskEXIT_CRITICAL();
        delay_us(100); /* sensor start-up */
        ready = true;
    }
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++) {
        adc_flag_clear(ADC1, ADC_PCCE_FLAG);
        taskENTER_CRITICAL();
        adc_preempt_software_trigger_enable(ADC1, TRUE);
        taskEXIT_CRITICAL();
        int t = 0;
        while (!adc_flag_get(ADC1, ADC_PCCE_FLAG) && t++ < 2000) {
            delay_us(1);
        }
        if (t >= 2000) {
            return -1;
        }
        sum += adc_preempt_conversion_data_get(ADC1, ADC_PREEMPT_CHANNEL_1);
    }
    return (int)((sum * 3300u + 16u * 4095u / 2u) / (16u * 4095u)); /* VDDA 3.3 V */
}

int capture_run(uint32_t n, uint32_t rate_hz, uint8_t channel)
{
    if (streaming) {
        return -1;
    }
    return setup(n, rate_hz, channel, false);
}

/* pr: the timer period in TMR_HZ ticks, 0: from rate_hz */
static int setup_pr(uint32_t n, uint32_t rate_hz, uint32_t pr, uint8_t channel, bool loop)
{
    if (pr) {
        rate_hz = (TMR_HZ + pr / 2u) / pr;
    }
    if (n == 0 || n > CAP_MAX || rate_hz < 4000u || rate_hz > 240000u || (channel != 2 && channel != 3)) {
        return -1;
    }
    if (!pr) {
        pr = (TMR_HZ + rate_hz / 2u) / rate_hz;
    }
    if (pr < 2u || pr > 65536u) {
        return -1;
    }
    if (channel == 3) {
        pin_analog(PIN_SPARE_ADC);
    }

    adc_ordinary_channel_set(ADC1, channel == 3 ? ADC_CHANNEL_3 : ADC_CHANNEL_2, 1, ADC_SAMPLETIME_28_5);
    adc_ordinary_conversion_trigger_set(ADC1, ADC12_ORDINARY_TRIG_TMR4CH4, TRUE);
    adc_dma_mode_enable(ADC1, TRUE);

    dma_reset(DMA1_CHANNEL1);
    dma_init_type d;
    dma_default_para_init(&d);
    d.peripheral_base_addr = (uint32_t)&ADC1->odt;
    d.memory_base_addr = (uint32_t)cap_buf;
    d.direction = DMA_DIR_PERIPHERAL_TO_MEMORY;
    d.buffer_size = (uint16_t)n;
    d.peripheral_inc_enable = FALSE;
    d.memory_inc_enable = TRUE;
    d.peripheral_data_width = DMA_PERIPHERAL_DATA_WIDTH_HALFWORD;
    d.memory_data_width = DMA_MEMORY_DATA_WIDTH_HALFWORD;
    d.loop_mode_enable = loop ? TRUE : FALSE;
    d.priority = DMA_PRIORITY_HIGH;
    dma_init(DMA1_CHANNEL1, &d);
    dma_flag_clear(DMA1_GL1_FLAG);
    dma_interrupt_enable(DMA1_CHANNEL1, DMA_FDT_INT, TRUE);
    if (loop) {
        dma_interrupt_enable(DMA1_CHANNEL1, DMA_HDT_INT, TRUE);
    }
    xSemaphoreTake(done, 0);
    dma_channel_enable(DMA1_CHANNEL1, TRUE);

    tmr_reset(TMR4);
    tmr_base_init(TMR4, pr - 1u, 0);
    tmr_output_config_type oc;
    tmr_output_default_para_init(&oc);
    oc.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_A;
    oc.oc_polarity = TMR_OUTPUT_ACTIVE_HIGH;
    oc.oc_output_state = TRUE;
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_4, &oc);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, pr / 2u);
    tmr_counter_enable(TMR4, TRUE);
    info.rate_hz = (TMR_HZ + pr / 2u) / pr;
    info.divider = pr;
    info.channel = channel;
    if (loop) {
        info.n = 0;
        return 0;
    }

    uint32_t wait_ms = (uint32_t)(((uint64_t)n * 1000u) / rate_hz) + 500u;
    BaseType_t ok = xSemaphoreTake(done, pdMS_TO_TICKS(wait_ms));
    stop();
    if (channel == 3) {
        pin_output(PIN_SPARE_ADC, false); /* back to its safe state */
    }
    if (ok != pdTRUE) {
        info.n = 0;
        return -2;
    }
    info.n = n;
    info.rate_hz = (TMR_HZ + pr / 2u) / pr;
    info.divider = pr;
    info.channel = channel;
    return 0;
}

cap_info_t capture_info(void) { return info; }

uint32_t capture_stream_index(void) { return consumed; }

uint32_t capture_stream_t0(void)
{
    return stream_t1 - (stream_half * 1000u + info.rate_hz / 2u) / info.rate_hz;
}

static int setup(uint32_t n, uint32_t rate_hz, uint8_t channel, bool loop)
{
    return setup_pr(n, rate_hz, 0, channel, loop);
}

int capture_stream_start(uint32_t rate_hz, uint8_t channel, uint32_t half_n)
{
    return capture_stream_start_div(0, rate_hz, channel, half_n);
}

int capture_stream_start_div(uint32_t divider, uint32_t rate_hz, uint8_t channel, uint32_t half_n)
{
    if (streaming || half_n == 0 || 2u * half_n > CAP_MAX) {
        return -1;
    }
    stream_half = half_n;
    produced = consumed = 0;
    streaming = true;
    int r = setup_pr(2u * half_n, rate_hz, divider, channel, true);
    if (r != 0) {
        streaming = false;
    }
    return r;
}

const uint16_t *capture_stream_next(uint32_t timeout_ms, uint32_t *lost)
{
    while (consumed == produced) {
        if (xSemaphoreTake(done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
            return NULL;
        }
    }
    uint32_t p = produced;
    if (p - consumed > 1u) { /* the DMA lapped the reader: skip to the newest full half */
        *lost += p - consumed - 1u;
        consumed = p - 1u;
    }
    consumed++;
    return (consumed & 1u) ? &cap_buf[0] : &cap_buf[stream_half];
}

void capture_stream_stop(void)
{
    if (!streaming) {
        return;
    }
    stop();
    dma_interrupt_enable(DMA1_CHANNEL1, DMA_HDT_INT, FALSE);
    streaming = false;
    if (info.channel == 3) {
        pin_output(PIN_SPARE_ADC, false);
    }
}
