# DOS for RISC-V on the JH7110 (VisionFive 2 Lite)

> **For a new Claude Code session:** read this whole file first. Check **Current status** and the
> **Progress log** (newest entry at the bottom). Continue from the first open item in the **Plan**.
> Update this file *while working* (after each step that succeeds or fails), not only at the end.

## Goal

Run DOS natively, on the bare metal of a StarFive JH7110 board: a RISC-V port of FreeDOS. No Linux
and **no x86 emulator** (decided by the user). DOS programs are RISC-V programs that we compile
ourselves. Existing x86 programs do not run, and that includes Windows 3.1: it is closed source
and cannot be recompiled. (The directory name is from the first idea.)

## Current status

| Part | Status | Notes |
| --- | --- | --- |
| Board reachable (serial, power, HDMI capture) | ✅ | see *Working with the board* |
| Step 1: own kernel, serial text, traps, timer | ✅ | `make test` passes on the board (2026-12-29) |
| Step 2: FreeDOS core on a RAM disk | ✅ | files, directories, memory, handles; FAT12, FAT16 and FAT32 |
| Step 3a: programs loaded from disk | ✅ | `INT 21h` 4B00h, nested programs, exit codes, floating point |
| Step 3b: C library and FreeCOM | ⏳ next | `COMMAND.COM` is now a small temporary shell (`programs/command.c`) |
| Disk driver, HDMI text, USB keyboard | — | steps 4 and 5 |
| Network boot (TFTP) | ✅ | `make test` loads over TFTP; serial is the fallback |

## Plan

1. [x] Stand-alone kernel started by U-Boot: serial console, traps, 18.2 Hz timer, first
       `INT 21h` functions, a test program in U-mode, reboot.
2. [x] FreeDOS core (FAT file system, memory, handles, DOS functions) with a RAM disk: list, read
       and write files.
3. [ ] Programs.
   - [x] Load RISC-V programs from disk (`INT 21h` 4Bh, PSP, environment, 4Dh)
   - [ ] C library in `lib/`: only the start-up code and the `mem*` functions exist. FreeCOM needs
         stdio, string, ctype, stdlib, `dos.h`, `io.h`, `dir.h`, `conio.h`, `setjmp`
   - [ ] FreeCOM (github.com/FDOS/freecom, ~35,000 lines of C) as `COMMAND.COM`. It has GCC support
         and an `__LP64__` type already. x86 code to replace: `shell/cswap*`, `kswap.c`,
         `loadhigh.c`, `lib/lfnfuncs.c`, `lib/lowexec.asm`, `suppl/p-gcc.h`, the other `.asm` files
4. [ ] Disk driver, so files survive a reboot. **NVMe first** (the user allows wiping it, nothing
       on it needs to be kept), SD card later.
5. [ ] HDMI text screen and USB keyboard. Register settings for the DC8200 and HDMI PHY can be
       found through `~/code/linux-drm-jh7110` (GPL code, compatible with this project).

## Design

- **Boot:** OpenSBI and U-Boot from the SPI flash stay as they are. Our kernel has a Linux `Image`
  header and is started with `booti` at `0x40200000`, in S-mode, on one hart, paging off.
- **Programs run in U-mode with paging off.** An `ecall` from S-mode goes to OpenSBI, so programs
  must be in U-mode for `ecall` to reach DOS. Without paging they can still access all memory and
  devices, as on a PC. A program that crashes is ended with exit code 255.
- **`INT n` = `ecall` with `a7 = n`.** `a0..a5` = AX BX CX DX SI DI, `a6` = flags on return (bit 0
  carry, bit 6 zero). Same function numbers as x86 DOS. Pointers are flat 64-bit addresses (DS:DX
  becomes `a3`). Results in DS and ES come back in `t0` and `t1`; `t1` is also the ES input of
  49h and 4Ah.
- **Segments are 32-bit paragraph numbers** (address / 16, type `PARA`). A far pointer result such
  as ES:BX is `t1 * 16 + a1`. Memory blocks can be larger than 1 MB, and 3Fh/40h can transfer more
  than 64 KB in one call.
- **RAM disk:** U-Boot passes the image as the initrd of `booti`; it becomes drive A:. Changes are
  lost at reboot. Boot arguments: `dostime=YYYYMMDDhhmmss` (sets the clock) and `dostest=1`.
- **FreeDOS changes:** the RISC-V code is in `freedos/kernel/kernel/riscv/` (it replaces the
  assembler files, `main.c`, `config.c` and `dsk.c`). Existing C files change as little as possible,
  mostly through macros in `hdr/portab.h`.
- **Programs** are 64-bit RISC-V ELF files (`-static-pie`, relocated by DOS) with the usual names
  `.EXE` and `.COM`; the extension does not matter. Other files, such as x86 programs, give error
  11. DOS allocates one block: PSP, image, stack (size: linker option `-z stack-size`). More memory
  comes from function 48h. Start: `a0` = address of the PSP (layout in `lib/include/dos.h`), `sp` =
  end of the block, U-mode, FPU on. The EXEC parameter block has 4 unused bytes after the
  environment segment, so that its pointers are aligned (`hdr/process.h`). The loader is
  `kernel/riscv/exec.c`, the counterpart of `task.c`.
- `INT 1Ah` function 0 gives the timer ticks in CX:DX. `INT 20h` ends a program.
- **Not there yet:** `INT 21h` 4B01h and 4B03h (load without running, overlays); INT 24h always answers "fail"; no INT 28h and INT 2Fh.
- **Internal structures** (PSP, MCB, device headers) get 64-bit pointers and so another layout than
  on x86. On-disk structures (FAT, BPB, directory entries) must keep their exact layout.
- **Why FreeDOS, not MS-DOS 4.0** (MIT): MS-DOS 4.0 has ~383,000 lines of assembler, the FreeDOS
  kernel repository ~20,000, next to ~28,000 lines of C.
- License: GPL-2.0-or-later, as FreeDOS.

## Project layout

```text
Makefile          make / make run / make test / make clean (make help)
kernel/           our kernel: entry.S (boot, traps, U-mode), console.c, trap.c (INT 21h entry), sbi.c,
                  fdt.c, ramdisk.c
freedos/kernel    submodule: github.com/Opvolger/freedos-kernel, branch riscv-support
disk/             files that are put on the RAM disk
lib/              start-up code and C library for programs
programs/         command.c (COMMAND.COM), test.c (TEST.EXE), crash.c (CRASH.EXE)
board-tools/      power, serial, U-Boot and HDMI capture tools
build/ logs/      not in git
```

**The fork:** RISC-V changes to FreeDOS go on branch `riscv-support`. Remotes in the submodule:
`origin` = the fork, `upstream` = FDOS/kernel (push disabled).

The git settings for `~/code` do not reach the submodule, because its git directory is
`.git/modules/freedos/kernel`. After a fresh clone, copy them:

```bash
git -C freedos/kernel config user.email "$(git config user.email)"
git -C freedos/kernel config core.sshCommand "$(git config core.sshCommand)"
git -C freedos/kernel remote set-url origin git@github.com:Opvolger/freedos-kernel.git
```

## Working with the board

Serial: `/dev/ttyUSB0`, 115200 baud. Tools come from `~/code/linux-drm-jh7110` unless noted.

- `make test`: build, load, run and check; ends back at the U-Boot prompt. About a minute.
  Changed sectors come back over serial, and the resulting image is checked with `fsck.fat`.
- `board-tools/mkdisk.sh out.img [KB] [12|16|32]` (new): makes a disk image, used by `make test16`
  (FAT16) and `make test32` (FAT32). Run these too after a change in the file system code.
- **Board silent, no U-Boot prompt?** If a test is stopped while the board reboots, nobody stops the
  autoboot and U-Boot starts LibreELEC, which prints nothing on serial. Use
  `board-tools/power-cycle.sh && make test`: the test must start right after power-on.
  Give `make test` 100 s: sending the changed sectors back takes up to 30 s.
- **A new program:** put `name.c` with a `main()` in `programs/`, add it to `PROGRAMS` and with
  `$(eval $(call program,NAME.EXE,name))` in the `Makefile`; it is then on drive A:.
- `make run`: the same without the checks. Then use `picocom -b 115200 /dev/ttyUSB0`.
- `board-tools/run.py` (new): loads into RAM over TFTP; if that fails over serial with YMODEM (~11 KB/s).
- `board-tools/uboot.py` (new): `python3 -I board-tools/uboot.py 'cmd1' 'cmd2'`, waits for the prompt.
- `board-tools/power.sh on|off|state`: after `off` wait **60 s** (a power station buffers).
  `board-tools/power-cycle.sh` does off, wait, on.
- `board-tools/screenshot.sh out.png`: HDMI capture.
- TFTP: container `tftp` serves this directory, build machine is `192.168.2.34`. Needs
  `sudo firewall-cmd --add-service=tftp` per session (by the user, never `--permanent`).

## Board facts

- StarFive VisionFive 2 **Lite**, 8 GB RAM at `0x40000000`; OpenSBI uses the first `0x60000` bytes.
- U-Boot 2026.10 (LibreELEC build) from SPI flash, prompt `StarFive # `, boot hart 4, SBI 3.0.
- UART0 `0x10000000`: 8250 type, registers 4 bytes apart, 32-bit access. Time base 4 MHz.
- NVMe: 477 GB, PCI `1ed0:2283`, has an old GPT with 5 partitions. **May be wiped.** Not touched yet.
- USB: XHCI, with a keyboard and mouse connected (behind two hubs).
- **Reboot:** SBI SRST hangs (`pmic_ops: cannot read pmic power register`). The kernel uses the
  JH7110 watchdog instead (`kernel/sbi.c`), which works.
- Without a network cable U-Boot says `EQOS_DMA_MODE_SWR stuck`: no clock from the PHY, not a fault.
- `booti` prints two `reserving fdt memory region failed` errors; harmless so far.

## Open questions

- Console input is polled; keys typed while a program computes can be lost after 16 bytes (UART FIFO).
  Needs the PLIC interrupt later.
- Not tested in QEMU: `qemu-system-riscv64` is not installed. The kernel is JH7110 only.

## Progress log

- **2026-12-29:** Project started. First idea was Windows 3.1 in an x86 emulator; the user chose a
  native RISC-V DOS. Compared FreeDOS and MS-DOS 4.0, chose FreeDOS.
- **2026-12-29:** Step 1 done. First run on the board worked except the reboot (SBI SRST hang);
  fixed with the watchdog. YMODEM failed at first because pyserial leaves the port non-blocking;
  `run.py` switches it to blocking for `sb`. `make test`: all checks passed.
- **2026-12-29:** FreeDOS kernel forked to `Opvolger/freedos-kernel`, branch `riscv-support` pushed
  (still equal to upstream `4102efc`), added as submodule.
- **2026-12-29:** Network cable connected: DHCP and ping work in U-Boot. TFTP gets "ICMP destination
  unreachable" (firewall on the build machine). `run.py` tries TFTP first, then serial.
- **2026-12-29:** User opened the firewall for TFTP: `make test` passes with loading over the network.
- **2026-12-29:** Step 2 done: the FreeDOS core runs on the board and `make test` passes. Fixed on
  the way: a NULL DPB in `sft_to_fnode` (x86 reads address 0 there without a fault), and the NUL
  driver answering "busy" to a non-destructive read, so reading NUL never ended. `run.py` took the
  `>` of `<DIR>` for the prompt. FAT16 (16 MB) passes too.
- **2026-12-29:** The FAT32 test (40 MB) destroyed the FAT: `ISFAT12` computes `dpb_size - 1` with
  `dpb_size` 0, which is 65535 with 16-bit integers but -1 here, so the FAT was written as FAT12.
  Fixed with a cast in `hdr/fat.h`; now FAT12, FAT16 and FAT32 all pass. Watch for this kind of bug
  in every FreeDOS file that is added.
- **2026-12-29:** Step 3a done: `COMMAND.COM`, `TEST.EXE` and `CRASH.EXE` are loaded from drive A:
  and no longer part of the kernel. All checks pass on the board (FAT12 and FAT32), including a
  program that starts itself 50 times without losing memory. A board that is on but not stopped in
  U-Boot runs LibreELEC; this cost two failed test runs.
- **2026-12-29:** Loader: a damaged ELF file could make a bounds check overflow and the kernel write
  outside the program; fixed, with a test. That test showed that `TEST.EXE` had no relocations at all
  (the compiler had removed the table), so its relocation check proved nothing; fixed too.
