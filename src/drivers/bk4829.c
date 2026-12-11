/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "bk4829.h"
#include "board.h"
#include "clock.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

/* Half SCK periods: reads come back about 2.25 us late on this board's data line, so 3 us for reads; writes work
 * down to 1 us, 1.5 us leaves margin (measured on three radios by another open RT-950 project). Stock uses 5 us for both. */
static uint32_t rd_ns = 3000u, wr_ns = 1500u;

typedef enum { ALIGN_NONE, ALIGN_BEFORE_FALL, ALIGN_AFTER_FALL } align_t;
static align_t align[BK_CHIPS];
static SemaphoreHandle_t bus_lock;
static volatile uint32_t refused;

static const pin_t cs_pin[BK_CHIPS] = {PIN_BK_CS0, PIN_BK_CS1};

/* Stock start-up (register, value) in its order, two halves around REG_40's deviation (low 12 bits 0x4D2).
 * REG_00 0x8000 then 0 is a soft reset; REG_10-14 the AGC table. */
static const uint16_t init_a[][2] = {
    {0x00, 0x8000}, {0x00, 0x0000}, {0x37, 0x9D1F}, {0x13, 0x03DF}, {0x12, 0x03DB}, {0x11, 0x033A}, {0x10, 0x0318},
    {0x14, 0x0210}, {0x49, 0x2AB2}, {0x7B, 0x73DC}, {0x1C, 0x07C0}, {0x1D, 0xE555}, {0x1E, 0x4C58}, {0x1F, 0x865A},
    {0x3E, 0x94C6}, {0x3F, 0x07FE}, {0x25, 0xC1BA}, {0x3A, 0x9A7C}, {0x19, 0x1041}, {0x28, 0x0B40}, {0x29, 0xAA00},
    {0x2A, 0x6600}, {0x2C, 0x0022}, {0x2F, 0x9890}, {0x53, 0x2028}, {0x7E, 0x303E}, {0x46, 0x6050}, {0x4A, 0x5430},
    {0x48, 0xB3BF}, {0x49, 0x2AB2}, {0x4A, 0x5430}, {0x4D, 0xA004}, {0x4E, 0x3815}, {0x4F, 0x3F3B}, {0x77, 0xCCEF},
    {0x7E, 0x303E},
};
static const uint16_t init_b[][2] = {
    {0x7D, 0xE912}, {0x48, 0xB3FF}, {0x74, 0xDF22}, {0x44, 0x91C1}, {0x45, 0x3040}, {0x75, 0xE61C}, {0x54, 0x91C1},
    {0x55, 0x3040},
};

#define REG_POWER   0x30u
#define REG_LDO     0x37u
#define REG_PA      0x36u
#define REG_SUBTONE 0x51u
#define POWER_AF_ONLY 0x0200u
#define POWER_RX      0xBFF1u /* VCO cal, RX chain, AF DAC, PLL, RX DSP */
#define LDO_ON        0x9D1Fu
#define LDO_RX        0x9F1Fu
#define LDO_SLEEP     0x1D00u
#define AF_OUT_BASE   0x6042u /* REG_47 without the route field, as stock writes it */
#define AF_GAIN_RX    0xB2BFu /* REG_48 in receive (stock's calibrated level) */

static void lock(void)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        xSemaphoreTake(bus_lock, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        xSemaphoreGive(bus_lock);
    }
}

void bk_bus_init(void)
{
    if (!bus_lock) {
        bus_lock = xSemaphoreCreateMutex();
    }
    pin_output(PIN_BK_CS0, true);
    pin_output(PIN_BK_CS1, true);
    pin_output(PIN_BK_SCK, false);
    pin_input_pullup(PIN_BK_SDA);
}

void bk_set_speed(uint32_t read_half_ns, uint32_t write_half_ns)
{
    rd_ns = read_half_ns < 1000u ? 1000u : read_half_ns;
    wr_ns = write_half_ns < 1000u ? 1000u : write_half_ns;
}

void bk_get_speed(uint32_t *read_half_ns, uint32_t *write_half_ns)
{
    *read_half_ns = rd_ns;
    *write_half_ns = wr_ns;
}

static inline void sda_drive(void) { pin_mode(PIN_BK_SDA, PIN_CFG_OUT_PP); }
static inline void sda_release(void) { pin_input_pullup(PIN_BK_SDA); }

static void send_bits(uint32_t v, int nbits)
{
    for (int i = nbits - 1; i >= 0; i--) {
        pin_clr(PIN_BK_SCK);
        pin_write(PIN_BK_SDA, (v >> i) & 1u);
        delay_ns(wr_ns);
        pin_set(PIN_BK_SCK);
        delay_ns(wr_ns);
    }
}

/* 17 samples: the first with SCK still high after the address, then one after each of 16 falling edges. */
static uint32_t read_samples(int n, uint8_t reg)
{
    pin_clr(PIN_BK_SCK);
    pin_clr(cs_pin[n]);
    delay_ns(wr_ns);
    pin_clr(PIN_BK_SDA);
    sda_drive();
    send_bits(0x80u | (reg & 0x7Fu), 8);
    sda_release(); /* turnaround */
    delay_ns(rd_ns);
    uint32_t bits = pin_read(PIN_BK_SDA);
    for (int k = 1; k <= 16; k++) {
        pin_clr(PIN_BK_SCK);
        delay_ns(k == 1 ? 2u * rd_ns : rd_ns);
        bits = (bits << 1) | pin_read(PIN_BK_SDA);
        if (k < 16) {
            pin_set(PIN_BK_SCK);
            delay_ns(rd_ns);
        }
    }
    pin_set(cs_pin[n]);
    pin_clr(PIN_BK_SCK);
    return bits;
}

static uint16_t raw_read(int n, uint8_t reg)
{
    uint32_t bits = read_samples(n, reg);
    return (align[n] == ALIGN_AFTER_FALL) ? (uint16_t)bits : (uint16_t)(bits >> 1);
}

static void raw_write(int n, uint8_t reg, uint16_t value)
{
    pin_clr(PIN_BK_SCK);
    pin_clr(cs_pin[n]);
    delay_ns(wr_ns);
    pin_clr(PIN_BK_SDA);
    sda_drive();
    send_bits(reg & 0x7Fu, 8);
    send_bits(value, 16);
    pin_clr(PIN_BK_SCK);
    pin_set(cs_pin[n]);
    sda_release();
}

static bool keys_transmitter(uint8_t reg, uint16_t v)
{
    return (reg == REG_POWER && (v & 0x000Eu)) || (reg == REG_PA && v != 0) || (reg == REG_SUBTONE && (v & 0x8000u));
}

static bool write_allowed(uint8_t reg, uint16_t v)
{
    if (!keys_transmitter(reg, v)) {
        return true;
    }
#if POC_TXLEAK
    return txleak_armed();
#else
    return false;
#endif
}

#if !POC_TXLEAK
bool txleak_armed(void) { return false; }
#endif

bool bk_detect(int n)
{
    if (n < 0 || n >= BK_CHIPS) {
        return false;
    }
    lock();
    uint32_t bits = read_samples(n, 0x00);
    if ((uint16_t)bits == BK_ID) {
        align[n] = ALIGN_AFTER_FALL;
    } else if ((uint16_t)(bits >> 1) == BK_ID) {
        align[n] = ALIGN_BEFORE_FALL;
    } else {
        align[n] = ALIGN_NONE;
    }
    unlock();
    return align[n] != ALIGN_NONE;
}

bool bk_present(int n) { return n >= 0 && n < BK_CHIPS && align[n] != ALIGN_NONE; }

uint16_t bk_read(int n, uint8_t reg)
{
    if (!bk_present(n)) {
        return 0;
    }
    lock();
    uint16_t v = raw_read(n, reg);
    unlock();
    return v;
}

bool bk_write(int n, uint8_t reg, uint16_t value)
{
    if (!bk_present(n)) {
        return false;
    }
    if (!write_allowed(reg, value)) {
        refused++;
        return false;
    }
    lock();
    raw_write(n, reg, value);
    unlock();
    return true;
}

uint32_t bk_refused(void) { return refused; }

static void modify(int n, uint8_t reg, uint16_t mask, uint16_t value)
{
    uint16_t v = bk_read(n, reg);
    bk_write(n, reg, (uint16_t)((v & ~mask) | (value & mask)));
}

bool bk_init(int n)
{
    if (!bk_present(n) && !bk_detect(n)) {
        return false;
    }
    /* Soft reset (the first two entries), then detect again: the read alignment may change with it, and the
     * read-modify-write of REG_40 below needs reads to be right. */
    bk_write(n, (uint8_t)init_a[0][0], init_a[0][1]);
    bk_write(n, (uint8_t)init_a[1][0], init_a[1][1]);
    if (!bk_detect(n)) {
        return false;
    }
    for (unsigned i = 2; i < sizeof init_a / sizeof init_a[0]; i++) {
        bk_write(n, (uint8_t)init_a[i][0], init_a[i][1]);
    }
    modify(n, 0x40, 0x0FFF, 0x04D2);
    for (unsigned i = 0; i < sizeof init_b / sizeof init_b[0]; i++) {
        bk_write(n, (uint8_t)init_b[i][0], init_b[i][1]);
    }
    return bk_detect(n);
}

void bk_af(int n, uint8_t route) { bk_write(n, 0x47, (uint16_t)(AF_OUT_BASE | ((route & 0xFu) << 8))); }

void bk_rx_tune(int n, uint32_t hz, bk_demod_t demod, bool narrow)
{
    bk_af(n, BK_AF_MUTE);
    bk_write(n, REG_LDO, LDO_ON);
    bk_write(n, REG_LDO, LDO_RX);
    bk_write(n, REG_POWER, 0);
    uint32_t w = hz / 10u;
    bk_write(n, 0x38, (uint16_t)w);
    bk_write(n, 0x39, (uint16_t)(w >> 16));
    bk_write(n, 0x43, narrow ? 0x4008 : 0x3028);
    if (demod == BK_AM) {
        modify(n, 0x31, 1, 1);
        bk_write(n, 0x42, 0x6F5C);
        bk_write(n, 0x2A, 0x7434);
        bk_write(n, 0x2B, 0x0500); /* RX high-pass and de-emphasis off, 3 kHz low-pass on */
    } else {
        modify(n, 0x31, 1, 0);
        bk_write(n, 0x42, 0x6B5A);
        bk_write(n, 0x2A, 0x7400);
        bk_write(n, 0x2B, 0x0000); /* every AF filter on */
    }
    bk_write(n, REG_SUBTONE, 0);
    bk_write(n, 0x48, AF_GAIN_RX);
    bk_write(n, REG_POWER, POWER_AF_ONLY);
    delay_us(50);
    bk_write(n, REG_POWER, POWER_RX);
}

void bk_off(int n)
{
    bk_af(n, BK_AF_MUTE);
    bk_write(n, REG_POWER, 0);
    bk_write(n, REG_LDO, LDO_SLEEP);
}

uint32_t bk_freq(int n)
{
    uint32_t lo = bk_read(n, 0x38), hi = bk_read(n, 0x39);
    return ((hi << 16) | lo) * 10u;
}

bk_status_t bk_status(int n)
{
    bk_status_t s;
    uint16_t rssi = bk_read(n, 0x67) & 0x1FFu;
    s.rssi_half_dbm = (int16_t)((int16_t)rssi - 320); /* dBm = rssi/2 - 160 */
    s.noise = (uint8_t)(bk_read(n, 0x65) & 0x7Fu);
    s.glitch = (uint8_t)bk_read(n, 0x63);
    s.squelch_open = (bk_read(n, 0x0C) & 2u) != 0;
    return s;
}
