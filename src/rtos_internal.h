#ifndef RTOS_INTERNAL_H
#define RTOS_INTERNAL_H

#include "rtos.h"

#define SCB_ICSR          (*(volatile uint32_t *)0xE000ED04u)
#define ICSR_PENDSVSET    (1u << 28)

extern rtos_task_t *volatile rtos_current;

/* kernel -> port */
uint32_t *port_init_stack(uint32_t *top, rtos_task_fn fn, void *arg,
                          void (*on_exit)(void));
void      port_start(uint32_t cpu_hz);

/* port -> kernel */
void rtos_switch_context(void);
void rtos_tick(void);

static inline void port_request_switch(void)
{
    SCB_ICSR = ICSR_PENDSVSET;
    __asm volatile ("dsb\n isb" ::: "memory");
}

#endif
