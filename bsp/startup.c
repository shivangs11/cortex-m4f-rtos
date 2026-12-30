/* Vector table and reset handler for QEMU's mps2-an386 (Cortex-M4F). */
#include <stdint.h>

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);

void Reset_Handler(void);
void Default_Handler(void);

#define WEAK __attribute__((weak, alias("Default_Handler")))
void NMI_Handler(void)        WEAK;
void HardFault_Handler(void)  WEAK;
void MemManage_Handler(void)  WEAK;
void BusFault_Handler(void)   WEAK;
void UsageFault_Handler(void) WEAK;
void SVC_Handler(void)        WEAK;
void DebugMon_Handler(void)   WEAK;
void PendSV_Handler(void)     WEAK;
void SysTick_Handler(void)    WEAK;
void TIMER0_IRQHandler(void)  WEAK;

__attribute__((section(".isr_vector"), used))
static void (*const vectors[16 + 32])(void) = {
    (void (*)(void))&_estack,
    Reset_Handler, NMI_Handler, HardFault_Handler, MemManage_Handler,
    BusFault_Handler, UsageFault_Handler, 0, 0, 0, 0,
    SVC_Handler, DebugMon_Handler, 0, PendSV_Handler, SysTick_Handler,
    [16 + 8] = TIMER0_IRQHandler,
};

void Reset_Handler(void)
{
    uint32_t *src = &_sidata;

    for (uint32_t *dst = &_sdata; dst < &_edata; ) {
        *dst++ = *src++;
    }
    for (uint32_t *dst = &_sbss; dst < &_ebss; ) {
        *dst++ = 0u;
    }

    /* Enable CP10/CP11 (FPU) before any floating point instruction. */
    *(volatile uint32_t *)0xE000ED88u |= (0xFu << 20);
    __asm volatile ("dsb\n isb");

    main();
    for (;;) { }
}

void Default_Handler(void)
{
    for (;;) { }
}
