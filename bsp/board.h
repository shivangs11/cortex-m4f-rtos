#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>

#define BOARD_CPU_HZ 25000000u

void board_init(void);
void board_puts(const char *s);
void board_put_u32(uint32_t v);
/* Start TIMER0 interrupting at the given rate, at a kernel-safe priority. */
void board_timer_start(uint32_t hz);
void board_timer_ack(void);
void board_timer_stop(void);
/* End the emulation (needs QEMU's -semihosting). */
void board_exit(int failed);

#endif
