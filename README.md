# DOS for RISC-V

FreeDOS, ported to RISC-V, runs on the bare metal of four small RISC-V boards: the StarFive VisionFive 2 Lite, and the
Milk-V Jupiter, Duo S and Duo. With screen, sound, USB keyboard and mouse, a disk, network, Doom, Quake and Quake II. No Linux is involved, and DOS and these games are
RISC-V programs, not emulated. Old x86 DOS games run too, with a separate emulator: [rvto86](https://github.com/Opvolger/rvto86).

![SYSFETCH in DOS on the Milk-V Jupiter: board, processor, memory, screen, disk and network](docs/images/milkv-jupiter/sysfetch.png)

The boards. On all four the automatic tests pass, DOS starts by itself, and Doom, Quake and Quake II run with sound (2026-12-31):

| Board | `make BOARD=` | State |
| --- | --- | --- |
| StarFive VisionFive 2 Lite (JH7110S) | `jh7110` (the default) | **works**; HDMI picture and sound, NVMe disk, 1 Gbit/s network, Doom, Quake and Quake II. [Do it yourself](docs/visionfive-2-lite.md) |
| Milk-V Duo S (SG2000) | `sg2000` | **works**: Doom, Quake and Quake II, with the picture on an old USB 2.0 DisplayLink adapter, USB keyboard and mouse, SD card, sound with a USB sound card, network at 100 Mbit/s. [Do it yourself](docs/milkv-duo-s.md) |
| Milk-V Duo, the first one (CV1800B, 64 MB), on its IO board | `cv1800b` | **works**, with the drivers of the Duo S: Doom, Quake and Quake II in 64 MB, with the same screen, sound, SD card and network as the Duo S. [Do it yourself](docs/milkv-duo.md) |
| Milk-V Jupiter (SpacemiT K1) | `k1` | **works**, the fastest of the four: HDMI picture and sound, USB keyboard and mouse, drive C: on the eMMC, 1 Gbit/s network, Doom, Quake and Quake II. [Do it yourself](docs/milkv-jupiter.md) |
| QEMU `virt` | `virt` | serial port and RAM disk, for tests |

How fast are the games? Pictures per second in `-timedemo demo1`, with sound:

| Game | Jupiter | VisionFive 2 Lite | Duo S | Duo, 64 MB |
| --- | --- | --- | --- | --- |
| Doom, 320x200 | 348 | 286 | 71 | 70 |
| Doom II, 320x200 | 293 | 254 | 69 | 66 |
| Quake, 320x240 | 204 | 157 | 43 | 41 |
| Quake, 640x480 | 100 | 66 | 25 | 24 |
| Quake II, 320x240 | 133 | 101 | 32 | 31 |
| Quake II, 640x480 | 74 | 48 | 20 | 19 |

The Jupiter and the VisionFive have HDMI; the two Duo boards send each picture over USB 2.0. More sizes: [the Jupiter](docs/milkv-jupiter.md#speed), [the Duo and Duo S](docs/milkv-duo.md#speed), and [the VisionFive](docs/visionfive-2-lite.md).

**Want to try it? See [Try it yourself](#try-it-yourself).** What is what, with diagrams: [How it works](#how-it-works). The rest of this file is the plan, the design
and the diary of the project. Most of the work was done by Claude Code, with the owner of the board.

> **For a new Claude Code session:** read this whole file first. Check **Current status** and the
> **Progress log** (newest entry at the bottom). Continue from the first open item in the **Plan**.
> Update this file *while working* (after each step that succeeds or fails), not only at the end.

## Goal

Run DOS natively, on the bare metal of a StarFive JH7110 board: a RISC-V port of FreeDOS, with the
screen, sound, keyboard, mouse and disk of the board, good enough to play Doom, Doom II, Quake and Quake II. No Linux and
**no x86 emulator** in DOS itself (decided by the user). DOS programs are RISC-V programs that we compile ourselves.
Existing x86 programs run only in [rvto86](https://github.com/Opvolger/rvto86), a separate program in a repository of its
own (asked by the user on 2026-12-31).

Since 2026-12-30 also on other RISC-V boards (asked by the user): one source for all, the same programs, and for each board a
directory with its drivers.

## Current status

| Part | Status | Notes |
| --- | --- | --- |
| Board reachable (serial, power, HDMI capture) | ✅ | see *Working with the board* |
| Step 1: own kernel, serial text, traps, timer | ✅ | `make test` passes on the board (2026-12-29) |
| Step 2: FreeDOS core on a RAM disk | ✅ | files, directories, memory, handles; FAT12, FAT16 and FAT32 |
| Step 3a: programs loaded from disk | ✅ | `INT 21h` 4B00h, nested programs, exit codes, floating point |
| Step 3b: C library and FreeCOM | ✅ | FreeCOM 0.87 is `COMMAND.COM`: batch files, pipes, history, Tab; Ctrl-C works |
| Step 4: NVMe disk, drive C: | ✅ | 298 MB/s read, 85 MB/s write; files are still right after a reboot |
| Step 5: screen (HDMI) | ✅ | 80x25 text; VGA mode 13h; VESA modes from 320x240 to 1280x1024 with 256 colours or true colour, all 60 Hz; checked with the capture device |
| Step 6: keyboard and mouse (USB) | ✅ | tried by the user in DOS and Doom, also unplugging and plugging in again |
| Step 7: sound (HDMI) | ✅ | 48 kHz stereo, `INT 66h`, beep; checked with the capture device |
| Step 8: Doom and Doom II | ✅ | Doom runs on the board with picture and sound: `-timedemo demo1` gives 282 pictures/s with sound, Doom II 250. Playable with keys over serial |
| Step 9: Quake | ✅ | with sound, 320x240 to 1280x1024; `-timedemo demo1`: 65 pictures/s at 640x480, 28 at 1024x768. Played by the user with keyboard and mouse on the Duo S and the Duo |
| Step 10: Quake II | ✅ | with sound and films, 320x240 to 1280x1024; `-timedemo demo1`: 48 pictures/s at 640x480, 23 at 1024x768. No music yet |
| Step 11: network | 🔶 | `DHCP`, `PING` and `HTGET` (39 MB/s from a web server to C:) work on the board at 1 Gbit/s. Quake II on the board joins a server on a PC (59 pictures/s, ping 16 ms); Quake and Quake II on the board are the server for a player on a PC. Doom: not yet |
| Step 12: system information, like `neofetch` | ✅ | `SYSFETCH`, one source for RISC-V DOS and FreeDOS on x86, in [a repository of its own](https://github.com/Opvolger/sysfetch); works on all four boards (2026-12-31) and in QEMU |
| Step 13: several boards, Milk-V Duo S | ✅ | the Duo S starts DOS from its SD card; Doom, Quake and Quake II played by the user on a DisplayLink screen (2026-12-30). SD card 17-19 MB/s read, 10 MB/s write. All tests pass on the VisionFive with the split kernel. Merged into `main` |
| Step 14: Milk-V Jupiter | ✅ | started on the board (2026-12-30), serial port and RAM disk. On the board `make test` passes, HDMI and USB work and the speed of the games is measured (2026-12-31). Drive C: on the eMMC has the games. DOS starts by itself, with sound over HDMI, and the user played Doom, Quake and Quake II with sound (2026-12-31) |
| Step 15: Milk-V Duo (64 MB) | ✅ | `make test` and `testdisk` pass on the board (2026-12-31); Doom, Quake and Quake II played by the user (2026-12-30) |
| Network boot (TFTP) | ✅ | `make test` loads over TFTP; serial is the fallback |

## Try it yourself

First get the source and build it, then go on with the document of your board. Each has the parts, the cables, the installation, the games
and what can go wrong.

| Board | Document | Build |
| --- | --- | --- |
| StarFive VisionFive 2 Lite | [docs/visionfive-2-lite.md](docs/visionfive-2-lite.md) | `make -j8` |
| Milk-V Duo S | [docs/milkv-duo-s.md](docs/milkv-duo-s.md) | `make -j8 BOARD=sg2000` |
| Milk-V Duo, 64 MB, on its IO board | [docs/milkv-duo.md](docs/milkv-duo.md) | `make -j8 BOARD=cv1800b` |
| Milk-V Jupiter | [docs/milkv-jupiter.md](docs/milkv-jupiter.md) | `make -j8 BOARD=k1` |

### Get the source and build it

Fedora:

```bash
sudo dnf install git make gcc gcc-riscv64-linux-gnu mtools dosfstools util-linux lrzsz picocom python3-pyserial
git clone https://github.com/Opvolger/dos-riscv.git
cd dos-riscv
git submodule update --init
make -j8
```

On Debian or Ubuntu the names are `gcc-riscv64-linux-gnu` and `python3-serial`, the others are the same (not tested).
`make help` lists all targets.

`SYSFETCH` (system information with a logo) has [its own repository](https://github.com/Opvolger/sysfetch). If that is next to this one, in `../sysfetch` or at
`make SYSFETCH=<directory>`, it is built too and comes on drive A:. Without it everything else works.

To write a program of your own, see [Compile your own code](#compile-your-own-code).

To load DOS over the network from
this computer (`make run`, `make test`), see *Prepare loading* in the document of the VisionFive; it is the same for every board.

### Network

`dhcp`, `ping`, `htget` and playing Quake with others work in the same way on all of them: [docs/network.md](docs/network.md#use-it).

## How it works

### From power on to Doom

```mermaid
flowchart TD
    subgraph SPI["In the SPI flash of the board (not changed)"]
        SPL["U-Boot SPL<br/>switches on the RAM"] --> SBI["OpenSBI<br/>stays in the background, below our kernel"]
        SBI --> UB["U-Boot<br/>looks for something to start: bootflow scan"]
    end

    UB -->|"reads from the NVMe disk"| SCR["C:\BOOT\BOOT.SCR<br/>start script"]
    SCR -->|"loads"| KIMG["C:\BOOT\KERNEL.IMG"]
    SCR -->|"loads"| DIMG["C:\BOOT\DISK.IMG<br/>becomes RAM disk A:"]
    KIMG -->|"booti"| KERNEL

    subgraph KERNEL["KERNEL.IMG: one file, two parts"]
        HW["<b>Our own kernel</b> (kernel/)<br/>takes the place of the PC BIOS and the drivers:<br/>HDMI, clock, serial port, sound, USB, NVMe"]
        HW --> FD["<b>FreeDOS kernel</b> (freedos/kernel)<br/>the real DOS: files, directories, memory,<br/>starting programs, INT 21h"]
    end

    FD -->|"starts A:\COMMAND.COM"| FC["<b>FreeCOM</b> (freedos/freecom)<br/>the command line: prompt, DIR, COPY, batch files"]
    DIMG -.->|"contains"| FC
    FC -->|"runs"| AUTO["A:\AUTOEXEC.BAT"]
    AUTO --> PROMPT["A:\> prompt"]
    PROMPT -->|"you type: doom"| DOOM["<b>Doom</b> (games/doomgeneric)<br/>C:\DOOM\DOOM.EXE + DOOM.WAD"]

    classDef flash fill:#e5e7eb,stroke:#6b7280,color:#111827
    classDef ours fill:#dbeafe,stroke:#2563eb,color:#111827
    classDef dos fill:#dcfce7,stroke:#16a34a,color:#111827
    classDef prog fill:#ffedd5,stroke:#ea580c,color:#111827
    class SPL,SBI,UB flash
    class SCR,KIMG,DIMG,HW ours
    class FD,FC,AUTO,PROMPT dos
    class DOOM prog
```

Grey was already on the board, blue was written for this project, green is FreeDOS and orange is Doom. Quake starts in the same way.

### Who does what while a program runs

A program does not have to know the hardware. It asks DOS or the "BIOS" with an interrupt number, as on an old
PC. On x86 that is the instruction `INT 21h`; here it is the RISC-V instruction `ecall` with 21h in register `a7`.

```mermaid
flowchart TD
    subgraph U["Programs (U-mode)"]
        FC["FreeCOM"]
        DOOM["Doom"]
        OWN["Your own program"]
    end
    LIB["C library (lib/)<br/>printf, fopen, malloc, ..."]
    FC --> LIB
    DOOM --> LIB
    OWN --> LIB
    LIB -->|"ecall = INT n"| S

    subgraph S["KERNEL.IMG (S-mode)"]
        TRAP["trap.c: which INT is it?"]
        TRAP -->|"INT 21h: files, memory, programs"| FD["FreeDOS kernel"]
        TRAP -->|"INT 10h: screen"| VID["bios.c, video.c"]
        TRAP -->|"INT 16h: keyboard, INT 33h: mouse"| KEY["keyboard.c, mouse.c"]
        TRAP -->|"INT 66h: sound (our own number)"| SND["sound.c"]
        FD -->|"read and write sectors"| DISK["disk.c, nvme.c, ramdisk.c"]
        USB["usb.c, hid.c"] --> KEY
    end

    VID --> HDMI(["HDMI picture"])
    SND --> HDMIS(["HDMI sound"])
    DISK --> NVME(["NVMe disk C:, RAM disk A:"])
    KBD(["USB keyboard and mouse"]) --> USB

    classDef ours fill:#dbeafe,stroke:#2563eb,color:#111827
    classDef dos fill:#dcfce7,stroke:#16a34a,color:#111827
    classDef prog fill:#ffedd5,stroke:#ea580c,color:#111827
    classDef hw fill:#e5e7eb,stroke:#6b7280,color:#111827
    class LIB,TRAP,VID,KEY,SND,DISK,USB ours
    class FD,FC dos
    class DOOM,OWN prog
    class HDMI,HDMIS,NVME,KBD hw
```

### How it was done, in short

The idea: most of DOS is C code, and C can be compiled for any processor. What ties DOS to a PC is the assembler
code, the BIOS below it, and 16-bit memory addresses. So those are the parts that were replaced.

1. **A small kernel first.** U-Boot can start a Linux kernel, so ours has the same file header and is
   started in the same way. It first only printed text on the serial port, handled `ecall` and had a clock.
2. **FreeDOS on top.** Its C code is used almost as it was (about 300 changed lines); the assembler files got a
   replacement of about 1000 lines. The
   hard part was hidden assumptions, such as "an `int` has 16 bits" or "address 0 can be read". One of those
   destroyed the FAT of a test disk.
3. **Programs.** The normal compiler for RISC-V makes ELF files; DOS learned to load those. A small C library with the
   old names (`dos.h`, `conio.h`) made it possible to compile FreeCOM, the command line of FreeDOS.
4. **Drivers.** The board has no VGA card, Sound Blaster or BIOS. There is a driver for each device that sets the
   chip up directly, and shows it to programs as the PC did: VGA text, the 320x200 mode of Doom, the VESA modes,
   `INT 16h` keys, `INT 33h` mouse. Linux and U-Boot sources and the specifications told which registers to use.
5. **Doom.** `doomgeneric` is a version of Doom that needs only a few functions from the system: show a picture, get a
   key, tell the time. Those call our interrupts. Sound effects and music are mixed by the program itself.
6. **Quake.** `quakegeneric` in the same way. Its software renderer draws directly in the picture of the kernel, in
   every size that the VESA functions offer.
7. **Quake II.** `quake2generic` in the same way. The original loads its renderer and the rules of the game as
   separate libraries; here they are parts of one program.
8. **Network.** The kernel only sends and receives frames, as a "packet driver" did. TCP/IP is lwIP, an existing small
   library that is built into each network program.
9. **Testing at each step.** A script loads the new version over the network, types commands on the serial
   port and checks the answers. A capture device looks at the HDMI picture and listens to the sound. Doom and the USB
   driver were first tested on a PC, so both worked on the board at the first try.

The details are under [Design](#design), and the mistakes on the way in the [Progress log](#progress-log).

## Plan

1. [x] Stand-alone kernel started by U-Boot: serial console, traps, 18.2 Hz timer, first
       `INT 21h` functions, a test program in U-mode, reboot.
2. [x] FreeDOS core (FAT file system, memory, handles, DOS functions) with a RAM disk: list, read
       and write files.
3. [x] Programs.
   - [x] Load RISC-V programs from disk (`INT 21h` 4Bh, PSP, environment, 4Dh)
   - [x] C library in `lib/`: stdio, string, ctype, stdlib, setjmp, time, and the DOS headers `dos.h`,
         `io.h`, `dir.h`, `conio.h` with the names of Borland and Watcom C
   - [x] FreeCOM (github.com/FDOS/freecom) as `COMMAND.COM`, with `INT 10h`, `INT 16h` and `INT 23h`
         in the kernel for it
4. [x] Disk driver, so files survive a reboot: NVMe (the user allowed wiping it). `make formatnvme`
       makes drive C:. Later, if wanted: SD card.
   - [x] DOS starts from the NVMe disk without a network or another computer: `make installdos`
5. [x] Screen (HDMI), used through the VGA BIOS functions (`INT 10h`).
   - [x] HDMI output with a framebuffer (DC8200, HDMI controller and PHY): 640x480 at 60 Hz
   - [x] Text mode 80x25 (mode 3), and the DOS console on it next to the serial port
   - [x] Graphics mode 13h (320x200, 256 colours, palette), at double size
   - [x] VESA functions (VBE 2.0) with more sizes: the HDMI signal changes to 800x600, 1024x768, 1280x720, 1280x1024
6. [x] USB keyboard and mouse.
   - [x] USB host controller, hubs and HID boot protocol
   - [x] Keyboard: `INT 16h` and the DOS console, plus key press *and release* events for games
   - [x] Mouse: `INT 33h`
   - [x] By hand: play Doom with the USB keyboard and mouse
   - [x] By hand: type in DOS, Shift, the lights of the keyboard, Ctrl-C, Ctrl-Alt-Del
   - [x] By hand: unplug and plug in again
7. [x] Sound over HDMI: play PCM samples, with an interface for programs (`INT 66h`).
8. [x] Doom and Doom II: `games/doomgeneric`, with sound effects and music (OPL emulation). The user owns
       both on Steam; under `~/.local/share/Steam/steamapps/common/` the original data files are
       `Ultimate Doom/base/DOOM.WAD` (12 MB) and `Doom 2/base/DOOM2.WAD` (14 MB). Not the ones in
       `rerelease/`. **Never commit WAD files:** they are not free. They only go to `build/` (not in git)
       and to drive C:. `make installdoom` does that. Pictures of the games in `docs/images/` are allowed (the user, 2026-12-31).

9. [x] Quake: `games/quakegeneric`, with sound effects and a choice of the picture size. The user owns it on Steam
       (`Quake/Id1/PAK0.PAK`, `PAK1.PAK`; the same rule: never commit game data).
   - [x] By hand: play it with the USB keyboard and mouse (2026-12-30, on the Duo S and the Duo)
10. [x] Quake II: `games/quake2generic`, with sound effects and films (Steam: `Quake 2/baseq2`; the same rule).
   - [x] By hand: play it with the USB keyboard and mouse
   - [ ] The mission packs, as separate programs
11. [ ] Network (see `docs/network.md`; the user prefers this to music in the Quakes).
   - [x] Driver for the Ethernet controller and PHY, `INT 60h`
   - [x] TCP/IP: lwIP in the programs; `DHCP.EXE`, `PING.EXE`, `HTGET.EXE`
   - [x] Quake II against other computers, over UDP: the board joins a Yamagi Quake II server on a PC
   - [x] Quake over UDP, tried between two and three copies on the PC
   - [x] The board as the server, for Quake and Quake II
   - [ ] On the board: join a Quake game that runs on another computer
   - [x] `make test` with the kernel that has the network driver (2026-12-30, on the VisionFive and the Duo S)
   - [ ] Doom over UDP, if it can be done
   - [x] Install new versions of programs with `HTGET` (2026-12-30: `QUAKE.EXE` and `QUAKE2.EXE` on the VisionFive)
   - [ ] Install whole games with `HTGET` instead of through U-Boot
12. [x] A system information program with a logo, like `neofetch` on Linux (asked by the user, who likes most to see the real CPU
    of the board in it). Existing ones are x86 programs: github.com/leahneukirchen/dosfetch (public domain, Turbo Pascal
    with assembler) and github.com/Yoghoo/DosInfo (MIT, no source seen). So write our own in C, with those as the example.
   - [x] `SYSFETCH`, in a repository of its own; the same source for FreeDOS on x86
   - [x] Logo in colour, with the text next to it, in 80x25
   - [x] What a program can read itself and what the kernel must pass on: `INT 15h` AH=F0h
   - [x] Board, DOS version, shell, uptime, memory, screen mode, size and free space of C:, network address; tested in QEMU
   - [x] CPU on the Jupiter: SpacemiT X60, 8 cores, rv64imafdcv, 1600 MHz measured (2026-12-31)
   - [x] CPU on the VisionFive (JH7110S, SiFive U74-MC, 4 cores, 1000 MHz measured), the Duo S and the Duo (T-Head, 850 MHz measured on both) (2026-12-31)
   - [x] On the disk image
   - [x] A picture of it in this file

13. [x] Several boards, and the Milk-V Duo S with an old DisplayLink adapter (see `docs/milkv-duo-s.md`).
   - [x] `kernel/<board>/` for each board, `make BOARD=...`
   - [x] A model of the Duo S for QEMU, `make testqemu`
   - [x] Drivers: USB host (DWC2) with hubs and hot plug, DisplayLink, SD card; tested on the model
   - [x] VisionFive: `make test`, `testvideo`, `testvesa`, `testsound`, `testnvme` with the split kernel
   - [x] Duo S on the board: start, SD card, USB, screen, keyboard, mouse, Doom, Quake, Quake II
   - [x] Duo S: start by itself with `boot.sd`
   - [x] `make BOARD=sg2000 test` and `testdisk` on the board
   - [x] Sound with a USB sound card (also in the games)
   - [x] Network: `DHCP`, `PING`, `HTGET`, and Quake II as a server
   - [x] The wheel of the mouse, tried by the user
   - [x] Merge into `main`
   - [x] Another name for the repository on GitHub: `dos-riscv`
14. [x] Milk-V Jupiter (see `docs/milkv-jupiter.md`).
   - [x] Kernel with serial port, timer and RAM disk; tested on a model
   - [x] Start it on the board (2026-12-30, over the network)
   - [x] Drivers: USB, HDMI, eMMC, network, restart with the watchdog; USB, eMMC and network tested on the model
   - [x] `make BOARD=k1 test` on the board (2026-12-31), with the restart by the watchdog
   - [x] Each of these drivers on the board: HDMI passes `testvideo` and `testvesa`, USB finds keyboard and mouse; `DHCP`, `PING` and `HTGET` work; `testdisk` passes on the eMMC; Quake II played by the user with keyboard and mouse
   - [x] DOS on the eMMC, that starts by itself (2026-12-31)
   - [x] Sound over HDMI, `testsound` passes (2026-12-31)
   - [x] The speed of Doom, Quake and Quake II, with sound
   - [x] By hand: play Quake II (2026-12-31)
   - [x] By hand: play Doom and Quake, with sound (2026-12-31)
15. [x] Milk-V Duo with 64 MB on its IO board (see `docs/milkv-duo.md`).
   - [x] Kernel with the drivers of the Duo S, a model with 64 MB, card image
   - [x] Doom, Quake and Quake II in 64 MB, on the model
   - [x] Look at the chip: it is a CV1800B
   - [x] Start it on the board: screen, SD card, Doom with sound
   - [x] Serial port (RX and TX were exchanged at first), `make BOARD=cv1800b test` on the board
   - [x] `make BOARD=cv1800b testdisk` on the board (2026-12-31)
   - [x] Quake and Quake II on the board, and Quake II as a client of a server
   - [x] Measure the speed of the games
   - [x] The same on the Duo S, with the same programs
16. [x] A document of its own for the VisionFive 2 Lite, `docs/visionfive-2-lite.md`; the README is about the whole project.

### First evening with the boards

1. **VisionFive:** done on 2026-12-31, see the progress log.
2. **Duo S:** done on 2026-12-30, see the progress log.
3. **Duo:** done on 2026-12-31, see the progress log.
4. **Jupiter:** done on 2026-12-31. Do not switch off its plug: it may not start again by itself.

Assumptions made while the user was away, right for the Duo S: it has an SD card (not eMMC), is started in the RISC-V position of its switch, and is
reached with the same serial adapter as the VisionFive (`SERIAL_PORT` chooses another one).

### Sources of the drivers

Network: registers from Linux (`dwmac4`, `motorcomm`); github.com/lwip-tcpip/lwip (BSD).
HDMI: registers from `~/code/linux-drm-jh7110` (see `docs/video-and-sound.md`). USB: written from the
specifications, with the order of U-Boot's `xhci.c` (GPL-2.0+). Doom: github.com/ozkl/doomgeneric (GPL-2.0).
Quake: github.com/erysdren/quakegeneric, and the sound mixer from github.com/id-Software/Quake (both GPL-2.0-or-later).
Quake II: github.com/ozkl/quake2generic (GPL-2.0-or-later).
Duo S: the order of the USB start from U-Boot's `dwc2.c` (GPL-2.0+); the commands of DisplayLink from the `udl` driver of Linux
(GPL-2.0-only, so the kernel for this board is GPL-2.0-only).

**License:** copying GPL-2.0-only code from Linux makes the combined kernel GPL-2.0-only, instead of
the GPL-2.0-or-later under *Design*.

## Design

- **Boot:** OpenSBI and U-Boot from the SPI flash stay as they are. Our kernel has a Linux `Image`
  header and is started with `booti` at `0x40200000` (each board has its own `KERNEL_BASE`), in S-mode, on one hart, paging off.
- **Boards:** `kernel/` is the same for all boards. `kernel/<board>/board.h` has the addresses, `board.mk` the load address and
  the devices that have no driver yet (they get the empty one of `kernel/stub/`), `board.c` the reset and the interrupts. The
  drivers fill in the functions of `kernel/kernel.h`: `display_*`, `storage_*`, `usb_*`, `sound_*`, `net_*`. Programs
  and the disk image do not know the board.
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
- `INT 1Ah` function 0 gives the timer ticks in CX:DX. `INT 19h` restarts the board (`REBOOT.COM`),
  `INT 20h` ends a program.
- **Screen and keyboard** (`kernel/bios.c`, `keyboard.c`): `INT 10h` keeps an 80x25 text screen in memory and shows
  it on the serial terminal with ANSI codes; the HDMI driver can show the same buffer. The cursor
  moves with relative codes, so the terminal may have more than 25 lines. `INT 16h` turns the escape
  codes of arrow and function keys into scan codes. Bytes from the UART arrive by interrupt in a
  4 KB buffer, so typing ahead works.
- **HDMI** (`kernel/video.c`, `kernel/jh7110/hdmi.c`): 640x480 for text, other signals for the VESA modes; the font is from the kbd package (`kernel/font.c`). The
  display does not see the CPU cache, so the kernel writes through the uncached copy of the RAM
  (address + `0x400000000`). Text is drawn at most 50 times per second: the serial port and the
  programs do not wait for it.
- **Mode 13h:** there is no VGA memory at A000h. New calls: `INT 10h` AH=F0h returns the address of the
  320x200 picture in AX, AH=F1h shows it (AL=1: at the vertical blank); 1.7 ms per picture.
  AX=1010h, 1012h, 1015h, 1017h set and read the palette; pointers are flat, in DX.
- **VESA** (VBE 2.0, `INT 10h` AX=4Fxxh): 00h card, 01h mode, 02h set, 03h get, 06h line length (only the normal
  one), 07h display start (only 0,0; waits for the vertical blank and shows the picture), 08h palette of 6 or 8
  bits, 09h palette. Memory is always linear; there is no window at A000h.
  - 256 colours: 100h 640x400, 101h 640x480, 103h 800x600, 105h 1024x768, 107h 1280x1024; our own numbers: 150h
    320x240 and 151h 1280x720. 32 bits per pixel: 112h, 115h, 118h, 11Bh, and our own 152h 1280x720.
  - Pointers are flat (ES:DI becomes `a5`). The screen is above 4 GB, so the real address of the picture is the
    64-bit number at offset 72 of the mode information (or AH=F0h); the field at offset 40 is 0 if it does not fit.
  - With 256 colours the kernel copies the picture to the screen: at each clock tick (18 times per second), or only
    when the program asks, once it has used AH=F1h or 4F07h. That takes 2 ms at 640x480, 5 ms at 1024x768
    and 8.5 ms at 1280x1024. With 32 bits the program writes on the screen itself.
  - The kernel uses the smallest HDMI signal that the picture fits in, and goes back to 640x480 for text, also when a
    program crashes.
- **Keyboard** (`kernel/keyboard.c`): serial and USB keys go to the same `INT 16h`. New calls for games:
  AH=F0h gives the next key event (bits 0-7 scan code, bit 8 extended, bit 9 released, 0 = none) and AH=F2h
  tells if a key is down. A key from the serial terminal counts as released after 0.1 s.
- **USB** (`kernel/xhci/usb.c`, `kernel/hid.c`): xHCI, hubs, hot plug, boot protocol. After the start nothing
  waits: small state machines run from interrupt 100 and from the clock tick.
- **Mouse** (`kernel/mouse.c`): `INT 33h` functions 0 to 8, 0Bh, 0Fh, 21h, 24h; a cursor in text mode only.
- **Sound** (`kernel/jh7110/sound.c`): a DMA ring of 16 x 20 ms that never stops. `INT 66h`: AH=00h present (AX = 0100h),
  01h open (BX = rate, CL = 8 or 16 bits, CH = channels), 02h write CX frames from DX (AX = how many fitted,
  never waits), 03h frames still to play, 04h stop, 05h tone (BX Hz, CX ms). Mixing is for the program.
- **Time:** `INT 1Ah` AH=F0h returns microseconds (new), `INT 15h` AH=86h waits.
- **System information** (`kernel/sysinfo.c`): `INT 15h` AH=F0h (new) copies at most CX bytes of `struct sysinfo`
  (`kernel/kernel.h`) to DI and returns its size in CX. It has what a program cannot find out itself: board, SoC, name,
  instruction set and number of the cores from the device tree of U-Boot, `mvendorid`, `marchid` and `mimpid` and the
  version of OpenSBI, the size of the RAM, and the speed of the CPU: cycles counted during 2 ms, 0 if the firmware does not
  allow that.
- **Drives** (`kernel/disk.c`): A: is the RAM disk. Each GPT partition of the NVMe disk with a name
  that starts with `DOS` is a drive, from C:. Other partitions are never touched. There is no B:.
- **NVMe** (`kernel/jh7110/nvme.c`, written from the NVMe specification): one command at a time, polled.
  Writes use FUA, so they are on the disk when DOS goes on and the power may go off. The kernel
  uses the PCIe set-up of U-Boot, so `pci enum` must run before `booti` (`run.py` does it). It
  checks the PCIe clocks and resets first, because access without them hangs the CPU.
- **Ctrl-C** (`INT 23h`): the vector points to a C function `int handler(void)` in the program, called
  in U-mode; it may use DOS. It returns 0 to go on (DOS starts the interrupted call again) or 1 to
  end the program. Without a handler the program ends.
- **FreeCOM** is built without swapping, long file names, `LOADHIGH`, `LOADFIX` and installable commands
  (`riscv/config.h`). `word` has 32 bits there, because it holds segments. New code is in `riscv/` and
  `suppl/p-riscv.h`; the changes in existing files are small `#ifdef __riscv` parts. Its messages are
  a resource at the end of `COMMAND.COM`.
- **Not there yet:** `INT 21h` 4B01h and 4B03h (load without running, overlays); INT 24h always answers
  "fail"; INT 28h and INT 2Fh do nothing.
- **Internal structures** (PSP, MCB, device headers) get 64-bit pointers and so another layout than
  on x86. On-disk structures (FAT, BPB, directory entries) must keep their exact layout.
- **Why FreeDOS, not MS-DOS 4.0** (MIT): MS-DOS 4.0 has ~383,000 lines of assembler, the FreeDOS
  kernel repository ~20,000, next to ~28,000 lines of C.
- License: GPL-2.0-or-later, as FreeDOS (`COPYING`). Doom is GPL-2.0, Quake and Quake II GPL-2.0-or-later.

## Project layout

```text
Makefile          make / make run / make test / make clean (make help)
kernel/           our kernel: entry.S (boot, traps, U-mode), trap.c (INT entry, interrupts), bios.c (screen),
                  keyboard.c, mouse.c, hid.c, video.c and font.c, console.c (UART), sbi.c, fdt.c,
                  disk.c (drives), ramdisk.c, net.c (INT 60h)
kernel/jh7110/    VisionFive 2 Lite: board.c, hdmi.c, sound.c, usb_power.c, nvme.c, net.c
kernel/sg2000/    Milk-V Duo S: board.c, dwc2.c (USB), dlink.c (DisplayLink screen), sound.c, net.c
kernel/cv1800b/   Milk-V Duo, 64 MB: only settings, the drivers are those of sg2000/
kernel/k1/        Milk-V Jupiter: board.c, hdmi.c, usb_power.c, net.c
kernel/xhci/      USB for the VisionFive and the Jupiter
kernel/sdhci/     SD card (Duo S, Duo) and eMMC (Jupiter)
kernel/pcm/       INT 66h and the mixing of sound (Duo S, Duo, Jupiter)
kernel/virt/      the "virt" machine of QEMU
kernel/stub/      empty drivers
docs/             designs of the drivers
net/              network programs; port/ connects lwIP to INT 60h
net/lwip          submodule: github.com/lwip-tcpip/lwip, version 2.2.1, not changed
freedos/kernel    submodule: github.com/Opvolger/freedos-kernel, branch riscv-support
freedos/freecom   submodule: github.com/Opvolger/freecom, branch riscv-support
games/doomgeneric submodule: github.com/Opvolger/doomgeneric, branch riscv-support
games/quakegeneric submodule: github.com/Opvolger/quakegeneric, branch riscv-support
games/quake2generic submodule: github.com/Opvolger/quake2generic, branch riscv-support
games/test/       runs DOOM.EXE, QUAKE.EXE and QUAKE2.EXE on the build machine (RISC-V user emulation) and compares every picture of Doom
tests/            host tests of the keyboard and USB code
tests/qemu/       models of the Duo S and the Jupiter for QEMU (a patch), and the tests with them
disk/             files that are put on the RAM disk
lib/              start-up code and C library for programs
programs/         reboot.c, and test programs: test.c (DOS), libtest.c (C library), ctrlc.c, testpipe.c,
                  crash.c, nvmetest.c, vidtest.c, sndtest.c, moustest.c
board-tools/      power, serial, U-Boot and HDMI capture tools
build/ logs/      not in git; the kernel is build/<board>/kernel.img
```

**The forks:** RISC-V changes to FreeDOS go on branch `riscv-support`. Remotes in the submodules:
`origin` = the fork, `upstream` = FDOS/kernel, FDOS/freecom, ozkl/doomgeneric, erysdren/quakegeneric or ozkl/quake2generic (push disabled). Other open source code
may be forked in the same way (decided by the user): keep changes to existing files small, so that
upstream can be merged.

To push to the forks after a fresh clone, copy your git settings to the submodules, because their git
directories are in `.git/modules/`:

```bash
for m in freedos/kernel:freedos-kernel freedos/freecom:freecom games/doomgeneric:doomgeneric \
         games/quakegeneric:quakegeneric games/quake2generic:quake2generic; do
  d=${m%%:*}
  git -C $d config user.email "$(git config user.email)"
  git -C $d config core.sshCommand "$(git config core.sshCommand)"
  git -C $d remote set-url origin git@github.com:Opvolger/${m#*:}.git
done
```

## Working with the board

Serial: `/dev/ttyUSB0`, 115200 baud. Tools come from `~/code/linux-drm-jh7110` unless noted.

- `make test`: build, load, run and check; ends back at the U-Boot prompt. About 70 seconds. The board
  may be in DOS (it types `reboot`) or at the U-Boot prompt.
  Changed sectors come back over serial, and the resulting image is checked with `fsck.fat`.
- `make testnvme`: writes files to C:, restarts the board, checks them in DOS and with U-Boot's FAT
  driver. `make formatnvme` **erases the whole NVMe disk** and makes one FAT32 partition of 8 GB with
  the name `DOS`; the rest of the disk stays free.
- `make testvideo`: compares the HDMI output with what it should be (capture device and python3-pillow
  needed). The pictures are in `build/screen-*.png`. `make testvesa` does it for all VESA modes.
- `make testsound`: records the HDMI sound and checks the tones of `SNDTEST.EXE`.
- `make testhost`: keyboard, mouse and USB code on the build machine, without the board. `make testgames`: all
  demos of Doom and Doom II there; up to 2 pictures per demo differ from a normal PC build (accepted, <1%).
- `make testqemu`: the kernels for `virt`, the Duo S, the Duo and the Jupiter in QEMU, about 2 minutes. Run `tests/qemu/build.sh` once before
  (2 minutes, about 1 GB): it downloads QEMU 11.1.4 and adds our models. `make clean` removes it too. The model of the Duo S
  reports what the real USB controller and DisplayLink adapter would not accept.
- `make BOARD=sg2000 ...`: `run`, `test`, `testdisk` (= `testnvme`), `sdfiles`. `board-tools/boards.py` has the prompt and the
  addresses of each board.
- `make installdos`: puts `BOOT.SCR`, the kernel and the RAM disk in `C:\BOOT`. `bootflow scan`, the normal
  boot command of U-Boot, finds and runs the script; U-Boot itself is not changed. (Jupiter: one line in the settings of U-Boot, see its document.) **Run it again after
  each change of the kernel or the programs**, else a cold start gives the old version.
- `make installdoom`: DOS copies Doom and the WAD files from a RAM disk to `C:\DOOM` and `C:\DOOM2`.
  Start: `c:`, `cd \doom`, `doom`. Speed: `doom -timedemo demo1`.
- `make installquake`, `make installquake2`: the same for Quake and Quake II, in `C:\QUAKE` and `C:\QUAKE2`.
- **Do not make directories on C: with U-Boot's `fatmkdir`:** they get a short name with `~1`.
- `board-tools/mkdisk.sh out.img [KB] [12|16|32]` (new): makes a disk image, used by `make test16`
  (FAT16) and `make test32` (FAT32). Run these too after a change in the file system code.
- **Board silent, no U-Boot prompt?** If a test is stopped while the board reboots, nobody stops the
  autoboot and U-Boot starts DOS from the NVMe disk (if `make installdos` was used). Use
  `board-tools/power-cycle.sh && make test`: the test must start right after power-on.
  Give `make test` 100 s: sending the changed sectors back takes up to 30 s.
- **A new program:** put `name.c` with a `main()` in `programs/`, add it to `PROGRAMS` and with
  `$(eval $(call program,NAME.EXE,name))` in the `Makefile`; it is then on drive A:.
- `make run`: the same without the checks. Then use `picocom -b 115200 /dev/ttyUSB0`.
- `board-tools/run.py` (new): loads into RAM over TFTP; if that fails over serial with YMODEM (~11 KB/s).
- `board-tools/uboot.py` (new): `python3 -I board-tools/uboot.py 'cmd1' 'cmd2'`, waits for the prompt.
- `board-tools/power.sh on|off|state`: after `off` wait **60 s** (a power station buffers). It uses a
  plug in Home Assistant; the settings are in `board-tools/local.env`, not in git.
  `board-tools/power-cycle.sh` does off, wait, on.
- `board-tools/screenshot.sh out.png`: HDMI capture.
- TFTP: container `tftp` serves this directory. Needs
  `sudo firewall-cmd --add-service=tftp` per session (by the user, never `--permanent`).

## Open questions

- The capture device shows the picture one line lower than it is in memory; not known if the kernel
  or the device does that. The capture device also stretches 4:3 to 16:9.
- The models of the Duo S and the Jupiter are made from the same sources as the drivers, by the same author. A test in QEMU
  finds mistakes in the code, not mistakes in what we think the hardware does.

## Progress log

- **2026-12-29:** Project started. First idea was an x86 emulator; the user chose a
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
- **2026-12-29:** Plan extended at the user's request: screen, keyboard and mouse, and sound as
  separate steps, then Doom and Doom II. Looked for code to reuse (see *Code to reuse*); nothing
  of it has been built or tried yet.
- **2026-12-29:** Step 3b done: FreeCOM is the shell and the C library works. What went wrong on the way:
  `libc.a` kept an old `crt0.o` because `ar` only adds files (the Makefile now starts with a new
  archive); FreeCOM compared with `0xffff` where it meant -1; the UART interrupt never stopped until
  the "busy" and "timeout without data" states of the DesignWare UART were cleared (there is a fallback
  to polling now); and FreeCOM dropped the first key after a program that was stopped with Ctrl-C.
- **2026-12-29:** Step 4 done: NVMe driver, drive C:. The disk had a LibreELEC system, which was
  erased after the user confirmed that its image still exists. U-Boot is in the SPI flash, so the
  board still starts. Designs for the next steps are made in parallel: `docs/video-and-sound.md`.
- **2026-12-29:** Step 5 done: HDMI. The register recipe of `docs/video-and-sound.md` worked at the U-Boot
  prompt at once, also the exact 25.2 MHz pixel clock and the uncached writes. One mistake on the
  way: DOS asks for a key in a loop with interrupts off, so the clock tick that finishes the
  drawing never came; `kernel/bios.c` now allows interrupts there.
- **2026-12-29:** Step 7 done: sound over HDMI. Two facts were missing in the design: the I2S interrupt mask
  also blocks the DMA requests, and all four I2S channels are on after reset (sound 4 times too fast).
- **2026-12-29:** Step 8: Doom ported in a separate copy while the drivers were written, tested on the build
  machine with all demos, then started on the board: worked at the first try, 298 pictures per second
  without sound. HDMI recording: picture and sound right. U-Boot's `fatmkdir` made `DOOM~1`, so DOS now does the copying.
- **2026-12-29:** Step 6: USB driver written with a model of the controller on the build machine (19 runs,
  24 deliberate faults all found). On the board it found keyboard and mouse at the first try. `make test`,
  `testnvme` and `testsound` pass with it. Nobody has typed on the USB keyboard yet: the user was away.
- **2026-12-29:** Doom II runs on the board too, and Doom was started and played a few steps with keys over
  serial. `make testvideo` passes with the complete kernel.
- **2026-12-29:** The user switched the board off and on: U-Boot found nothing to start (LibreELEC was erased,
  DOS came over the network only) and kept trying the network. `make installdos` added: DOS now starts from
  the NVMe disk by itself, 17 s after a reset. Without `dostime` from this computer the clock is not set.
- **2026-12-29:** The user played Doom with the USB keyboard and mouse: both work.
- **2026-12-29:** Step 6 done: the user tried Shift, the keyboard lights, Ctrl-C and Ctrl-Alt-Del on the USB
  keyboard. `make test16` and `test32` pass with the complete kernel.
- **2026-12-29:** The user unplugged USB and plugged it in again: it works. All steps of the plan are done.
- **2026-12-29:** GitHub repository renamed to `dos-jh7110`.
- **2026-12-29:** Repository made public, with instructions for others (*Try it yourself*). For that,
  private settings were removed from the history; commit numbers from before have changed.
- **2026-12-30:** More picture sizes (asked by the user), as real VESA functions. All 12 modes run at 60 Hz and look right
  on the capture device. First try: wrong sizes on the cable, because the display controller does not take a new
  size while it runs; it must be stopped first (`1CCC` = 0, commit), as Linux does.
- **2026-12-30:** Step 9: Quake runs on the board with picture and sound, 65 pictures/s at 640x480. Checked with
  `-timedemo` and a recording at 1024x768; the menu, changing the size and `quit` only on the PC so far.
- **2026-12-30:** Quake: old mistakes in id Software's sound code fixed (too long names, damaged WAV files). Tested on the
  PC with damaged files; picture and sound of the demo are unchanged.
- **2026-12-30:** The user heard that parts of Quake's sound effects were missing. The position in the sound could go back by
  one sample, because the kernel counts at 48000 Hz and Quake at 44100 Hz; Quake then skipped 0.4 s of every sound. It was
  not seen on the PC, where the test tool counts exactly. Fixed: recordings of two effects are now equal to the
  originals over their whole length.
- **2026-12-30:** Step 10: Quake II runs on the board with picture, sound and films. Levels, saving and loading, `-timedemo`
  and the first film were tried there; the menus and 41 of the levels only on the PC.
- **2026-12-30:** The user heard no sound in Quake II. The C version of id Software's mixer has `>> 11` where `>> 3` is needed,
  so sounds of 8 bits were always silent. The tests had only looked at the picture. Fixed: recordings of two effects on the
  board are equal to the originals. The volume was too loud and is now 0.4.
- **2026-12-30:** The wheel of the mouse is passed on (`INT 33h` function 11h, as the CuteMouse driver had): next and previous
  weapon in both Quakes. Not tried by hand yet. Asked by the user after playing Quake II with the USB keyboard and mouse.
- **2026-12-30:** Step 11: network. DOS gets an address and pings computers on the internet; the driver worked at the first
  try, also when DOS starts from NVMe and U-Boot did not use the network. TCP/IP was first tested on the PC with `passt`.
  `HTGET` writes 20 MB to C: at 39 MB/s, checked with U-Boot's `crc32`; loading with U-Boot goes at 0.9 MB/s.
- **2026-12-30:** Playing with others: UDP for Quake and Quake II. Tested on the PC with up to three copies, a change of level and
  10% lost packets. Quake II on the board joined the server of the user (Yamagi Quake II) at once. The tests found an old
  error of id Software: a text in quotes of 128 characters wrote one byte too far and destroyed a pointer. Fixed, with
  other texts from the network whose length was not checked.
- **2026-12-30:** The user could not see the other players in Quake II: Steam has them as separate files with names that are too
  long for DOS. `make installquake2` now puts them in `PAK9.PAK`, and the menu *player setup* also looks in PAK files.
- **2026-12-30:** The board as the server works for Quake and Quake II, with a player on the PC. For Quake two things had to
  change. lwIP kept only one packet while it asked for the address of the other computer (ARP), so the first answer was
  lost: `ARP_QUEUEING` is on now. And a player sends something to the new port of the server first, or a firewall stops the
  answers. `version` in Quake II says `RISC-V DOS`. The user played Quake II on the board against the PC.
- **2026-12-30:** Next: the open points of step 11. For Doom: doomgeneric has only the headers of the network code of
  Chocolate Doom (`net_*.h`), the `.c` files must come from there, with a module on `net/port/dosudp.h`.
- **2026-12-30:** After 62 s without power the board is at the DOS prompt in 16 s and has a network.
- **2026-12-30:** Step 13, on the branch `dos-riscv`, without any board (the user was away): the kernel is split in a common part and
  a part for each board. For the VisionFive the functions and their sizes stayed the same, but it has not run there yet.
- **2026-12-30:** Milk-V Duo S: drivers for the DWC2 USB controller, a DisplayLink adapter and the SD card, on a model in QEMU. All
  tests pass there, and Doom plays its demo with a picture. The model found two mistakes that would have been
  hard to see on the board: a screen that was plugged in again stayed black, and one pair of pixels after each unchanged part was
  not compared, so single pixels were missing. `testvideo` now compares every pixel with the memory of the kernel.
- **2026-12-30:** `make testhost` said `ALL OK` while its keyboard test did not compile, already before this step: a failure
  before `&&` does not stop a script with `set -e`. Repaired; it passes.
- **2026-12-30:** Step 14: a kernel for the Milk-V Jupiter with serial port and RAM disk passes `make test` on a small model.
- **2026-12-30:** The Duo S on the real board, with the user. The kernel started at the first try (serial port, RAM, SD card, reset). USB
  failed: the driver read the version of the controller during its reset, when it cannot be read. After that the hub, the DisplayLink
  adapter (`17e9:037b`, USB to VGA), keyboard and mouse worked at once. `LIBTEST` and `NVMETEST` on C: 0 failures.
- **2026-12-30:** The user played Doom, Quake and Quake II on the Duo S. Quake stopped at first: the original prints the rate of a sound
  card that is not there; repaired in our fork. The picture was too high on a VGA screen: its AUTO button solved it.
- **2026-12-30:** `board-tools/mksd.sh` makes an image for the SD card from the one of Milk-V, `board-tools/mkfit.py` a `boot.sd`
  with DOS in it, so that U-Boot can start it without a serial cable.
- **2026-12-30:** The Duo S starts DOS by itself with `boot.sd`, 5.4 s after power on. Sound with a USB sound card: the user hears the tones
  of `SNDTEST`. It needed a hub with its own power supply; without it the card and the keyboard stopped answering, also in Linux.
  The USB driver now sets up a device again when it stops answering, and switches the 5 V off for a moment at the start.
- **2026-12-30:** The version with sound is on the SD card of the Duo S; it starts by itself, 6.0 s after power on. Next: the user plays with sound.
- **2026-12-30:** The user heard crackling in Doom and Quake II on the Duo S. Measured in the Doom demo: 3236 of about 24400 packets for the sound card
  were not sent in time, nearly all while the kernel converts a picture (`show_picture`), some while it reads the SD card. These loops now
  send packets too (`LONG_LOOP` in `board.h`): 40 lost, at the start and when the size of the picture changes. Doom: 70.7 pictures/s with sound.
- **2026-12-30:** Quake II: the user heard sounds a second late, also on the VisionFive. The game restarts the sound for a film (so also before the
  menu) and did not reset its sound clock; from then on every sound came 0.74 s late. Fixed in our fork, confirmed by the user.
- **2026-12-30:** Network on the Duo S: worked at the first try on the board. 11.8 MB/s; two downloads of 20 MB are equal. `make testqemu` has a test for it.
- **2026-12-30:** The user could not use the wheel of the mouse in Quake II; it had never been tried by hand. DOS asked the mouse for the boot protocol,
  in which many mice leave out the wheel. Now it reads the report descriptor. The user tried it on the Duo S: it works.
- **2026-12-30:** The version with network and wheel is on the SD card of the Duo S; it starts by itself and gets the same address again.
- **2026-12-30:** `make BOARD=sg2000 test` (48 s) and `testdisk` (80 s) pass on the Duo S, loading over the network. Two mistakes in `run.py` repaired:
  U-Boot refuses to load to some addresses from the network, and Ctrl-C came so early that it stopped `REBOOT.COM`.
- **2026-12-30:** Quake II on the Duo S as a server: a copy on the PC joined over the network and stayed in the game for the 40 s of the test. The user joined it too.
- **2026-12-30:** Preparation for the first Milk-V Duo (64 MB), without the board: `BOARD=cv1800b`, a model in QEMU, a card image. The kernel moves
  the RAM disk over U-Boot, so that DOS has 52 MB. All 39 maps of Quake II load; the second map failed at first, because the game wanted 16 MB
  in one piece. Quake takes a smaller heap by itself when there is no 64 MB.
- **2026-12-30:** The Duo started at the first try, with the card of the Duo S on which only `fip.bin` and `boot.sd` were changed. The user played Doom
  with sound. Nothing came from the serial port yet.
- **2026-12-30:** Quake and Quake II work on the Duo too, and the user joined their Quake II server with it: so the network works.
- **2026-12-30:** RX and TX were exchanged; now the Duo talks over the serial port. `make BOARD=cv1800b test` passes on the board (51 s, loading over the
  network). DOS has 52 MB, as in the model. The speed of the games is measured.
- **2026-12-30:** The same demos on the Duo S, with the same card and programs: the Duo is only 1 to 5% slower.
- **2026-12-30:** The instructions for the VisionFive moved from this file to `docs/visionfive-2-lite.md`; this file is now about all boards.
- **2026-12-30:** The kernel for several boards runs on the VisionFive: `make test` and `make testnvme` pass on the board.
- **2026-12-30:** The rest of the tests pass on the VisionFive too: `testvideo`, `testsound` and all 12 sizes of `testvesa`. The new version, with the repaired
  sound of Quake II, is on its NVMe disk and starts by itself. The speed of the games did not change by the split into boards.
- **2026-12-30:** `dos-riscv` merged into `main`. The GitHub repository is renamed from `dos-jh7110` to `dos-riscv`.
- **2026-12-30:** First start on the Milk-V Jupiter, over the network: DOS works on the serial port with the RAM disk. The SBI cannot restart the board
  (error -2), so the kernel uses the watchdog now. After some power cuts the board did not start by itself any more and waits for its power button, so the rest is
  written without it: HDMI, USB, eMMC and network. All but HDMI pass their tests on the models. The xHCI driver (`kernel/xhci/`), the
  SDHCI driver (`kernel/sdhci/`) and `INT 60h` (`kernel/net.c`) are now shared by the boards. The VisionFive was tested on the board with these changes on 2026-12-31.
- **2026-12-31:** The checkmarks of the plan compared with the earlier sessions and brought up to date.
- **2026-12-31:** The new drivers of the Jupiter on the board for the first time. HDMI shows text and the eMMC answers. The reset of xHCI does not end: Linux
  also switches on the USB 3 PHY, so the driver does that now, and keyboard and mouse are found. This U-Boot does not put the network address in the device tree; `run.py` passes it
  as `ethaddr=` in the boot arguments. `make test` hung because there was never a clock tick: `set_timer` of the SBI has no effect here (`stimecmp` stays at
  its largest value), so on the K1 the kernel writes `stimecmp` itself. Then `make BOARD=k1 test` passed. After 60 s without power the board started
  by itself, without the power button.
- **2026-12-31:** Speed of the games on the Jupiter, from a RAM disk of 400 MB: the fastest board so far. Without sound, because there is no driver.
- **2026-12-31:** Step 12: `SYSFETCH`, in its own repository, for RISC-V DOS and FreeDOS on x86. Tested in QEMU, and on the Jupiter: it shows the SpacemiT X60 with 8 cores
  and measures 1600 MHz. `DHCP` and `PING` work on the Jupiter too.
- **2026-12-31:** Drive C: on the eMMC of the Jupiter: 22 MB/s read, 28 MB/s write, `testdisk` passes. Doom, Quake and Quake II are installed and checked with U-Boot. The spare partition
  table at the end of the eMMC is still the old one, because the first `formatnvme` stopped too early: `crc32` of this U-Boot prints nothing.
- **2026-12-31:** The Jupiter starts DOS by itself from the eMMC, 6.6 s after U-Boot begins. LibreELEC on the SD card is kept and starts when `C:\BOOT` is not there.
- **2026-12-31:** Sound over HDMI on the Jupiter, the registers were compared with a running Linux. The sound broke off with the usual signal for 640x480 only, so that signal
  has longer pauses now. `INT 66h` and the mixing are shared with the Duo S (`kernel/pcm/`): the Duo S and the Duo were tested on the board with this on the same day.
- **2026-12-31:** The slow answers to `PING` came from the other computer, which had a cable and WiFi in the same network. `HTGET` works on the Jupiter.
- **2026-12-31:** The VisionFive with the shared drivers, on the board: `test`, `testvideo`, `testvesa`, `testsound` and `testdisk` pass, `DHCP` and `PING` work, and the
  games are as fast as before (within 2%). This version is on its NVMe disk and starts by itself.
- **2026-12-31:** The same for the Duo S: `test` and `testdisk` pass, `DHCP` and `PING` work, the games are as fast as before, and the user heard that the
  USB sound card is good with the shared sound code.
- **2026-12-31:** The Duo with the same version, on the board: `test` (50 s) and `testdisk` (75 s) pass, `DHCP`, `PING` and `SNDTEST` work, and the games are as
  fast as before (within 2%). It starts by itself from the card, 6.2 s after a reset. The user heard that the sound is good.
- **2026-12-31:** All four boards run the same version now and pass their tests. `SYSFETCH` shows the right board and processor on each. Open in the plan: the rest of the
  network (step 11), the mission packs of Quake II and music.
- **2026-12-31:** `board-tools/doscc` compiles one or more C files for DOS without the `Makefile`; the example below was run in QEMU and on the VisionFive.
- **2026-12-31:** Old x86 DOS games, asked by the user: [rvto86](https://github.com/Opvolger/rvto86), a PC emulator as a program for this DOS, with the
  processor of tiny386. On the VisionFive Pinball Fantasies, SimCity 2000, Civilization, Micro Machines and Tank Wars run, at 58 to 70 pictures/s.
  Not tried on the other boards yet.

## Compile your own code

A program for this DOS is made on a PC with Linux, with the same compiler as DOS itself (see
[Get the source and build it](#get-the-source-and-build-it)); DOS has no compiler of its own. For example `hello.c`, in any directory:

```c
#include <stdio.h>
#include <conio.h>
#include <dos.h>

int main(int argc, char **argv)
{
	union REGPACK r = { 0 };

	r.h.ah = 0x30;			/* INT 21h, AH=30h: DOS version */
	intr(0x21, &r);
	printf("Hello from DOS %d.%d on RISC-V!\n", r.h.al, r.h.ah);
	for (int i = 1; i < argc; i++)
		printf("argument %d: %s\n", i, argv[i]);
	printf("Press a key\n");
	getch();
	return 0;
}
```

`board-tools/doscc` compiles it, from every directory and without changes to the `Makefile`. First the name of the program, at most 8
characters and `.EXE`, then one or more C files, and options of `gcc` if you want:

```bash
~/dos-riscv/board-tools/doscc HELLO.EXE hello.c
```

Bring it to the board over the network. On the PC, in the directory of the program (its firewall must let in TCP port 8000):

```bash
python3 -m http.server
```

In DOS, with the address of the PC:

```text
htget http://192.168.1.10:8000/HELLO.EXE c:\hello.exe
c:\hello one two
```

The same `.EXE` runs on all boards. What there is to use:

- The C library in `lib/`: the usual functions (`stdio.h`, `stdlib.h`, `string.h`, `math.h`) and those of DOS compilers (`conio.h`, `dos.h`, `io.h`).
- Interrupts with `intr()`, as on a PC: `INT 21h` DOS, `INT 10h` screen, `INT 16h` keyboard, `INT 33h` mouse. `INT 66h` plays sound. Examples:
  `programs/vidtest.c`, `programs/moustest.c` and `programs/sndtest.c`.
- 64 KB of stack; for more: `STACK=0x40000 doscc ...`.

What does not work: x86 programs without their source (for those there is [rvto86](https://github.com/Opvolger/rvto86)), x86 assembler, writing to the hardware of a PC, C++, and libraries of Linux.

To have a program on drive A: each time, put it in `programs/` and in the `Makefile`, see *A new program* in
[Working with the board](#working-with-the-board).
