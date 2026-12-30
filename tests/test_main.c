/* Self-checking tests. A runner task at priority 6 creates the tasks for each
 * scenario, sleeps while they run, then checks what happened. */
#include "board.h"
#include "rtos.h"

#define STACK 256u
#define TASKS 4u

static rtos_task_t tcb[TASKS], runner_tcb;
static uint32_t stacks[TASKS][STACK], runner_stack[STACK];
static int failures;

static rtos_mutex_t m1, m2;
static rtos_sem_t   sem;
static rtos_timer_t timer;

static char     order[16];
static uint32_t order_len;
static volatile uint32_t count_a, count_b, fires, isr_count;
static volatile uint8_t  seen_priority;
static volatile rtos_status_t seen_status;
static volatile bool     fpu_ok_a, fpu_ok_b;

static void check(bool ok, const char *what)
{
    board_puts(ok ? "PASS  " : "FAIL  ");
    board_puts(what);
    board_puts("\r\n");
    if (!ok) {
        failures++;
    }
}

static void mark(char c)
{
    uint32_t key = rtos_enter_critical();
    if (order_len < sizeof(order) - 1u) {
        order[order_len++] = c;
    }
    rtos_exit_critical(key);
}

static bool order_is(const char *expected)
{
    uint32_t i = 0;
    for (; expected[i] != '\0'; i++) {
        if (order[i] != expected[i]) {
            return false;
        }
    }
    return i == order_len;
}

static void reset_order(void) { order_len = 0; }

static void spawn(uint32_t slot, rtos_task_fn fn, uint8_t priority)
{
    rtos_task_create(&tcb[slot], "t", fn, NULL, priority, stacks[slot], STACK);
}

static void spin(uint32_t ticks)          /* busy work, stays runnable */
{
    uint32_t start = rtos_now();
    while (rtos_now() - start < ticks) { }
}

/* ---- priority inheritance ---- */
static void inv_low(void *arg)
{
    (void)arg;
    rtos_mutex_lock(&m1, RTOS_WAIT_FOREVER);
    spin(30);
    seen_priority = rtos_self()->priority;
    mark('L');
    rtos_mutex_unlock(&m1);
}

static void inv_medium(void *arg)
{
    (void)arg;
    rtos_delay(10);
    spin(100);
    mark('M');
}

static void inv_high(void *arg)
{
    (void)arg;
    rtos_delay(5);
    rtos_mutex_lock(&m1, RTOS_WAIT_FOREVER);
    mark('H');
    rtos_mutex_unlock(&m1);
}

/* ---- chained inheritance: high -> m2 (mid) -> m1 (low) ---- */
static void chain_low(void *arg)
{
    (void)arg;
    rtos_mutex_lock(&m1, RTOS_WAIT_FOREVER);
    spin(30);
    seen_priority = rtos_self()->priority;
    rtos_mutex_unlock(&m1);
}

static void chain_mid(void *arg)
{
    (void)arg;
    rtos_delay(5);
    rtos_mutex_lock(&m2, RTOS_WAIT_FOREVER);
    rtos_mutex_lock(&m1, RTOS_WAIT_FOREVER);
    mark('2');
    rtos_mutex_unlock(&m1);
    rtos_mutex_unlock(&m2);
}

static void chain_high(void *arg)
{
    (void)arg;
    rtos_delay(10);
    rtos_mutex_lock(&m2, RTOS_WAIT_FOREVER);
    mark('3');
    rtos_mutex_unlock(&m2);
}

/* ---- timeout removes the boost ---- */
static void to_low(void *arg)
{
    (void)arg;
    rtos_mutex_lock(&m1, RTOS_WAIT_FOREVER);
    spin(40);
    seen_priority = rtos_self()->priority;
    rtos_mutex_unlock(&m1);
}

static void to_high(void *arg)
{
    (void)arg;
    rtos_delay(5);
    seen_status = rtos_mutex_lock(&m1, 10);
}

/* ---- semaphores, round robin, FPU, ISR ---- */
static void sem_waiter_low(void *arg)
{
    (void)arg;
    rtos_sem_take(&sem, RTOS_WAIT_FOREVER);
    mark('l');
}

static void sem_waiter_high(void *arg)
{
    (void)arg;
    rtos_sem_take(&sem, RTOS_WAIT_FOREVER);
    mark('h');
}

static void rr_a(void *arg) { (void)arg; uint32_t s = rtos_now(); while (rtos_now() - s < 50u) { count_a++; } }
static void rr_b(void *arg) { (void)arg; uint32_t s = rtos_now(); while (rtos_now() - s < 50u) { count_b++; } }

static bool fpu_run(float step)
{
    float acc = 0.0f;
    uint32_t n = 0, start = rtos_now();

    while (rtos_now() - start < 50u && n < 1000000u) {
        acc += step;                     /* exact for these step sizes */
        n++;
    }
    return acc == step * (float)n;
}

static void fpu_a(void *arg) { (void)arg; fpu_ok_a = fpu_run(1.0f); }
static void fpu_b(void *arg) { (void)arg; fpu_ok_b = fpu_run(2.0f); }

void TIMER0_IRQHandler(void)
{
    board_timer_ack();
    rtos_sem_give(&sem);
}

static void isr_consumer(void *arg)
{
    (void)arg;
    while (rtos_sem_take(&sem, 20) == RTOS_OK) {
        if (++isr_count == 10u) {
            board_timer_stop();
        }
    }
}

static void on_timer(void *arg) { (void)arg; fires++; }

static void runner(void *arg)
{
    (void)arg;

    rtos_mutex_init(&m1);
    reset_order();
    spawn(0, inv_low, 1);
    spawn(1, inv_medium, 3);
    spawn(2, inv_high, 5);
    rtos_delay(200);
    check(seen_priority == 5, "low task inherits high priority");
    check(order_is("LHM"), "medium task cannot cause priority inversion");

    rtos_mutex_init(&m1);
    rtos_mutex_init(&m2);
    reset_order();
    seen_priority = 0;
    spawn(0, chain_low, 1);
    spawn(1, chain_mid, 2);
    spawn(2, chain_high, 4);
    rtos_delay(100);
    check(seen_priority == 4, "inheritance follows a chain of mutexes");
    check(order_is("23"), "chained mutexes release in order");

    rtos_mutex_init(&m1);
    seen_priority = 0;
    spawn(0, to_low, 1);
    spawn(1, to_high, 5);
    rtos_delay(100);
    check(seen_status == RTOS_TIMEOUT, "mutex lock times out");
    check(seen_priority == 1, "boost is removed after a timeout");
    check(rtos_mutex_unlock(&m1) == RTOS_ERROR, "unlocking a mutex you do not own fails");

    rtos_sem_init(&sem, 0, 2);
    reset_order();
    spawn(0, sem_waiter_low, 1);
    rtos_delay(2);
    spawn(1, sem_waiter_high, 3);
    rtos_delay(2);
    rtos_sem_give(&sem);
    rtos_delay(2);
    rtos_sem_give(&sem);
    rtos_delay(2);
    check(order_is("hl"), "semaphore wakes the highest priority waiter first");
    check(rtos_sem_give(&sem) == RTOS_OK && rtos_sem_give(&sem) == RTOS_OK &&
          rtos_sem_give(&sem) == RTOS_ERROR, "semaphore respects its maximum");
    rtos_sem_init(&sem, 0, 1);
    uint32_t before = rtos_now();
    check(rtos_sem_take(&sem, 10) == RTOS_TIMEOUT && rtos_now() - before >= 10u,
          "semaphore take times out");

    spawn(0, rr_a, 2);
    spawn(1, rr_b, 2);
    rtos_delay(100);
    check(count_a > 0 && count_b > 0, "equal priorities share the CPU");

    spawn(0, fpu_a, 2);
    spawn(1, fpu_b, 2);
    rtos_delay(150);
    check(fpu_ok_a && fpu_ok_b, "FPU registers survive preemption");

    rtos_sem_init(&sem, 0, 16);
    spawn(0, isr_consumer, 4);
    board_timer_start(1000);
    rtos_delay(100);
    check(isr_count >= 10, "interrupt gives a semaphore to a task");

    rtos_timer_init(&timer, on_timer, NULL, 10, true);
    rtos_timer_start(&timer);
    rtos_delay(55);
    rtos_timer_stop(&timer);
    check(fires == 5, "periodic timer fires on schedule");
    fires = 0;
    rtos_timer_init(&timer, on_timer, NULL, 10, false);
    rtos_timer_start(&timer);
    rtos_delay(40);
    check(fires == 1, "one-shot timer fires once");

    board_puts(failures ? "TESTS FAILED\r\n" : "ALL TESTS PASSED\r\n");
    board_exit(failures);
}

int main(void)
{
    board_init();
    rtos_init();
    rtos_task_create(&runner_tcb, "runner", runner, NULL, 6u, runner_stack, STACK);
    rtos_start(BOARD_CPU_HZ);
}
