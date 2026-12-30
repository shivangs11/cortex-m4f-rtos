/* Demo: a hardware timer interrupt feeds a high priority task through a
 * semaphore, workers of different priorities share a log through a mutex, and
 * a software timer counts heartbeats. */
#include "board.h"
#include "rtos.h"

#define STACK 256u

static rtos_task_t sensor, control, logger;
static uint32_t sensor_stack[STACK], control_stack[STACK], logger_stack[STACK];

static rtos_mutex_t log_lock;
static rtos_sem_t   sample_ready;
static rtos_timer_t heartbeat;

static volatile uint32_t samples, beats;
static volatile float    filtered;

static void log_line(const char *text, uint32_t value)
{
    rtos_mutex_lock(&log_lock, RTOS_WAIT_FOREVER);
    board_puts("[");
    board_put_u32(rtos_now());
    board_puts("] ");
    board_puts(rtos_self()->name);
    board_puts(": ");
    board_puts(text);
    board_put_u32(value);
    board_puts("\r\n");
    rtos_mutex_unlock(&log_lock);
}

void TIMER0_IRQHandler(void)
{
    board_timer_ack();
    rtos_sem_give(&sample_ready);
}

static void sensor_task(void *arg)          /* priority 5 */
{
    (void)arg;
    for (;;) {
        rtos_sem_take(&sample_ready, RTOS_WAIT_FOREVER);
        samples++;
        filtered = 0.9f * filtered + 0.1f * (float)(samples % 100u);
    }
}

static void control_task(void *arg)         /* priority 3 */
{
    (void)arg;
    for (;;) {
        rtos_delay(250u);
        log_line("filtered value = ", (uint32_t)filtered);
    }
}

static void logger_task(void *arg)          /* priority 1 */
{
    (void)arg;
    for (uint32_t i = 0; i < 5u; i++) {
        rtos_delay(500u);
        log_line("samples = ", samples);
        log_line("heartbeats = ", beats);
    }
    board_timer_stop();
    board_exit(0);
}

static void on_heartbeat(void *arg)
{
    (void)arg;
    beats++;
}

int main(void)
{
    board_init();
    board_puts("RTOS demo on Cortex-M4F\r\n");

    rtos_init();
    rtos_mutex_init(&log_lock);
    rtos_sem_init(&sample_ready, 0u, 16u);
    rtos_timer_init(&heartbeat, on_heartbeat, NULL, 100u, true);
    rtos_timer_start(&heartbeat);

    rtos_task_create(&sensor, "sensor", sensor_task, NULL, 5u, sensor_stack, STACK);
    rtos_task_create(&control, "control", control_task, NULL, 3u, control_stack, STACK);
    rtos_task_create(&logger, "logger", logger_task, NULL, 1u, logger_stack, STACK);

    board_timer_start(100u);
    rtos_start(BOARD_CPU_HZ);
}
