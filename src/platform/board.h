/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RT-950 Pro board: pins, safe state, power, LEDs.
 *
 * Pin roles are hardware facts collected from other open RT-950 projects, cross-checked between them.
 * "(L)" = role likely, not confirmed on the bench.
 */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>
#include "at32f403a_407.h"

typedef struct {
    gpio_type *port;
    uint8_t n;
} pin_t;

#define PIN(port, n) ((pin_t){(port), (n)})

/* GPIO configuration nibbles (CFGLR/CFGHR): mode bits | type bits (AT32F403A, as gpio_init encodes them). */
#define PIN_CFG_ANALOG   0x0u
#define PIN_CFG_IN_FLOAT 0x4u
#define PIN_CFG_IN_PULL  0x8u /* pull-up or pull-down by the ODT bit */
#define PIN_CFG_OUT_PP   0x2u /* push-pull, moderate drive */
#define PIN_CFG_OUT_PP_FAST 0x3u /* push-pull, strongest drive (display bus) */
#define PIN_CFG_OUT_OD   0x6u
#define PIN_CFG_AF_PP    0xAu

static inline void pin_set(pin_t p) { p.port->scr = 1u << p.n; }
static inline void pin_clr(pin_t p) { p.port->clr = 1u << p.n; }
static inline void pin_write(pin_t p, bool v) { if (v) pin_set(p); else pin_clr(p); }
static inline bool pin_read(pin_t p) { return (p.port->idt >> p.n) & 1u; }
static inline bool pin_out_level(pin_t p) { return (p.port->odt >> p.n) & 1u; }

void pin_mode(pin_t p, uint32_t cfg);
void pin_output(pin_t p, bool level);
void pin_input_pullup(pin_t p);
void pin_input_float(pin_t p);
void pin_analog(pin_t p);

/* RF path selects (active high). The TX selects and the PA drive are only ever driven low by this firmware. */
#define PIN_VHF_RX   PIN(GPIOB, 0)
#define PIN_VHF_TX   PIN(GPIOB, 1)  /* high only while txleak.c keys (FM) */
#define PIN_UHF_RX   PIN(GPIOE, 12)
#define PIN_UHF_TX   PIN(GPIOE, 7)  /* high only while txleak.c keys (FM) */
#define PIN_HF_RX    PIN(GPIOE, 13)
#define PIN_HF_TX    PIN(GPIOE, 14) /* high only while txleak.c keys */
#define PIN_PA_DRIVE PIN(GPIOA, 5)  /* DAC2 pin, held as a low GPIO; DAC kept in reset */
#define PIN_RELAY    PIN(GPIOC, 4)  /* band relay (G6K): energised = chip 1 HF path */

/* BK4829 3-wire bus: chip 0 (VHF) and chip 1 (UHF/HF) share SCK/SDA. */
#define PIN_BK_CS0   PIN(GPIOE, 8)
#define PIN_BK_CS1   PIN(GPIOE, 15)
#define PIN_BK_SCK   PIN(GPIOE, 10)
#define PIN_BK_SDA   PIN(GPIOE, 11)

/* Si4732: bit-banged I2C (7-bit address 0x11), reset active low, antenna input path selects. */
#define PIN_SI_SCL   PIN(GPIOB, 6)
#define PIN_SI_SDA   PIN(GPIOB, 7)
#define PIN_SI_RST   PIN(GPIOA, 6)
#define PIN_SI_IN0   PIN(GPIOA, 7)  /* stock: FM 0/0, AM/SW/SSB 1/1, back to BK 1/0 */
#define PIN_SI_IN1   PIN(GPIOC, 5)

/* Audio */
#define PIN_AF_ADC   PIN(GPIOA, 2)  /* ADC1 ch2: BK4829 EARO (both chips) and Si4732 audio */
#define PIN_SPARE_ADC PIN(GPIOA, 3) /* ADC1 ch3: documented as unused; probed in tests */
#define PIN_AMP_EN0  PIN(GPIOB, 8)  /* (L) speaker amplifier */
#define PIN_AMP_EN1  PIN(GPIOE, 4)  /* (L) speaker amplifier */
#define PIN_REPEAT   PIN(GPIOA, 15) /* (L) high in stock RX: mic feeds the transmitter */
#define PIN_PC9      PIN(GPIOC, 9)  /* (L) unknown audio switch */
#define PIN_MIC_INJ  PIN(GPIOC, 12) /* DAC1 into the BK4829 mic input (stock APRS switch) */
#define PIN_ACC_ROUTE PIN(GPIOE, 1) /* (L) speaker/mic to the side connector */
#define PIN_ACC_DET  PIN(GPIOC, 15) /* (L) side connector detect, active low */

/* Power, flash, indicators */
#define PIN_POWER_HOLD PIN(GPIOA, 11) /* high = keep power */
#define PIN_POWER_SW   PIN(GPIOE, 0)  /* low = switch on */
#define PIN_FLASH_CS   PIN(GPIOB, 12)
#define PIN_LED_RED    PIN(GPIOC, 13)
#define PIN_LED_GREEN  PIN(GPIOC, 14)
/* Display: ST7789V, 240x320, 8080 8-bit bus, data on PD8-PD15 (pinout as documented publicly). */
#define PIN_LCD_WR     PIN(GPIOD, 0)
#define PIN_LCD_CS     PIN(GPIOD, 1)
#define PIN_LCD_RST    PIN(GPIOD, 2)
#define PIN_LCD_DC     PIN(GPIOD, 3)
#define PIN_LIGHT_LCD  PIN(GPIOC, 6)
#define PIN_LIGHT_KEYS PIN(GPIOB, 3)
#define PIN_GPS_PWR_N  PIN(GPIOA, 8)
#define PIN_BT_PWR     PIN(GPIOB, 9)
#define PIN_UART_TX    PIN(GPIOC, 10) /* UART4 TX, programming cable; high when idle */
#define PIN_UART_RX    PIN(GPIOC, 11)

/* First code after reset and in every fault: RF off, PA drive 0 V, amps off, chips deselected, power held.
 * Uses no RAM besides the stack (callable before .data/.bss are set up). */
void board_safe_state(void);

/* Everything else the board needs before the tasks run. */
void board_init(void);

void board_led(bool red, bool green);
bool board_power_switch_off(void);
void board_power_off(void) __attribute__((noreturn));

/* Fault: interrupts off, safe state, red LED, a message on the cable, then wait for the power switch. */
void board_fault(const char *what, uint32_t pc) __attribute__((noreturn));
void board_fault_assert(const char *file, int line) __attribute__((noreturn));

/* Audio switches the console may set (white list). */
typedef enum { SW_PE1, SW_PC9, SW_PA15, SW_AMP, SW_PC12, SW_COUNT } board_sw_t;
bool board_sw_set(board_sw_t sw, bool on);
bool board_sw_get(board_sw_t sw);
const char *board_sw_name(board_sw_t sw);

#endif
