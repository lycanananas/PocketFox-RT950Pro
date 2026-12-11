/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Battery voltage (see battery.h). The scale, 48.2 mV per step of the 12-bit reading >> 4, is the stock firmware's,
 * as documented by other open RT-950 projects; a full pack reads about 8.3 V. */
#include "battery.h"
#include "board.h"
#include "clock.h"
#include "at32f403a_407.h"

static volatile uint16_t last_mv;
static int ready;

void battery_init(void)
{
    pin_analog(PIN(GPIOA, 1));
    crm_periph_clock_enable(CRM_ADC2_PERIPH_CLOCK, TRUE);
    crm_adc_clock_div_set(CRM_ADC_DIV_12); /* same as the audio ADC */
    adc_base_config_type b;
    adc_base_default_para_init(&b);
    b.sequence_mode = FALSE;
    b.repeat_mode = FALSE;
    b.data_align = ADC_RIGHT_ALIGNMENT;
    b.ordinary_channel_length = 1;
    adc_base_config(ADC2, &b);
    adc_ordinary_channel_set(ADC2, ADC_CHANNEL_1, 1, ADC_SAMPLETIME_239_5);
    adc_ordinary_conversion_trigger_set(ADC2, ADC12_ORDINARY_TRIG_SOFTWARE, TRUE);
    adc_enable(ADC2, TRUE);
    delay_us(20);
    adc_calibration_init(ADC2);
    while (adc_calibration_init_status_get(ADC2)) {
    }
    adc_calibration_start(ADC2);
    while (adc_calibration_status_get(ADC2)) {
    }
    ready = 1;
    battery_read_mv();
}

uint16_t battery_read_mv(void)
{
    if (!ready) {
        return 0;
    }
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) {
        adc_flag_clear(ADC2, ADC_CCE_FLAG);
        adc_ordinary_software_trigger_enable(ADC2, TRUE);
        for (int t = 0; t < 2000 && !adc_flag_get(ADC2, ADC_CCE_FLAG); t++) {
        }
        sum += adc_ordinary_conversion_data_get(ADC2);
    }
    uint32_t raw = sum / 8u;
    last_mv = (uint16_t)((raw >> 4) * 482u / 10u);
    return last_mv;
}

uint16_t battery_mv(void)
{
    return last_mv;
}

uint8_t battery_pct(uint16_t mv)
{
    if (mv <= 6800u) {
        return 0;
    }
    if (mv >= 8300u) {
        return 100;
    }
    return (uint8_t)((mv - 6800u) / 15u);
}
