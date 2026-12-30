/* Cortex-M4F port: initial stack frame, context switch, SysTick.
 * Tasks run on PSP; the kernel and interrupts run on MSP. FPU registers are
 * saved only for tasks that have used the FPU (EXC_RETURN bit 4 clear). */
#include "rtos_internal.h"

#define SCB_SHPR2      (*(volatile uint32_t *)0xE000ED1Cu)
#define SCB_SHPR3      (*(volatile uint32_t *)0xE000ED20u)
#define SYST_CSR       (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR       (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR       (*(volatile uint32_t *)0xE000E018u)

#define EXC_RETURN_THREAD_PSP  0xFFFFFFFDu
#define XPSR_THUMB             0x01000000u

#define STR_(x) #x
#define STR(x)  STR_(x)

uint32_t *port_init_stack(uint32_t *top, rtos_task_fn fn, void *arg,
                          void (*on_exit)(void))
{
    uint32_t *sp = (uint32_t *)((uintptr_t)top & ~(uintptr_t)7u);

    /* Frame popped by hardware on exception return */
    *--sp = XPSR_THUMB;
    *--sp = (uint32_t)fn & ~1u;          /* PC */
    *--sp = (uint32_t)on_exit;           /* LR */
    *--sp = 0u;                          /* R12 */
    *--sp = 0u;                          /* R3 */
    *--sp = 0u;                          /* R2 */
    *--sp = 0u;                          /* R1 */
    *--sp = (uint32_t)arg;               /* R0 */

    /* Frame popped by PendSV: R4-R11, EXC_RETURN */
    *--sp = EXC_RETURN_THREAD_PSP;
    for (int i = 0; i < 8; i++) {
        *--sp = 0u;
    }
    return sp;
}

void port_start(uint32_t cpu_hz)
{
    /* SVCall highest; PendSV and SysTick lowest so they never preempt an ISR. */
    SCB_SHPR2 &= 0x00FFFFFFu;
    SCB_SHPR3 = (SCB_SHPR3 & 0x0000FFFFu) |
                (RTOS_KERNEL_IRQ_PRIO << 16) | (RTOS_KERNEL_IRQ_PRIO << 24);

    SYST_RVR = (cpu_hz / RTOS_TICK_HZ) - 1u;
    SYST_CVR = 0u;
    SYST_CSR = 7u;                       /* core clock, interrupt, enable */

    __asm volatile (
        "ldr r0, =0xE000ED08  \n"        /* VTOR */
        "ldr r0, [r0]         \n"
        "ldr r0, [r0]         \n"        /* initial MSP */
        "msr msp, r0          \n"
        "mov r0, #0           \n"
        "msr control, r0      \n"        /* clear any FPU context from main */
        "mov r0, #0x40        \n"        /* hold off SysTick until SVC has run */
        "msr basepri, r0      \n"
        "cpsie i              \n"
        "dsb                  \n"
        "isb                  \n"
        "svc 0                \n"
    );
}

__attribute__((naked)) void SVC_Handler(void)
{
    __asm volatile (
        "ldr r0, =rtos_current        \n"
        "ldr r0, [r0]                 \n"
        "ldr r0, [r0]                 \n"
        "ldmia r0!, {r4-r11, lr}      \n"
        "msr psp, r0                  \n"
        "mov r0, #0                   \n"
        "msr basepri, r0              \n"
        "isb                          \n"
        "bx lr                        \n"
    );
}

__attribute__((naked)) void PendSV_Handler(void)
{
    __asm volatile (
        "mrs r0, psp                  \n"
        "isb                          \n"
        "tst lr, #0x10                \n"
        "it eq                        \n"
        "vstmdbeq r0!, {s16-s31}      \n"
        "stmdb r0!, {r4-r11, lr}      \n"
        "ldr r2, =rtos_current        \n"
        "ldr r1, [r2]                 \n"
        "str r0, [r1]                 \n"
        "mov r0, #" STR(0x40) "       \n"   /* RTOS_MAX_SYSCALL_IRQ_PRIO */
        "msr basepri, r0              \n"
        "dsb                          \n"
        "isb                          \n"
        "bl rtos_switch_context       \n"
        "mov r0, #0                   \n"
        "msr basepri, r0              \n"
        "ldr r2, =rtos_current        \n"
        "ldr r1, [r2]                 \n"
        "ldr r0, [r1]                 \n"
        "ldmia r0!, {r4-r11, lr}      \n"
        "tst lr, #0x10                \n"
        "it eq                        \n"
        "vldmiaeq r0!, {s16-s31}      \n"
        "msr psp, r0                  \n"
        "isb                          \n"
        "bx lr                        \n"
    );
}

void SysTick_Handler(void)
{
    rtos_tick();
}
