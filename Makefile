CROSS ?= riscv64-linux-gnu-
CC := $(CROSS)gcc
CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie \
	-fno-stack-protector -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
	-march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax -MMD -MP
LDFLAGS := -nostdlib -static -no-pie -Wl,-T,kernel/kernel.lds -Wl,--build-id=none \
	-Wl,--no-warn-rwx-segments
OBJ := $(patsubst kernel/%,build/%.o,$(wildcard kernel/*.c kernel/*.S))

all: build/kernel.img		## build the kernel image
build/%.o: kernel/% Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@
build/kernel.elf: $(OBJ) kernel/kernel.lds
	$(CC) $(CFLAGS) $(LDFLAGS) $(OBJ) -o $@
build/kernel.img: build/kernel.elf
	$(CROSS)objcopy -O binary $< $@
run: all			## load over serial and run on the board (at the U-Boot prompt)
	python3 -I board-tools/run.py build/kernel.img
test: all			## same, with the step 1 checks
	python3 -I board-tools/run.py --test build/kernel.img
clean:				## remove build/
	rm -rf build
help:
	@grep -hE '^[a-z]+:.*##' Makefile | sed 's/:.*##/:/'
.PHONY: all run test clean help
-include $(OBJ:.o=.d)
