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
PROGRAMS := build/programs/COMMAND.COM build/programs/TEST.EXE build/programs/CRASH.EXE \
	build/programs/LIBTEST.EXE build/programs/CTRLC.EXE build/programs/REBOOT.COM build/programs/TESTPIPE.EXE \
	build/programs/NVMETEST.EXE build/programs/VIDTEST.EXE

# COMMAND.COM is FreeCOM. Its messages are a "resource" at the end of the file, made by its own
# tools, which run on this computer. Its printf replaces that of our C library.
FC := freedos/freecom
FC_GEN := build/freecom/gen
FC_SRC := $(filter-out %/filefind.c $(addprefix $(FC)/suppl/src/,dbg% ee% erfc% gm_%),$(foreach d,lib cmd suppl/src riscv,$(wildcard $(FC)/$(d)/*.c))) \
	$(patsubst %,$(FC)/shell/%.c,batch cmdtable command expalias init redir ver)
FC_OBJ := $(patsubst $(FC)/%.c,build/freecom/%.o,$(FC_SRC))
FC_CFLAGS := $(filter-out -Wall -Wextra -Werror,$(PROG_CFLAGS)) -w -fsigned-char -fno-strict-aliasing \
	-DNDEBUG -iquote $(FC_GEN)/strings -I$(FC)/suppl
HOSTCC ?= gcc
LIB_OBJ := $(patsubst lib/%,build/lib/%.o,$(wildcard lib/*.c lib/*.S))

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
build/lib/%.o: lib/% Makefile
	@mkdir -p $(@D)
	$(CC) $(PROG_CFLAGS) -c $< -o $@
build/programs/%.o: programs/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(PROG_CFLAGS) -c $< -o $@
build/lib/libc.a: $(LIB_OBJ)
	@rm -f $@
	$(CROSS)ar rcs $@ $^
define program
build/programs/$(1): build/programs/$(2).o build/lib/libc.a
	$$(CC) $$(PROG_LDFLAGS) -Wl,-u,_start $$^ -lgcc -o $$@
endef
$(FC_GEN)/strings.a: $(wildcard $(FC)/strings/*.c $(FC)/strings/*.lng $(FC)/strings/*.err $(FC)/utils/mkctxt.c $(FC)/criter/context.x) Makefile
	@mkdir -p $(FC_GEN)/strings
	$(HOSTCC) -w -DGCC -I$(FC)/suppl -I$(FC)/include -o $(FC_GEN)/fixstrs $(FC)/strings/fixstrs.c
	$(HOSTCC) -w -DGCC -o $(FC_GEN)/mkctxt $(FC)/utils/mkctxt.c
	cp $(FC)/criter/context.x $(FC_GEN)/ && cd $(FC_GEN) && ./mkctxt context.x >/dev/null
	cp $(foreach l,DEFAULT english,$(FC)/strings/$(l).lng $(FC)/strings/$(l).err) $(FC_GEN)/strings/
	cd $(FC_GEN)/strings && ../fixstrs --lib english </dev/null >/dev/null
	cp $(FC_GEN)/strings/strings.h $(FC_GEN)/strings.h
	cd $(FC_GEN)/strings/strings && $(CC) $(filter-out -MMD -MP -Werror -Ilib/include,$(PROG_CFLAGS)) -w -c str*.c
	@rm -f $@
	$(CROSS)ar rcs $@ $(FC_GEN)/strings/strings/str*.o
$(FC_OBJ): build/freecom/%.o: $(FC)/%.c $(FC_GEN)/strings.a Makefile
	@mkdir -p $(@D)
	$(CC) $(FC_CFLAGS) -c $< -o $@
build/freecom/freecom.a: $(FC_OBJ)
	@rm -f $@
	$(CROSS)ar rcs $@ $^
build/programs/COMMAND.COM: build/freecom/freecom.a build/lib/libc.a
	@mkdir -p $(@D)
	$(CC) $(PROG_LDFLAGS) -Wl,-u,_start,-u,main $< $(FC_GEN)/strings.a build/lib/libc.a -lgcc -o build/freecom/command.elf
	cat build/freecom/command.elf $(FC_GEN)/strings/strings.dat > $@
$(eval $(call program,TEST.EXE,test))
$(eval $(call program,CRASH.EXE,crash))
$(eval $(call program,LIBTEST.EXE,libtest))
$(eval $(call program,CTRLC.EXE,ctrlc))
$(eval $(call program,REBOOT.COM,reboot))
$(eval $(call program,TESTPIPE.EXE,testpipe))
$(eval $(call program,NVMETEST.EXE,nvmetest))
$(eval $(call program,VIDTEST.EXE,vidtest))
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
testnvme: all			## test drive C: on the NVMe disk, with a reboot
	python3 -I board-tools/run.py --test-nvme build/kernel.img build/disk.img
testvideo: all			## check the HDMI picture with the capture device
	python3 board-tools/run.py --test-video build/kernel.img build/disk.img
formatnvme: all			## ERASE the NVMe disk and make drive C: on it
	python3 -I board-tools/run.py --format-nvme build/kernel.img build/disk.img
clean:				## remove build/
	rm -rf build
help:
	@grep -hE '^[a-z0-9 ]+:.*##' Makefile | sed 's/:.*##/:/'
.PHONY: all run test test16 test32 testnvme testvideo formatnvme clean help
-include $(FC_OBJ:.o=.d) $(LIB_OBJ:.o=.d) $(wildcard build/programs/*.d) $(OBJ:.o=.d) $(FD_OBJ:.o=.d)
