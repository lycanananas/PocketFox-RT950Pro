/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Vector table and reset entry for PocketFoxFT8 on the RT-950 Pro (AT32F403A). Interrupt names from Artery's
 * startup_at32f403a_407.s (BSD-3, ref/AT32F403A_407_Firmware_Library); written in C so the safe state runs
 * before RAM is initialised. Generated list; edit with care. */
#include <stdint.h>
#include "board.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
extern void __libc_init_array(void);
extern int main(void);

void Reset_Handler(void);
void Default_Handler(void);
void HardFault_Handler(void);
void NMI_Handler(void) __attribute__((weak, alias("Default_Handler")));
void MemManage_Handler(void) __attribute__((weak, alias("Default_Handler")));
void BusFault_Handler(void) __attribute__((weak, alias("Default_Handler")));
void UsageFault_Handler(void) __attribute__((weak, alias("Default_Handler")));
void SVC_Handler(void) __attribute__((weak, alias("Default_Handler")));
void DebugMon_Handler(void) __attribute__((weak, alias("Default_Handler")));
void PendSV_Handler(void) __attribute__((weak, alias("Default_Handler")));
void SysTick_Handler(void) __attribute__((weak, alias("Default_Handler")));
void WWDT_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void PVM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TAMPER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RTC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FLASH_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CRM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA1_Channel7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ADC1_2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USBFS_H_CAN1_TX_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USBFS_L_CAN1_RX0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CAN1_RX1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CAN1_SE_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT9_5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR1_BRK_TMR9_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR1_OVF_TMR10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR1_TRG_HALL_TMR11_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR1_CH_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR2_GLOBAL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR3_GLOBAL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR4_GLOBAL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C1_EVT_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C1_ERR_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C2_EVT_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C2_ERR_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI2_I2S2EXT_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXINT15_10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RTCAlarm_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USBFSWakeUp_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR8_BRK_TMR12_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR8_OVF_TMR13_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR8_TRG_HALL_TMR14_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR8_CH_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ADC3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void XMC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SDIO1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR5_GLOBAL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI3_I2S3EXT_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR6_GLOBAL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TMR7_GLOBAL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA2_Channel1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA2_Channel2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA2_Channel3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA2_Channel4_5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SDIO2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C3_EVT_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C3_ERR_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CAN2_TX_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CAN2_RX0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CAN2_RX1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CAN2_SE_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ACC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USBFS_MAPH_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USBFS_MAPL_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA2_Channel6_7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART8_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EMAC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EMAC_WKUP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));

__attribute__((section(".isr_vector"), used)) void (*const g_vectors[])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    0,
    0,
    0,
    0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,
    WWDT_IRQHandler,
    PVM_IRQHandler,
    TAMPER_IRQHandler,
    RTC_IRQHandler,
    FLASH_IRQHandler,
    CRM_IRQHandler,
    EXINT0_IRQHandler,
    EXINT1_IRQHandler,
    EXINT2_IRQHandler,
    EXINT3_IRQHandler,
    EXINT4_IRQHandler,
    DMA1_Channel1_IRQHandler,
    DMA1_Channel2_IRQHandler,
    DMA1_Channel3_IRQHandler,
    DMA1_Channel4_IRQHandler,
    DMA1_Channel5_IRQHandler,
    DMA1_Channel6_IRQHandler,
    DMA1_Channel7_IRQHandler,
    ADC1_2_IRQHandler,
    USBFS_H_CAN1_TX_IRQHandler,
    USBFS_L_CAN1_RX0_IRQHandler,
    CAN1_RX1_IRQHandler,
    CAN1_SE_IRQHandler,
    EXINT9_5_IRQHandler,
    TMR1_BRK_TMR9_IRQHandler,
    TMR1_OVF_TMR10_IRQHandler,
    TMR1_TRG_HALL_TMR11_IRQHandler,
    TMR1_CH_IRQHandler,
    TMR2_GLOBAL_IRQHandler,
    TMR3_GLOBAL_IRQHandler,
    TMR4_GLOBAL_IRQHandler,
    I2C1_EVT_IRQHandler,
    I2C1_ERR_IRQHandler,
    I2C2_EVT_IRQHandler,
    I2C2_ERR_IRQHandler,
    SPI1_IRQHandler,
    SPI2_I2S2EXT_IRQHandler,
    USART1_IRQHandler,
    USART2_IRQHandler,
    USART3_IRQHandler,
    EXINT15_10_IRQHandler,
    RTCAlarm_IRQHandler,
    USBFSWakeUp_IRQHandler,
    TMR8_BRK_TMR12_IRQHandler,
    TMR8_OVF_TMR13_IRQHandler,
    TMR8_TRG_HALL_TMR14_IRQHandler,
    TMR8_CH_IRQHandler,
    ADC3_IRQHandler,
    XMC_IRQHandler,
    SDIO1_IRQHandler,
    TMR5_GLOBAL_IRQHandler,
    SPI3_I2S3EXT_IRQHandler,
    UART4_IRQHandler,
    UART5_IRQHandler,
    TMR6_GLOBAL_IRQHandler,
    TMR7_GLOBAL_IRQHandler,
    DMA2_Channel1_IRQHandler,
    DMA2_Channel2_IRQHandler,
    DMA2_Channel3_IRQHandler,
    DMA2_Channel4_5_IRQHandler,
    SDIO2_IRQHandler,
    I2C3_EVT_IRQHandler,
    I2C3_ERR_IRQHandler,
    SPI4_IRQHandler,
    0,
    0,
    0,
    0,
    CAN2_TX_IRQHandler,
    CAN2_RX0_IRQHandler,
    CAN2_RX1_IRQHandler,
    CAN2_SE_IRQHandler,
    ACC_IRQHandler,
    USBFS_MAPH_IRQHandler,
    USBFS_MAPL_IRQHandler,
    DMA2_Channel6_7_IRQHandler,
    USART6_IRQHandler,
    UART7_IRQHandler,
    UART8_IRQHandler,
    EMAC_IRQHandler,
    EMAC_WKUP_IRQHandler,
};

/* The model tag the bootloader checks (image offsets 0x3E0 and 0x7E0, placed by ld/rt950_app.ld). */
__attribute__((section(".model_tag"), used)) const char g_model_tag[16] = "RT-950      \0\0\0";
__attribute__((section(".model_tag_boot"), used)) const char g_model_tag_boot[16] = "RT-950      \0\0\0";

void reset_c(void) __attribute__((noreturn, used));

/* Entered by the bootloader's jump (or a reset): stack set, interrupts masked, FPU on, safe state, then C. */
__attribute__((naked, noreturn)) void Reset_Handler(void)
{
    __asm volatile(
        "cpsid i              \n"
        "ldr   r0, =_estack   \n"
        "msr   msp, r0        \n"
        "ldr   r0, =0xE000ED88\n" /* CPACR: CP10/CP11 full access */
        "ldr   r1, [r0]       \n"
        "orr   r1, r1, #(0xF << 20)\n"
        "str   r1, [r0]       \n"
        "dsb                  \n"
        "isb                  \n"
        "bl    board_safe_state\n"
        "b     reset_c        \n");
}

void reset_c(void)
{
    /* The bootloader's SysTick and interrupts off, pending ones cleared. */
    SysTick->CTRL = 0;
    for (unsigned i = 0; i < 8; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;

    uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;) {
        *dst++ = *src++;
    }
    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0;
    }
    SCB->VTOR = (uint32_t)g_vectors;
    __DSB();
    __libc_init_array();
    main();
    board_fault("main returned", 0);
}

void Default_Handler(void)
{
    uint32_t ipsr = __get_IPSR();
    char what[24];
    what[0] = 'i'; what[1] = 'r'; what[2] = 'q'; what[3] = ' ';
    unsigned v = (unsigned)ipsr, k = 4;
    char digits[8]; unsigned nd = 0;
    do { digits[nd++] = (char)('0' + v % 10); v /= 10; } while (v && nd < sizeof digits);
    while (nd) what[k++] = digits[--nd];
    what[k] = 0;
    board_fault(what, 0);
}
