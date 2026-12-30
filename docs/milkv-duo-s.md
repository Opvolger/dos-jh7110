# Milk-V Duo S

Status (2026-12-30): written and tested **in QEMU only**, with our own model of the board (`tests/qemu/`). Nothing of
this has run on a real Duo S yet. The model follows our own reading of the sources, so it cannot show where that
reading is wrong. *What can go wrong* below lists the places to look first.

Labels: **[S]** read in the sources of Milk-V, U-Boot or Linux; **[A]** assumed, look at it on the board.

## The board

| Part | What we use |
| --- | --- |
| SoC | Sophgo SG2000; the T-Head C906 core of 1 GHz, in the RISC-V position of the boot switch |
| RAM | 512 MB at `0x80000000`; DOS stays below `0x9e000000` |
| Clock | time CSR at 25 MHz |
| Serial | UART0 `0x04140000`, interrupt 44, 115200 baud |
| Interrupts | PLIC `0x70000000` |
| USB | Synopsys DWC2 `0x04340000`, interrupt 30, high speed (480 Mbit/s) |
| Screen | a DisplayLink adapter for USB 2.0. The chip has no HDMI output |
| Drive C: | the SD card, SDHCI `0x04310000` |
| Sound | none yet, see below |
| Network | none yet |

**Reset:** a warm reset with the registers of the RTC block (`0x050260cc`, `0x05025004`, `0x05025008`), as `reset` of
Milk-V's U-Boot does it. If that does nothing, SBI is tried.

**The cache:** devices do not see it, and the C906 is older than the standard instructions for it. `board.c` uses
those of T-Head: *clean* before a device reads memory, *flush* around writing. DMA buffers begin and end on a line of
64 bytes, so that nothing else is in the same line.

## USB

The USB-A plug and the USB-C plug share one controller. `board_on()` in `dwc2.c` does what `usb-host.sh` of Milk-V
does: GPIOA30 = 1 (use the USB-A plug), wait, GPIOB5 = 1 (5 V on). **The USB-C plug can then only be used for power.**

One USB-A plug and three devices: use a **hub with its own power supply**, with the DisplayLink adapter, the keyboard
and the mouse in it. The adapter alone may take 500 mA.

The controller has "host channels". Three are used: control transfers, reports of keyboard and mouse, and the
picture. A slow keyboard behind a fast hub needs "split transactions"; the driver does both halves itself. Plugging in
and pulling out works for everything, also for the screen.

## The screen: DisplayLink

Only adapters for **USB 2.0** (chips DL-1x0 and DL-1x5) work: the ones of the `udl` driver of Linux, USB vendor
`17e9`. Adapters for USB 3 are encrypted and need a closed driver. `lsusb` on a PC shows the number.

The adapter has its own memory with the picture. The kernel keeps the picture in RAM, compares it with what was sent
before, and sends the pixels that changed, compressed. The limit is the cable: about 35 MB/s in practice **[A]**.

| Picture changes completely, without compression | Data | At 35 MB/s |
| --- | --- | --- |
| 320x200 at double size (Doom), each pixel twice | at most 0.5 MB | about 15 ms |
| 640x480 | 0.6 MB | 18 ms |
| 1024x768 | 1.6 MB | 45 ms |

So Doom should be fine, and large sizes of Quake slow. The adapter does not tell when it shows a picture, so
"vertical blank" is a clock of 60 Hz. The sizes are the same as on the VisionFive: 640x480 to 1280x1024, as far as the
adapter allows.

## The SD card as drive C:

Each partition with FAT whose **label starts with `DOS`** becomes a drive. The other partitions, such as the one that the
board starts from, are never written. So one card can start the board, keep Linux, and have a drive C:.

Make it on a PC in free space of the card (**check the device name with `lsblk` first**; `/dev/sdX` is an example):

```bash
sudo parted /dev/sdX print free                  # where is free space?
sudo parted /dev/sdX mkpart primary fat32 2GiB 6GiB      # with the numbers that you saw
sudo mkfs.fat -F 32 -n DOS /dev/sdXn             # the NEW partition; this erases it
```

Games: copy `DOOM.EXE` and the WAD file to a directory there on the PC, for example `DOOM`.

The driver copies the data with the CPU (no DMA), at 25 or 50 MHz over 4 wires: 10 to 20 MB/s **[A]**.

## Starting DOS

Serial cable (3.3 V): see the pin-out of Milk-V. Stop U-Boot with a key; its prompt is `soph# `.

**From the computer**, over the network (TFTP) or else the serial cable:

```bash
make BOARD=sg2000 run         # or test, testdisk
```

**From the SD card**, without a network:

```bash
make BOARD=sg2000 sdfiles     # then copy build/sg2000/sdcard/DOS to the first partition of the card
```

```text
setenv initrd_high 0xffffffffffffffff
setenv fdt_high 0xffffffffffffffff
load mmc 0:1 0x80200000 DOS/KERNEL.IMG
load mmc 0:1 0x9c000000 DOS/DISK.IMG
setenv bootargs
booti 0x80200000 0x9c000000:${filesize} ${fdtcontroladdr}
```

If `${fdtcontroladdr}` is empty or `booti` does not like it, use the device tree of Linux that is on the card
**[S: notes of the user]**: `load mmc 0:1 0x9fe00000 sg2000_milkv_duos_musl_riscv64_sd.dtb`, load `DISK.IMG` *after* it
(because of `${filesize}`), and end the last line with `0x9fe00000`.

When this works, `setenv bootcmd '...'` with the same commands and `saveenv` makes DOS start by itself.

## First time on the board

1. `python3 -I board-tools/uboot.py 'version' 'help' 'printenv' 'mmc part' 'bdinfo'` with `BOARD=sg2000`: are the prompt, `booti`,
   `dhcp`, `tftpboot`, `loady` and `fdtcontroladdr` there? If not, change `board-tools/boards.py`.
2. `make BOARD=sg2000 run` with **nothing in the USB plug**: DOS on the serial port.
3. `make BOARD=sg2000 test`: files, programs, traps and the reset.
4. A keyboard alone, then the hub, then the DisplayLink adapter. The kernel prints what it finds:
   `USB: DWC2 ..., DisplayLink 17e9:...., keyboard ...`.
5. `vidtest`, then `vidtest g` for the speed.
6. A card with a `DOS` partition, `make BOARD=sg2000 testdisk`.
7. Doom.

For more text from the USB driver: `make -s BOARD=sg2000 K=build/dbg CC="riscv64-linux-gnu-gcc -DUSB_DEBUG" build/dbg/kernel.img`.

## What can go wrong

- **Nothing after `Starting kernel`:** the load address, or the UART. Try `booti` with Linux first.
- **`USB: ... failed`, or it hangs there:** clocks, reset or pins in `board_on()`. Compare the registers with
  `md.l 0x04340000` in U-Boot.
- **USB sees nothing:** the 5 V. Is the light of the hub on?
- **USB works sometimes, or strange numbers:** the cache instructions. They cannot be tested in QEMU, where there is no
  cache.
- **The keyboard works directly but not in the hub:** split transactions.
- **The picture has wrong colours or lines:** the mode registers in `dlink.c`; compare with `udl_modeset.c` of Linux.
- **`SD card: does not start`:** the clock of the controller; 375 MHz is assumed (`SOURCE_KHZ`).
- **Memory:** U-Boot moves the RAM disk or the device tree above `0x9e000000`, where the system of the second core is.
  `initrd_high` and `fdt_high` prevent that.

## Later

- **Sound with a USB sound card.** USB Audio Class 1 at full speed: 48 kHz stereo 16 bits is a packet of 192 bytes each
  millisecond ("isochronous", without repeating). It needs a fourth channel in `dwc2.c` with an interrupt each
  millisecond, split transactions behind a fast hub (at most 188 bytes in each of the parts), and `sound.c` with
  the same functions as `kernel/jh7110/sound.c`. Look first at `lsusb -v` of the card on a PC: it needs an `Audio Streaming`
  interface with 2 channels, 16 bits, 44100 or 48000 Hz, and `bcdADC 1.00`.
- **Sound of the board itself:** the chip has an audio output on the pins; not looked at yet.
- **Network:** the DesignWare Ethernet controller at `0x04070000` with the PHY in the chip.
