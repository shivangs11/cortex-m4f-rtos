CC      = arm-none-eabi-gcc
QEMU    = qemu-system-arm

CFLAGS  = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 \
          -std=gnu11 -O2 -g -Wall -Wextra -ffunction-sections -fdata-sections \
          -Iinclude -Isrc -Ibsp
LDFLAGS = -T bsp/mps2_an386.ld -nostartfiles --specs=nano.specs \
          --specs=nosys.specs -Wl,--gc-sections

COMMON  = src/rtos.c src/port_cm4f.c bsp/startup.c bsp/board.c
QFLAGS  = -M mps2-an386 -nographic -semihosting -kernel

all: build/demo.elf build/test.elf

build/demo.elf: app/demo.c $(COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

build/test.elf: tests/test_main.c $(COMMON)
	@mkdir -p build
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

run: build/demo.elf
	$(QEMU) $(QFLAGS) $<

test: build/test.elf
	$(QEMU) $(QFLAGS) $<

clean:
	rm -rf build

.PHONY: all run test clean
