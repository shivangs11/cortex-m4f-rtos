#ifndef RTOS_H
#define RTOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RTOS_PRIORITIES      8u            /* 0 = idle, 7 = highest */
#define RTOS_TICK_HZ         1000u
#define RTOS_WAIT_FOREVER    0xFFFFFFFFu
#define RTOS_NO_WAIT         0u

/* Interrupt priorities (lower value = more urgent). Only interrupts at
 * RTOS_MAX_SYSCALL_IRQ_PRIO or numerically above it may call the kernel. */
#define RTOS_MAX_SYSCALL_IRQ_PRIO  0x40u
#define RTOS_KERNEL_IRQ_PRIO       0xE0u

typedef enum {
    RTOS_OK = 0,
    RTOS_TIMEOUT,
    RTOS_ERROR
} rtos_status_t;

struct rtos_task;

typedef struct rtos_node {
    struct rtos_node *next;
    struct rtos_node *prev;
    struct rtos_task *task;
} rtos_node_t;

typedef struct {
    rtos_node_t *head;
} rtos_list_t;

typedef struct rtos_mutex {
    struct rtos_task  *owner;
    rtos_list_t        waiters;      /* highest priority first */
    struct rtos_mutex *next_held;    /* other mutexes held by the owner */
} rtos_mutex_t;

typedef struct {
    uint32_t    count;
    uint32_t    max;
    rtos_list_t waiters;             /* highest priority first */
} rtos_sem_t;

typedef struct rtos_task {
    uint32_t     *sp;                /* must stay first: used by PendSV */
    uint32_t     *stack_limit;
    const char   *name;
    rtos_node_t   node;              /* ready list or wait list */
    rtos_node_t   delay_node;        /* timeout list */
    rtos_list_t  *wait_list;         /* list we are blocked on, or NULL */
    rtos_mutex_t *blocked_on;        /* mutex we are blocked on, or NULL */
    rtos_mutex_t *held;              /* mutexes we own */
    uint32_t      wake_tick;
    rtos_status_t wait_result;
    uint8_t       base_priority;
    uint8_t       priority;          /* effective, may be inherited */
    uint8_t       state;
} rtos_task_t;

typedef void (*rtos_task_fn)(void *arg);
typedef void (*rtos_timer_fn)(void *arg);

typedef struct rtos_timer {
    struct rtos_timer *next;
    rtos_timer_fn      callback;
    void              *arg;
    uint32_t           period;
    uint32_t           expiry;
    uint32_t           pending;
    bool               periodic;
    bool               active;
    bool               registered;
} rtos_timer_t;

/* Kernel and tasks */
void          rtos_init(void);
rtos_status_t rtos_task_create(rtos_task_t *task, const char *name,
                               rtos_task_fn fn, void *arg, uint8_t priority,
                               uint32_t *stack, size_t stack_words);
void          rtos_start(uint32_t cpu_hz);   /* does not return */
void          rtos_delay(uint32_t ticks);
void          rtos_yield(void);
uint32_t      rtos_now(void);
rtos_task_t  *rtos_self(void);

/* Critical sections (BASEPRI based, nestable) */
uint32_t rtos_enter_critical(void);
void     rtos_exit_critical(uint32_t previous);

/* Mutex with priority inheritance. Task context only. Not recursive. */
void          rtos_mutex_init(rtos_mutex_t *m);
rtos_status_t rtos_mutex_lock(rtos_mutex_t *m, uint32_t timeout);
rtos_status_t rtos_mutex_unlock(rtos_mutex_t *m);

/* Counting semaphore. give() is safe from interrupts. */
void          rtos_sem_init(rtos_sem_t *s, uint32_t initial, uint32_t max);
rtos_status_t rtos_sem_take(rtos_sem_t *s, uint32_t timeout);
rtos_status_t rtos_sem_give(rtos_sem_t *s);

/* Software timers. Callbacks run in the timer task at top priority. */
void rtos_timer_init(rtos_timer_t *t, rtos_timer_fn cb, void *arg,
                     uint32_t period, bool periodic);
void rtos_timer_start(rtos_timer_t *t);
void rtos_timer_stop(rtos_timer_t *t);

/* Called if a task overflows its stack. Weak; override if wanted. */
void rtos_stack_overflow_hook(rtos_task_t *task);

#endif
