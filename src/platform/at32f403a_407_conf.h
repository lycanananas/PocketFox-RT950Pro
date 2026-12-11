/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Artery library configuration: only the modules this firmware uses. */
#ifndef AT32F403A_407_CONF_H
#define AT32F403A_407_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

#if !defined HEXT_VALUE
#define HEXT_VALUE ((uint32_t)8000000) /* RT-950 Pro: 8 MHz crystal (HEXT) */
#endif
#define HEXT_STARTUP_TIMEOUT ((uint16_t)0x3000)
#define HICK_VALUE ((uint32_t)8000000)
#define LEXT_VALUE ((uint32_t)32768)

#define CRM_MODULE_ENABLED
#define TMR_MODULE_ENABLED
#define GPIO_MODULE_ENABLED
#define USART_MODULE_ENABLED
#define ADC_MODULE_ENABLED
#define DMA_MODULE_ENABLED
#define MISC_MODULE_ENABLED
#define FLASH_MODULE_ENABLED
#define DAC_MODULE_ENABLED

#include "at32f403a_407_crm.h"
#include "at32f403a_407_tmr.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_usart.h"
#include "at32f403a_407_adc.h"
#include "at32f403a_407_dma.h"
#include "at32f403a_407_misc.h"
#include "at32f403a_407_flash.h"
#include "at32f403a_407_dac.h"

#ifdef __cplusplus
}
#endif

#endif
