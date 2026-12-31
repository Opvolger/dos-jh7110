# The board: a directory in kernel/. The programs are the same for all boards
BOARD ?= jh7110
export BOARD		# for board-tools/
K := build/$(BOARD)
include kernel/$(BOARD)/board.mk	# KERNEL_BASE; STUBS: the devices without a driver; SHARED: a board with the same drivers
CROSS ?= riscv64-linux-gnu-
CC := $(CROSS)gcc
CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-pic -fno-pie \
	-fno-stack-protector -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
	-march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax -MMD -MP
LDFLAGS := -nostdlib -static -no-pie -Wl,-T,kernel/kernel.lds -Wl,--defsym=KERNEL_BASE=$(KERNEL_BASE) -Wl,--build-id=none \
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

CFLAGS += -Ikernel -Ikernel/$(BOARD) -I$(FD)/kernel/riscv
OBJ := $(patsubst kernel/%,$(K)/%.o,$(wildcard kernel/*.c kernel/*.S kernel/$(BOARD)/*.c $(SHARED:%=kernel/%/*.c)) $(STUBS:%=kernel/stub/%.c))

# Programs: PIE without shared libraries; DOS relocates them. They may use floating point.
PROG_CFLAGS := -std=gnu11 -Os -g -Wall -Wextra -Werror -ffreestanding -fPIE -mno-relax \
	-fno-stack-protector -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
	-ffunction-sections -fdata-sections -march=rv64gc -mabi=lp64d -MMD -MP -nostdinc \
	-isystem $(shell $(CC) -print-file-name=include) -Ilib/include
PROG_LDFLAGS := -nostdlib -static-pie -Wl,--no-dynamic-linker,-z,norelro,--build-id=none \
	-Wl,--gc-sections,-s,-z,stack-size=0x10000,--hash-style=gnu
PROGRAMS := build/programs/COMMAND.COM build/programs/TEST.EXE build/programs/CRASH.EXE \
	build/programs/LIBTEST.EXE build/programs/CTRLC.EXE build/programs/REBOOT.COM build/programs/TESTPIPE.EXE \
	build/programs/NVMETEST.EXE build/programs/VIDTEST.EXE build/programs/SNDTEST.EXE build/programs/MOUSTEST.EXE \
	build/programs/DHCP.EXE build/programs/PING.EXE build/programs/HTGET.EXE
# SYSFETCH.EXE has its own repository, next to this one. Without it, it is just not on the disk image
SYSFETCH ?= ../sysfetch
ifneq ($(wildcard $(SYSFETCH)/sysfetch.c),)
PROGRAMS += build/programs/SYSFETCH.EXE
endif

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

all: $(K)/kernel.img build/disk.img games	## build the kernel and the disk image
$(K)/%.o: kernel/% Makefile kernel/$(BOARD)/board.mk
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
build/freedos/%.o: $(FD)/kernel/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(FD_CFLAGS) -c $< -o $@
$(K)/kernel.elf: $(OBJ) $(FD_OBJ) kernel/kernel.lds
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,--gc-sections $(OBJ) $(FD_OBJ) -o $@
$(K)/kernel.img: $(K)/kernel.elf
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
$(eval $(call program,SNDTEST.EXE,sndtest))
$(eval $(call program,MOUSTEST.EXE,moustest))
ifneq ($(wildcard $(SYSFETCH)/sysfetch.c),)
build/programs/sysfetch.o: $(SYSFETCH)/sysfetch.c Makefile
	@mkdir -p $(@D)
	$(CC) $(PROG_CFLAGS) -c $< -o $@
$(eval $(call program,SYSFETCH.EXE,sysfetch))
endif

# Network programs: TCP/IP (lwIP) is a library in each of them, on the packet driver of the kernel
LWIP := net/lwip/src
NET_SRC := $(patsubst $(LWIP)/%.c,%,$(wildcard $(LWIP)/core/*.c $(LWIP)/core/ipv4/*.c)) netif/ethernet apps/http/http_client
NET_OBJ := $(NET_SRC:%=build/net/lwip/%.o) build/net/port/dosnet.o build/net/port/dosudp.o
NET_CFLAGS := $(PROG_CFLAGS) -Inet/port -I$(LWIP)/include
build/net/lwip/%.o: $(LWIP)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(filter-out -Wall -Wextra -Werror,$(NET_CFLAGS)) -O2 -c $< -o $@
build/net/%.o: net/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@
build/net/libnet.a: $(NET_OBJ)
	@rm -f $@
	$(CROSS)ar rcs $@ $^
define netprogram
build/programs/$(1): build/net/$(2).o build/net/libnet.a build/lib/libc.a
	@mkdir -p $$(@D)
	$$(CC) $$(PROG_LDFLAGS) -Wl,-u,_start $$^ -lgcc -o $$@
endef
$(eval $(call netprogram,DHCP.EXE,dhcp))
$(eval $(call netprogram,PING.EXE,ping))
$(eval $(call netprogram,HTGET.EXE,htget))
.PRECIOUS: build/programs/%.o

# Doom (doomgeneric). Not on the RAM disk: it goes to build/games/, next to the WAD file of the user
DG := games/doomgeneric/doomgeneric
DOOM_SRC := am_map d_event d_items d_iwad d_loop d_main d_mode d_net doomdef doomgeneric \
	doomgeneric_riscvdos doomstat dstrings dummy f_finale f_wipe g_game hu_lib hu_stuff i_cdmus i_input \
	i_joystick i_scale i_sound i_system i_timer i_video info m_argv m_bbox m_cheat m_config m_controls \
	m_fixed m_menu m_misc m_random memio p_ceilng p_doors p_enemy p_floor p_inter p_lights p_map \
	p_maputl p_mobj p_plats p_pspr p_saveg p_setup p_sight p_spec p_switch p_telept p_tick p_user r_bsp \
	r_data r_draw r_main r_plane r_segs r_sky r_things s_sound sha1 sounds st_lib st_stuff statdump \
	tables v_video w_checksum w_file w_file_stdc w_main w_wad wi_stuff z_zone
DOOM_SRC_SOUND := i_sound_riscvdos mus2mid opl/dbopl opl/i_oplmusic opl/midifile opl/opl_queue opl/opl_riscvdos
DOOM_OBJ := $(patsubst %,build/games/doom/%.o,$(DOOM_SRC) $(DOOM_SRC_SOUND))
# __DJGPP__: the parts for DOS that doomgeneric has already
DOOM_CFLAGS := $(filter-out -Wall -Wextra -Werror -Os,$(PROG_CFLAGS)) -O2 -w -fsigned-char -fwrapv \
	-fno-strict-aliasing -D__DJGPP__ -DRISCVDOS -DFEATURE_SOUND -DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200
build/games/doom/%.o: $(DG)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(DOOM_CFLAGS) -c $< -o $@
build/games/doom/opl/%.o: DOOM_CFLAGS += -include $(DG)/opl/opl_compat.h -I$(DG)
build/games/DOOM.EXE: $(DOOM_OBJ) build/lib/libc.a
	$(CC) $(PROG_LDFLAGS) -Wl,-z,stack-size=0x100000 -Wl,-u,_start $^ -lgcc -o $@
# Quake (quakegeneric), in the same way
QG := games/quakegeneric/source
QUAKE_SRC := cd_null chase cl_demo cl_input cl_main cl_parse cl_tent cmd common console crc cvar d_edge d_fill \
	d_init d_modech d_part d_polyse d_scan d_sky d_sprite d_surf d_vars d_zpoint draw host_cmd host in_null \
	keys mathlib menu model net_dgrm net_loop net_main net_vcr nonintel pr_cmds pr_edict pr_exec r_aclip \
	r_alias r_bsp r_draw r_edge r_efrag r_light r_main r_misc r_part r_sky r_sprite r_surf r_vars sbar \
	screen sv_main sv_move sv_phys sv_user view wad world zone quakegeneric
QUAKE_SRC_DOS := quakegeneric_riscvdos vid_riscvdos sys_riscvdos snd_riscvdos snd_dma snd_mix snd_mem net_riscvdos
QUAKE_OBJ := $(patsubst %,build/games/quake/%.o,$(QUAKE_SRC) $(QUAKE_SRC_DOS))
QUAKE_CFLAGS := $(filter-out -Wall -Wextra -Werror -Os,$(PROG_CFLAGS)) -O2 -w -fsigned-char -fwrapv \
	-fno-strict-aliasing -ffp-contract=off -Dnosound=snd_nosound -DRISCVDOS -Inet/port	# nosound() is in conio.h
build/games/quake/%.o: $(QG)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(QUAKE_CFLAGS) -c $< -o $@
build/games/QUAKE.EXE: $(QUAKE_OBJ) build/net/libnet.a build/lib/libc.a
	$(CC) $(PROG_LDFLAGS) -Wl,-z,stack-size=0x200000 -Wl,-u,_start $^ -lgcc -o $@
# Quake 2 (quake2generic), in the same way. The rules of the game and the renderer are in the program
Q2 := games/quake2generic
Q2_SRC := $(patsubst $(Q2)/%.c,%,$(filter-out %/sv_null.c,$(wildcard $(patsubst %,$(Q2)/%/*.c,client qcommon server game ref_soft)))) \
	other/q_system other/glob other/vid_menu other/vid_lib null/cd_null \
	riscvdos/port_soft_riscvdos riscvdos/snd_riscvdos riscvdos/q_hunk_riscvdos riscvdos/net_riscvdos
Q2_OBJ := $(patsubst %,build/games/quake2/%.o,$(Q2_SRC))
Q2_CFLAGS := $(filter-out -Wall -Wextra -Werror -Os,$(PROG_CFLAGS)) -O2 -w -fsigned-char -fwrapv \
	-fno-strict-aliasing -fno-aggressive-loop-optimizations -ffp-contract=off -Wno-incompatible-pointer-types \
	-DRISCVDOS -Dstricmp=strcasecmp -Inet/port
build/games/quake2/%.o: $(Q2)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(Q2_CFLAGS) -c $< -o $@
build/games/QUAKE2.EXE: $(Q2_OBJ) build/net/libnet.a build/lib/libc.a
	$(CC) $(PROG_LDFLAGS) -Wl,-z,stack-size=0x400000 -Wl,-u,_start $^ -lgcc -o $@
# Tools for this computer that test the games without the board, see games/test/
build/games/dosrun: games/test/dosrun.c lib/include/dos.h
	@mkdir -p $(@D)
	$(CC) -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-tree-loop-distribute-patterns -fno-pie -no-pie \
		-static -nostdlib $< -lgcc -o $@
build/games/host: games/test/host.c $(wildcard $(DG)/*.[ch])
	$(HOSTCC) -std=gnu11 -O2 -w -fno-strict-aliasing -fwrapv $(HOST_FLAGS) -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE \
		-DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -I$(DG) \
		$(patsubst %,$(DG)/%.c,$(filter-out %_riscvdos,$(DOOM_SRC)) i_endoom) $< -lm -o $@
testgames: games build/games/dosrun build/games/host	## compare Doom demos with a build for this computer
	games/test/test.sh
games: build/games/DOOM.EXE build/games/QUAKE.EXE build/games/QUAKE2.EXE	## build the games, in build/games/
run: all			## load and run on the board (at the U-Boot prompt)
	python3 -I board-tools/run.py $(K)/kernel.img build/disk.img
test: all			## run the tests on the board and check the disk image
	python3 -I board-tools/run.py --test $(K)/kernel.img build/disk.img
test16 test32: test%: $(K)/kernel.img build/disk%.img	## the same tests with a FAT16 or FAT32 image
	python3 -I board-tools/run.py --test $^
build/disk16.img: board-tools/mkdisk.sh $(wildcard disk/*) $(PROGRAMS)
	board-tools/mkdisk.sh $@ 16384 16
build/disk32.img: board-tools/mkdisk.sh $(wildcard disk/*) $(PROGRAMS)
	board-tools/mkdisk.sh $@ 40960 32
testdisk testnvme: all		## test drive C: (NVMe disk or SD card), with a reboot
	python3 -I board-tools/run.py --test-disk $(K)/kernel.img build/disk.img
testvideo: all			## check the HDMI picture with the capture device
	python3 board-tools/run.py --test-video $(K)/kernel.img build/disk.img
testvesa: all			## the same for all VESA modes
	python3 board-tools/run.py --test-vesa $(K)/kernel.img build/disk.img
formatnvme: all			## ERASE the NVMe disk (BOARD=k1: the eMMC) and make drive C: on it
	python3 -I board-tools/run.py --format-nvme $(K)/kernel.img build/disk.img
# The WAD files are not free: they only go to build/, which is not in git. Files that do not exist are skipped
STEAM ?= $(HOME)/.local/share/Steam/steamapps/common
WADS ?= $(STEAM)/Ultimate\ Doom/base/DOOM.WAD $(STEAM)/Doom\ 2/base/DOOM2.WAD
installdoom: $(K)/kernel.img build/games/DOOM.EXE $(PROGRAMS)	## copy Doom and WAD files to C: (WADS="file.wad ...")
	board-tools/mkdoom.sh build/doom.img build/games/DOOM.EXE $(WADS)
	python3 -I board-tools/run.py --install $(K)/kernel.img build/doom.img
QUAKE ?= $(STEAM)/Quake
GAMES ?= id1
installquake: $(K)/kernel.img build/games/QUAKE.EXE $(PROGRAMS)	## copy Quake to C:\QUAKE (QUAKE=directory GAMES="id1 hipnotic rogue", or none)
	board-tools/mkquake.sh build/quake.img build/games/QUAKE.EXE "$(QUAKE)" $(GAMES)
	python3 -I board-tools/run.py --install $(K)/kernel.img build/quake.img
QUAKE2 ?= $(STEAM)/Quake\ 2
PARTS ?= pak0 more players video
installquake2: $(K)/kernel.img build/games/QUAKE2.EXE $(PROGRAMS)	## copy Quake II to C:\QUAKE2 (QUAKE2=directory PARTS="pak0 more players video", or none)
	set -e; for p in $(PARTS); do board-tools/mkquake2.sh build/quake2.img build/games/QUAKE2.EXE $(QUAKE2) $$p; \
		python3 -I board-tools/run.py --install $(K)/kernel.img build/quake2.img; done
testhost:			## test the keyboard and USB code on the build machine
	tests/run.sh
testqemu:			## test the kernel in QEMU, with models of the boards (first: tests/qemu/build.sh)
	$(MAKE) BOARD=virt
	$(MAKE) BOARD=sg2000
	$(MAKE) BOARD=cv1800b
	$(MAKE) BOARD=k1
	tests/qemu/test.sh
testsound: all			## test the HDMI sound with the capture device
	python3 -I board-tools/run.py --test-sound $(K)/kernel.img build/disk.img
installdos: $(K)/kernel.img $(K)/boot.img	## put DOS on drive C:, so that the board starts it without this computer
	python3 -I board-tools/run.py --install $^
sdfiles: $(K)/kernel.img build/disk.img	## BOARD=sg2000 or cv1800b: the files to start DOS from an SD card (BOOT_SD=boot.sd of Milk-V: also by itself), see docs/milkv-duo-s.md
	mkdir -p $(K)/sdcard/DOS
	cp $(K)/kernel.img $(K)/sdcard/DOS/KERNEL.IMG
	cp build/disk.img $(K)/sdcard/DOS/DISK.IMG
	$(if $(BOOT_SD),python3 -I board-tools/mkfit.py "$(BOOT_SD)" $(K)/kernel.img build/disk.img $(K)/sdcard/boot.sd)
	@echo "Copy $(K)/sdcard/DOS$(if $(BOOT_SD), and boot.sd (keep the old one: it starts Linux)) to the first partition of the card"
BOOT_TXT := $(firstword $(wildcard board-tools/boot-$(BOARD).txt) board-tools/boot.txt)
$(K)/boot.img: board-tools/mkdisk.sh board-tools/mkscript.py $(BOOT_TXT) $(K)/kernel.img build/disk.img
	python3 -I board-tools/mkscript.py $(BOOT_TXT) $(K)/BOOT.SCR
	board-tools/mkdisk.sh $@ 16384 16
	mmd -i $@ ::BOOT
	mcopy -i $@ $(K)/BOOT.SCR ::BOOT
	mcopy -i $@ $(K)/kernel.img ::BOOT/KERNEL.IMG
	mcopy -i $@ build/disk.img ::BOOT/DISK.IMG
clean:				## remove build/
	rm -rf build
help:
	@grep -hE '^[a-z0-9 ]+:.*##' Makefile | sed 's/:.*##/:/'
.PHONY: all games testgames run test test16 test32 testdisk testnvme testvideo testvesa testsound testhost testqemu sdfiles formatnvme installdos installdoom installquake installquake2 clean help
-include $(FC_OBJ:.o=.d) $(DOOM_OBJ:.o=.d) $(QUAKE_OBJ:.o=.d) $(Q2_OBJ:.o=.d) $(LIB_OBJ:.o=.d) $(NET_OBJ:.o=.d) $(wildcard build/net/*.d) $(wildcard build/programs/*.d) $(OBJ:.o=.d) $(FD_OBJ:.o=.d)
