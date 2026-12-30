/* mps2-an386 drivers: CMSDK UART0 and TIMER0. */
#include "board.h"
#include "rtos.h"

#define UART0_DATA    (*(volatile uint32_t *)0x40004000u)
#define UART0_STATE   (*(volatile uint32_t *)0x40004004u)
#define UART0_CTRL    (*(volatile uint32_t *)0x40004008u)
#define UART0_BAUDDIV (*(volatile uint32_t *)0x40004010u)

#define TIMER0_CTRL   (*(volatile uint32_t *)0x40000000u)
#define TIMER0_VALUE  (*(volatile uint32_t *)0x40000004u)
#define TIMER0_RELOAD (*(volatile uint32_t *)0x40000008u)
#define TIMER0_INTCLR (*(volatile uint32_t *)0x4000000Cu)

#define NVIC_ISER0    (*(volatile uint32_t *)0xE000E100u)
#define NVIC_IPR      ((volatile uint8_t *)0xE000E400u)
#define TIMER0_IRQN   8u

void board_init(void)
{
    UART0_BAUDDIV = BOARD_CPU_HZ / 115200u;
    UART0_CTRL = 1u;                         /* TX enable */
}

void board_puts(const char *s)
{
    while (*s != '\0') {
        while (UART0_STATE & 1u) { }         /* TX buffer full */
        UART0_DATA = (uint32_t)*s++;
    }
}

void board_put_u32(uint32_t v)
{
    char buf[11];
    char *p = &buf[10];

    *p = '\0';
    do {
        *--p = (char)('0' + v % 10u);
        v /= 10u;
    } while (v != 0u);
    board_puts(p);
}

void board_timer_start(uint32_t hz)
{
    TIMER0_RELOAD = BOARD_CPU_HZ / hz - 1u;
    TIMER0_VALUE = TIMER0_RELOAD;
    NVIC_IPR[TIMER0_IRQN] = 0x80u;           /* may call the kernel */
    NVIC_ISER0 = 1u << TIMER0_IRQN;
    TIMER0_CTRL = (1u << 3) | 1u;            /* interrupt + enable */
}

void board_timer_ack(void)  { TIMER0_INTCLR = 1u; }
void board_timer_stop(void) { TIMER0_CTRL = 0u; TIMER0_INTCLR = 1u; }

void board_exit(int failed)
{
    /* Semihosting SYS_EXIT: ApplicationExit gives status 0, anything else 1. */
    register uint32_t r0 __asm("r0") = 0x18u;
    register uint32_t r1 __asm("r1") = failed ? 0x20023u : 0x20026u;

    __asm volatile ("bkpt 0xAB" :: "r" (r0), "r" (r1) : "memory");
    for (;;) { }
}
