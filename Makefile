CROSS ?= riscv64-linux-gnu-
CC := $(CROSS)gcc
CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie \
	-fno-stack-protector -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
	-march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax -MMD -MP
LDFLAGS := -nostdlib -static -no-pie -Wl,-T,kernel/kernel.lds -Wl,--build-id=none \
	-Wl,--no-warn-rwx-segments

# The FreeDOS core, built with packed structures as on x86
FD := freedos/kernel
FD_SRC := blockio break chario dosfns error fatdir fatfs fattab fcbfns inthndlr ioctl memmgr \
	network newstuff nls prf strings sysclk systime
FD_CFLAGS := $(filter-out -Wall -Wextra -Werror,$(CFLAGS)) -Os -fsigned-char -fpack-struct \
	-fno-strict-aliasing -ffunction-sections -fdata-sections -DWITHFAT32 -DKERNEL -I$(FD)/hdr \
	-I$(FD)/kernel -Wno-pragmas -Wno-int-to-pointer-cast -Wno-address-of-packed-member
FD_OBJ := $(FD_SRC:%=build/freedos/%.o) \
	$(patsubst $(FD)/kernel/riscv/%.c,build/freedos/riscv/%.o,$(wildcard $(FD)/kernel/riscv/*.c))

CFLAGS += -I$(FD)/kernel/riscv
OBJ := $(patsubst kernel/%,build/%.o,$(wildcard kernel/*.c kernel/*.S))

# Programs: PIE without shared libraries; DOS relocates them. They may use floating point.
PROG_CFLAGS := -std=gnu11 -Os -g -Wall -Wextra -Werror -ffreestanding -fPIE -mno-relax \
	-fno-stack-protector -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
	-ffunction-sections -fdata-sections -march=rv64gc -mabi=lp64d -MMD -MP -nostdinc \
	-isystem $(shell $(CC) -print-file-name=include) -Ilib/include
PROG_LDFLAGS := -nostdlib -static-pie -Wl,--no-dynamic-linker,-z,norelro,--build-id=none \
	-Wl,--gc-sections,-s,-z,stack-size=0x10000,--hash-style=gnu
PROGRAMS := build/programs/COMMAND.COM build/programs/TEST.EXE build/programs/CRASH.EXE
LIB_OBJ := $(patsubst lib/%.c,build/lib/%.o,$(wildcard lib/*.c))

all: build/kernel.img build/disk.img	## build the kernel and the disk image
build/%.o: kernel/% Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@
build/freedos/%.o: $(FD)/kernel/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(FD_CFLAGS) -c $< -o $@
build/kernel.elf: $(OBJ) $(FD_OBJ) kernel/kernel.lds
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,--gc-sections $(OBJ) $(FD_OBJ) -o $@
build/kernel.img: build/kernel.elf
	$(CROSS)objcopy -O binary $< $@
build/disk.img: board-tools/mkdisk.sh $(wildcard disk/*) $(PROGRAMS)
	board-tools/mkdisk.sh $@
build/lib/%.o: lib/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(PROG_CFLAGS) -c $< -o $@
build/programs/%.o: programs/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(PROG_CFLAGS) -c $< -o $@
build/lib/libc.a: $(LIB_OBJ)
	$(CROSS)ar rcs $@ $^
define program
build/programs/$(1): build/programs/$(2).o build/lib/libc.a
	$$(CC) $$(PROG_LDFLAGS) -Wl,-u,_start $$^ -lgcc -o $$@
endef
$(eval $(call program,COMMAND.COM,command))
$(eval $(call program,TEST.EXE,test))
$(eval $(call program,CRASH.EXE,crash))
.PRECIOUS: build/programs/%.o
run: all			## load and run on the board (at the U-Boot prompt)
	python3 -I board-tools/run.py build/kernel.img build/disk.img
test: all			## run the tests on the board and check the disk image
	python3 -I board-tools/run.py --test build/kernel.img build/disk.img
test16 test32: test%: build/kernel.img build/disk%.img	## the same tests with a FAT16 or FAT32 image
	python3 -I board-tools/run.py --test $^
build/disk16.img: board-tools/mkdisk.sh $(wildcard disk/*) $(PROGRAMS)
	board-tools/mkdisk.sh $@ 16384 16
build/disk32.img: board-tools/mkdisk.sh $(wildcard disk/*) $(PROGRAMS)
	board-tools/mkdisk.sh $@ 40960 32
clean:				## remove build/
	rm -rf build
help:
	@grep -hE '^[a-z0-9 ]+:.*##' Makefile | sed 's/:.*##/:/'
.PHONY: all run test test16 test32 clean help
-include $(LIB_OBJ:.o=.d) $(wildcard build/programs/*.d) $(OBJ:.o=.d) $(FD_OBJ:.o=.d)
