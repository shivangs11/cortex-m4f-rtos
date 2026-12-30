# Cortex-M4F preemptive RTOS

A small bare-metal RTOS in C for the ARM Cortex-M4F, with no vendor libraries or CMSIS.

## Features

- Preemptive, priority-based scheduler with 8 levels and round robin between equal priorities
- Mutexes with priority inheritance, including chains of mutexes and lock timeouts
- Counting semaphores that interrupt handlers can give
- Delays and software timers (one-shot and periodic)
- Context switching in PendSV with lazy saving of FPU registers
- BASEPRI critical sections, so the most urgent interrupts are never masked
- Stack overflow detection with a canary word

## Layout

| Path | Contents |
|---|---|
| `include/rtos.h` | Public API |
| `src/rtos.c` | Scheduler, mutexes, semaphores, timers |
| `src/port_cm4f.c` | Context switch, SysTick, initial stack frame |
| `bsp/` | Startup, linker script and drivers for QEMU `mps2-an386` |
| `app/demo.c` | Demo: timer interrupt plus tasks at different priorities |
| `tests/test_main.c` | Self-checking tests |

## Build and run

You need the Arm GNU Toolchain (`arm-none-eabi-gcc`) and QEMU (`qemu-system-arm`).

With make:

    make test
    make run

On Windows PowerShell:

    .\build.ps1 test
    .\build.ps1 run

## Interrupt priorities

Only interrupts at priority `0x40` or numerically higher may call the kernel.
From an interrupt, use `rtos_sem_give` (never a blocking call or a mutex).

## Limitations

- Tested in QEMU only, not on physical hardware.
- In QEMU, the demo's TIMER0 interrupt fires about 1.45 times as often as configured,
  measured against SysTick. A bare program without the kernel shows the same ratio.
- Timeouts and timers are kept in simple lists scanned on every tick, which suits a
  small number of tasks.
- No dynamic memory: tasks and stacks are allocated by the application.
- Mutexes are not recursive.
