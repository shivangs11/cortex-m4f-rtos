/* Portable part of the kernel: scheduler, delays, mutexes, semaphores,
 * software timers. All shared state is protected by BASEPRI critical sections. */
#include "rtos_internal.h"

#define STACK_CANARY      0xDEADC0DEu
#define MIN_STACK_WORDS   64u
#define TIMER_STACK_WORDS 256u
#define IDLE_STACK_WORDS  128u

enum { TASK_READY, TASK_BLOCKED, TASK_DEAD };

rtos_task_t *volatile rtos_current;

static rtos_list_t ready[RTOS_PRIORITIES];
static uint32_t    ready_bitmap;
static rtos_list_t delayed;
static volatile uint32_t ticks;
static bool        running;

static rtos_timer_t *timers;
static rtos_sem_t    timer_sem;
static rtos_task_t   timer_task, idle_task;
static uint32_t      timer_stack[TIMER_STACK_WORDS];
static uint32_t      idle_stack[IDLE_STACK_WORDS];

/* ---------------- circular doubly linked lists ---------------- */

static void list_insert_before(rtos_list_t *l, rtos_node_t *pos, rtos_node_t *n)
{
    if (l->head == NULL) {
        n->next = n->prev = n;
        l->head = n;
        return;
    }
    n->next = pos;
    n->prev = pos->prev;
    pos->prev->next = n;
    pos->prev = n;
}

static void list_append(rtos_list_t *l, rtos_node_t *n)
{
    list_insert_before(l, l->head, n);
}

/* Highest priority first; FIFO among equals. */
static void list_insert_by_priority(rtos_list_t *l, rtos_node_t *n)
{
    rtos_node_t *pos = l->head;

    if (pos != NULL) {
        do {
            if (n->task->priority > pos->task->priority) {
                list_insert_before(l, pos, n);
                if (pos == l->head) {
                    l->head = n;
                }
                return;
            }
            pos = pos->next;
        } while (pos != l->head);
    }
    list_append(l, n);
}

static void list_remove(rtos_list_t *l, rtos_node_t *n)
{
    if (n->next == NULL) {
        return;                              /* not linked */
    }
    if (n->next == n) {
        l->head = NULL;
    } else {
        n->prev->next = n->next;
        n->next->prev = n->prev;
        if (l->head == n) {
            l->head = n->next;
        }
    }
    n->next = n->prev = NULL;
}

/* ---------------- scheduling helpers ---------------- */

static void make_ready(rtos_task_t *t)
{
    t->state = TASK_READY;
    list_append(&ready[t->priority], &t->node);
    ready_bitmap |= 1u << t->priority;
}

static void remove_ready(rtos_task_t *t)
{
    list_remove(&ready[t->priority], &t->node);
    if (ready[t->priority].head == NULL) {
        ready_bitmap &= ~(1u << t->priority);
    }
}

static uint32_t highest_ready(void)
{
    return 31u - (uint32_t)__builtin_clz(ready_bitmap);  /* idle keeps bit 0 set */
}

static void preempt_if_needed(void)
{
    if (running && (rtos_current->state != TASK_READY ||
                    highest_ready() > rtos_current->priority)) {
        port_request_switch();
    }
}

/* Recompute a task's effective priority from its base priority and the tasks
 * waiting on mutexes it owns, then follow the chain of blocked owners. Used
 * both to boost (new waiter) and to drop (unlock or timeout). */
static void update_priority(rtos_task_t *t)
{
    while (t != NULL) {
        uint8_t p = t->base_priority;

        for (rtos_mutex_t *m = t->held; m != NULL; m = m->next_held) {
            if (m->waiters.head != NULL && m->waiters.head->task->priority > p) {
                p = m->waiters.head->task->priority;
            }
        }
        if (p == t->priority) {
            return;
        }
        if (t->state == TASK_READY) {
            remove_ready(t);
            t->priority = p;
            make_ready(t);
            return;
        }
        t->priority = p;
        if (t->wait_list != NULL) {          /* keep the wait list sorted */
            list_remove(t->wait_list, &t->node);
            list_insert_by_priority(t->wait_list, &t->node);
        }
        t = (t->blocked_on != NULL) ? t->blocked_on->owner : NULL;
    }
}

/* Block the running task. Caller holds a critical section. */
static void block_current(rtos_list_t *wait_list, uint32_t timeout)
{
    rtos_task_t *t = rtos_current;

    remove_ready(t);
    t->state = TASK_BLOCKED;
    t->wait_result = RTOS_OK;
    t->wait_list = wait_list;
    if (wait_list != NULL) {
        list_insert_by_priority(wait_list, &t->node);
    }
    if (timeout != RTOS_WAIT_FOREVER) {
        t->wake_tick = ticks + timeout;
        list_append(&delayed, &t->delay_node);
    }
    port_request_switch();                   /* taken when BASEPRI drops */
}

static void unblock(rtos_task_t *t, rtos_status_t result)
{
    if (t->wait_list != NULL) {
        list_remove(t->wait_list, &t->node);
        t->wait_list = NULL;
    }
    list_remove(&delayed, &t->delay_node);
    t->blocked_on = NULL;
    t->wait_result = result;
    make_ready(t);
}

static bool in_interrupt(void)
{
    uint32_t ipsr;
    __asm volatile ("mrs %0, ipsr" : "=r" (ipsr));
    return ipsr != 0u;
}

uint32_t rtos_enter_critical(void)
{
    uint32_t previous;
    uint32_t mask = RTOS_MAX_SYSCALL_IRQ_PRIO;

    __asm volatile ("mrs %0, basepri\n"
                    "msr basepri_max, %1\n"
                    "dsb\n isb"
                    : "=&r" (previous) : "r" (mask) : "memory");
    return previous;
}

void rtos_exit_critical(uint32_t previous)
{
    __asm volatile ("msr basepri, %0\n isb" :: "r" (previous) : "memory");
}

/* ---------------- tasks ---------------- */

static void task_exit(void)
{
    uint32_t key = rtos_enter_critical();

    /* A task must release its mutexes before returning. */
    while (rtos_current->held != NULL) {
        rtos_mutex_unlock(rtos_current->held);
    }
    remove_ready(rtos_current);
    rtos_current->state = TASK_DEAD;
    port_request_switch();
    rtos_exit_critical(key);
    for (;;) { }
}

rtos_status_t rtos_task_create(rtos_task_t *task, const char *name,
                               rtos_task_fn fn, void *arg, uint8_t priority,
                               uint32_t *stack, size_t stack_words)
{
    if (task == NULL || fn == NULL || stack == NULL ||
        priority >= RTOS_PRIORITIES || stack_words < MIN_STACK_WORDS) {
        return RTOS_ERROR;
    }

    *task = (rtos_task_t){0};
    task->name = name;
    task->base_priority = task->priority = priority;
    task->node.task = task->delay_node.task = task;
    task->stack_limit = stack;
    stack[0] = STACK_CANARY;
    task->sp = port_init_stack(stack + stack_words, fn, arg, task_exit);

    uint32_t key = rtos_enter_critical();
    make_ready(task);
    preempt_if_needed();
    rtos_exit_critical(key);
    return RTOS_OK;
}

void rtos_delay(uint32_t delay)
{
    if (delay == 0u) {
        rtos_yield();
        return;
    }
    if (delay == RTOS_WAIT_FOREVER) {
        delay--;
    }
    uint32_t key = rtos_enter_critical();
    block_current(NULL, delay);
    rtos_exit_critical(key);
}

void rtos_yield(void)
{
    uint32_t key = rtos_enter_critical();
    rtos_list_t *l = &ready[rtos_current->priority];

    l->head = l->head->next;
    port_request_switch();
    rtos_exit_critical(key);
}

uint32_t     rtos_now(void)  { return ticks; }
rtos_task_t *rtos_self(void) { return rtos_current; }

__attribute__((weak)) void rtos_stack_overflow_hook(rtos_task_t *task)
{
    (void)task;
    __asm volatile ("cpsid i");
    for (;;) { }
}

void rtos_switch_context(void)
{
    if (rtos_current->stack_limit[0] != STACK_CANARY ||
        rtos_current->sp <= rtos_current->stack_limit) {
        rtos_stack_overflow_hook(rtos_current);
    }
    rtos_current = ready[highest_ready()].head->task;
}

/* ---------------- tick ---------------- */

void rtos_tick(void)
{
    uint32_t key = rtos_enter_critical();
    ticks++;

    /* Wake expired sleepers and timed out waiters. */
    rtos_node_t *n = delayed.head;
    if (n != NULL) {
        rtos_node_t *last = n->prev;
        for (;;) {
            rtos_node_t *next = n->next;
            rtos_task_t *t = n->task;
            bool was_last = (n == last);

            if ((int32_t)(ticks - t->wake_tick) >= 0) {
                rtos_mutex_t *m = t->blocked_on;
                unblock(t, t->wait_list != NULL ? RTOS_TIMEOUT : RTOS_OK);
                if (m != NULL) {
                    update_priority(m->owner);   /* boost may no longer apply */
                }
            }
            if (was_last) {
                break;
            }
            n = next;
        }
    }

    for (rtos_timer_t *tm = timers; tm != NULL; tm = tm->next) {
        if (tm->active && (int32_t)(ticks - tm->expiry) >= 0) {
            tm->pending++;
            if (tm->periodic) {
                tm->expiry += tm->period;
            } else {
                tm->active = false;
            }
            rtos_sem_give(&timer_sem);
        }
    }

    /* Round robin among equal priorities. */
    rtos_list_t *l = &ready[rtos_current->priority];
    if (rtos_current->state == TASK_READY && l->head == &rtos_current->node) {
        l->head = l->head->next;
    }
    if (ready[highest_ready()].head->task != rtos_current) {
        port_request_switch();
    }
    rtos_exit_critical(key);
}

/* ---------------- mutex ---------------- */

static void mutex_take_ownership(rtos_mutex_t *m, rtos_task_t *t)
{
    m->owner = t;
    m->next_held = t->held;
    t->held = m;
}

void rtos_mutex_init(rtos_mutex_t *m)
{
    *m = (rtos_mutex_t){0};
}

rtos_status_t rtos_mutex_lock(rtos_mutex_t *m, uint32_t timeout)
{
    if (in_interrupt()) {
        return RTOS_ERROR;
    }

    uint32_t key = rtos_enter_critical();
    rtos_task_t *self = rtos_current;

    if (m->owner == NULL) {
        mutex_take_ownership(m, self);
        rtos_exit_critical(key);
        return RTOS_OK;
    }
    if (m->owner == self) {
        rtos_exit_critical(key);
        return RTOS_ERROR;
    }
    if (timeout == RTOS_NO_WAIT) {
        rtos_exit_critical(key);
        return RTOS_TIMEOUT;
    }

    self->blocked_on = m;
    block_current(&m->waiters, timeout);
    update_priority(m->owner);               /* priority inheritance */
    rtos_exit_critical(key);                 /* switch happens here */

    return self->wait_result;                /* OK means we now own it */
}

rtos_status_t rtos_mutex_unlock(rtos_mutex_t *m)
{
    if (in_interrupt()) {
        return RTOS_ERROR;
    }

    uint32_t key = rtos_enter_critical();
    rtos_task_t *self = rtos_current;

    if (m->owner != self) {
        rtos_exit_critical(key);
        return RTOS_ERROR;
    }

    rtos_mutex_t **link = &self->held;
    while (*link != m) {
        link = &(*link)->next_held;
    }
    *link = m->next_held;
    m->owner = NULL;

    if (m->waiters.head != NULL) {           /* hand over directly */
        rtos_task_t *next = m->waiters.head->task;
        unblock(next, RTOS_OK);
        mutex_take_ownership(m, next);
        update_priority(next);
    }
    update_priority(self);                   /* drop any inherited boost */
    preempt_if_needed();
    rtos_exit_critical(key);
    return RTOS_OK;
}

/* ---------------- semaphore ---------------- */

void rtos_sem_init(rtos_sem_t *s, uint32_t initial, uint32_t max)
{
    *s = (rtos_sem_t){0};
    s->count = initial;
    s->max = max;
}

rtos_status_t rtos_sem_take(rtos_sem_t *s, uint32_t timeout)
{
    uint32_t key = rtos_enter_critical();

    if (s->count > 0u) {
        s->count--;
        rtos_exit_critical(key);
        return RTOS_OK;
    }
    if (timeout == RTOS_NO_WAIT || in_interrupt()) {
        rtos_exit_critical(key);
        return RTOS_TIMEOUT;
    }

    rtos_task_t *self = rtos_current;
    block_current(&s->waiters, timeout);
    rtos_exit_critical(key);
    return self->wait_result;
}

rtos_status_t rtos_sem_give(rtos_sem_t *s)
{
    rtos_status_t result = RTOS_OK;
    uint32_t key = rtos_enter_critical();

    if (s->waiters.head != NULL) {
        unblock(s->waiters.head->task, RTOS_OK);
        preempt_if_needed();
    } else if (s->count < s->max) {
        s->count++;
    } else {
        result = RTOS_ERROR;
    }
    rtos_exit_critical(key);
    return result;
}

/* ---------------- software timers ---------------- */

void rtos_timer_init(rtos_timer_t *t, rtos_timer_fn cb, void *arg,
                     uint32_t period, bool periodic)
{
    /* Re-initialising a timer must first unlink it, or the list would loop. */
    uint32_t key = rtos_enter_critical();
    for (rtos_timer_t **link = &timers; *link != NULL; link = &(*link)->next) {
        if (*link == t) {
            *link = t->next;
            break;
        }
    }
    rtos_exit_critical(key);

    *t = (rtos_timer_t){0};
    t->callback = cb;
    t->arg = arg;
    t->period = period > 0u ? period : 1u;
    t->periodic = periodic;
}

void rtos_timer_start(rtos_timer_t *t)
{
    uint32_t key = rtos_enter_critical();

    if (!t->registered) {
        t->next = timers;
        timers = t;
        t->registered = true;
    }
    t->expiry = ticks + t->period;
    t->pending = 0u;
    t->active = true;
    rtos_exit_critical(key);
}

void rtos_timer_stop(rtos_timer_t *t)
{
    uint32_t key = rtos_enter_critical();
    t->active = false;
    t->pending = 0u;
    rtos_exit_critical(key);
}

static void timer_service(void *arg)
{
    (void)arg;
    for (;;) {
        rtos_sem_take(&timer_sem, RTOS_WAIT_FOREVER);
        for (rtos_timer_t *t = timers; t != NULL; t = t->next) {
            uint32_t key = rtos_enter_critical();
            bool fire = t->pending > 0u;
            if (fire) {
                t->pending--;
            }
            rtos_exit_critical(key);
            if (fire) {
                t->callback(t->arg);
            }
        }
    }
}

/* ---------------- startup ---------------- */

static void idle(void *arg)
{
    (void)arg;
    for (;;) {
        __asm volatile ("wfi");
    }
}

void rtos_init(void)
{
    rtos_sem_init(&timer_sem, 0u, UINT32_MAX);
    rtos_task_create(&idle_task, "idle", idle, NULL, 0u,
                     idle_stack, IDLE_STACK_WORDS);
    rtos_task_create(&timer_task, "timer", timer_service, NULL,
                     RTOS_PRIORITIES - 1u, timer_stack, TIMER_STACK_WORDS);
}

void rtos_start(uint32_t cpu_hz)
{
    __asm volatile ("cpsid i");
    rtos_current = ready[highest_ready()].head->task;
    running = true;
    port_start(cpu_hz);
    for (;;) { }
}
