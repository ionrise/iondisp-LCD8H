/* Cortex-M3 startup for MM32F103RB: vector table, .data/.bss init. */
#include <stdint.h>
#include "mm32f103.h"
#pragma GCC diagnostic ignored "-Woverride-init"  /* default fill, then specific IRQs */

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);

extern void (*const vector_table[])(void);

void Reset_Handler(void) {
    SCB_VTOR = (uint32_t)vector_table;     /* the application sits behind the bootloader */
    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;
    for (dst = &_sbss; dst < &_ebss;) *dst++ = 0;
    main();
    for (;;) {}
}

void Default_Handler(void) { for (;;) {} }

#define WEAK __attribute__((weak, alias("Default_Handler")))
void NMI_Handler(void) WEAK;
void HardFault_Handler(void) WEAK;
void MemManage_Handler(void) WEAK;
void BusFault_Handler(void) WEAK;
void UsageFault_Handler(void) WEAK;
void SVC_Handler(void) WEAK;
void PendSV_Handler(void) WEAK;
void SysTick_Handler(void) WEAK;
void UART1_IRQHandler(void) WEAK;
void UART2_IRQHandler(void) WEAK;

/* 16 core vectors + 60 IRQ slots (STM32F103 numbering; UART1=37, UART2=38) */
__attribute__((section(".isr_vector"), used))
void (*const vector_table[16 + 60])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler, NMI_Handler, HardFault_Handler, MemManage_Handler,
    BusFault_Handler, UsageFault_Handler, 0, 0, 0, 0,
    SVC_Handler, 0, 0, PendSV_Handler, SysTick_Handler,
    [16 ... 16 + 59] = Default_Handler,
    [16 + 37] = UART1_IRQHandler,
    [16 + 38] = UART2_IRQHandler,
};
