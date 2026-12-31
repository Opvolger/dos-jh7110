# Milk-V Duo S

Status (2026-12-31): **works on the board**, all tests pass. DOS starts from the SD card, with the picture on a USB DisplayLink adapter, a USB
keyboard and mouse, and the SD card as drive C:. Doom, Quake and Quake II were played on it. Sound comes from a USB sound card.
The network works at 100 Mbit/s.

![SYSFETCH in DOS on the Milk-V Duo S, photo of the monitor](images/milkv-duo-s/sysfetch.jpg)

## Do it yourself

### What you need

| Part | Tried with |
| --- | --- |
| Milk-V Duo S, 512 MB | the version without eMMC. The switch on the board in the position **RISC-V**, not ARM |
| Micro SD card, 2 GB or more | 64 GB; everything on it is erased |
| DisplayLink adapter for **USB 2.0** | USB to VGA, `17e9:037b`. Adapters for USB 3 do not work; see *The screen* |
| USB hub, keyboard, mouse | without its own power supply it was enough for the screen, keyboard and mouse |
| For sound: USB sound card, and then a hub **with its own power supply** | C-Media, `8086:0808`; see *Sound* |
| 5 V supply on the USB-C plug | **not the PC**, if you want to switch the board off by its power |
| USB serial adapter, **3.3 V** | needed for the first start and to find problems |

Serial cable, on header J3 (115200 baud). Do not connect the 3.3 V or 5 V wire:

| Duo S | Adapter |
| --- | --- |
| pin 6, ground | GND |
| pin 8, transmit | RX |
| pin 10, receive | TX |

### 1. Make the card

Build DOS (see *Get the source and build it* in the README), then:

```bash
make -j8 BOARD=sg2000
```

Get `milkv-duos-musl-riscv64-sd_v2.0.2.img.zip` from
[github.com/milkv-duo/duo-buildroot-sdk-v2/releases](https://github.com/milkv-duo/duo-buildroot-sdk-v2/releases) and unpack it. It has
the first start code and U-Boot. This adds DOS and a partition of 1 GB for drive C: (a last number gives another size in MB):

```bash
board-tools/mksd.sh milkv-duos-musl-riscv64-sd_v2.0.2.img build/duos-dos.img
```

Find the card with `lsblk`, look twice, and write it. **This erases the card**; `/dev/sdX` is an example:

```bash
sudo dd if=build/duos-dos.img of=/dev/sdX bs=4M oflag=direct conv=fsync status=progress
```

Without `oflag=direct` nothing seems to happen for minutes: the PC takes it all in its memory first. If the card reader
disappears while writing, unplug it, look again with `lsblk` (the name can change) and check that `/dev/sdX` is a disk
(`ls -l` begins with `b`); else `dd` makes a file with that name.

### 2. Start

Card in the board, everything connected, power on. The image starts DOS by itself (5.4 seconds until the prompt).
By hand, see *Starting DOS*. The serial port shows:

```text
DOS for RISC-V (SG2000), built ...
Milk-V DuoS, hart 0, SBI 0.3
Memory: 510 MB, for DOS: 307 MB
RAM disk A: 1440 KB
USB: DWC2 4.20a, DisplayLink 17e9:037b, mouse 0000:3825, keyboard 03f0:0024
SD card: 4 wires, 46875 kHz
C: is SD card partition 4, 1048576 KB
```

**The picture is too high or too low?** With VGA the screen must guess where the picture begins. Press its **AUTO** button
while something bright fills the picture, such as a game.

### 3. Games

Put the card in the PC and copy to the partition `DOS`: `\DOOM` with `DOOM.EXE` and `DOOM.WAD`, `\QUAKE` with `QUAKE.EXE` and
`ID1\PAK0.PAK`, `PAK1.PAK`, `\QUAKE2` with `QUAKE2.EXE` and `BASEQ2\PAK0.PAK` and so on. The programs are in `build/games/` after
`make games`; the data are yours, from the games that you own.

Quake runs at 25 pictures per second at 640x480 and 43 at 320x240 (`quake -width 320 -height 240`), Quake II at 20 and 32, Doom at 71. All
sizes: [milkv-duo.md](milkv-duo.md#speed).

### Linux again

The start file of Milk-V is still on the first partition as `linux.sd`. In U-Boot:

```text
load mmc 0:1 0x81800000 linux.sd
setenv bootargs root=/dev/mmcblk0p3 rootwait rw console=ttyS0,115200
bootm 0x81800000#config-sg2000_milkv_duos_musl_riscv64_sd
```

Or copy it over `boot.sd`. **[A: these commands were not tried]**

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
| Sound | a USB sound card, see *Sound* |
| Network | in the chip: DesignWare MAC 3.7 `0x04070000` with a PHY for 100 Mbit/s, see *Network* |

**Reset:** a warm reset with the registers of the RTC block (`0x050260cc`, `0x05025004`, `0x05025008`), as `reset` of
Milk-V's U-Boot does it. If that does nothing, SBI is tried.

**The cache:** devices do not see it, and the C906 is older than the standard instructions for it. `board.c` uses
those of T-Head: *clean* before a device reads memory, *flush* around writing. DMA buffers begin and end on a line of
64 bytes, so that nothing else is in the same line.

## USB

The USB-A plug and the USB-C plug share one controller. `board_on()` in `dwc2.c` does what `usb-host.sh` of Milk-V
does: GPIOA30 = 1 (use the USB-A plug), wait, GPIOB5 = 1 (5 V on). **The USB-C plug can then only be used for power.**

One USB-A plug and three devices: use a hub. One without its own power supply worked here, also in Quake II; the adapter may take
500 mA, so if the screen disappears or the board restarts, try a hub with its own supply.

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

Measured on the board: `vidtest g` (320x200, enlarged, each picture different) 17.5 ms for each picture. The adapter does not tell when it shows a picture, so
"vertical blank" is a clock of 60 Hz. The sizes are the same as on the VisionFive: 640x480 to 1280x1024, as far as the
adapter allows.

## Sound

A USB sound card of USB Audio Class 1, full speed, with 2 channels of 16 bits at 44100 Hz (`lsusb -v`: `bcdADC 1.00`, `tSamFreq 44100`).
Tried: a cheap C-Media card, `8086:0808`. Its light goes on when DOS has set it up.

- **Use a hub with its own power supply.** With the screen, keyboard, mouse, sound card and headphones on a hub without one, the
  sound card and the keyboard stopped answering when the headphones were plugged in. Linux could not start the sound card
  then either. With a powered hub everything worked at once, and a hum in the headphones was gone.
- The card gets a packet of 44 or 45 frames each millisecond, as the first half of a split transaction. At 44100 Hz it fits in
  one (188 bytes), at 48000 Hz it would need two. An interrupt at each microframe is on only while something plays; when
  interrupts are off for long (drawing, the SD card), the loops of those drivers call `usb_sound_poll`.
- `SNDTEST` plays two tones and a beep. Programs use `INT 66h`, as on the VisionFive.

## Network

`DHCP`, `PING` and `HTGET` work as on the VisionFive (`docs/network.md`); the driver is `kernel/sg2000/net.c`. Measured: 11.8 MB/s from a PC,
the full speed of the cable, and 7.8 MB/s when `HTGET` writes to the SD card.

- U-Boot sets up the PHY in the chip at each start, with many registers that have no public description. The driver
  relies on that and does only the controller: old "normal" descriptors, one in each line of the cache.
- The board has no hardware address of its own, and U-Boot makes up another one at each start. DOS makes a fixed one, `02:...`, from
  the number at `0x0305010c` and `0x03050110` in the fuses. That it differs for each chip is assumed **[A]**.
- A cable that is pulled out or plugged in is seen within half a second.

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

The driver copies the data with the CPU (no DMA), at 47 MHz over 4 wires. Measured: 17 to 19 MB/s read, 10 MB/s write.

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

**By itself:** U-Boot starts the file `boot.sd` on the first partition. `make BOARD=sg2000 sdfiles BOOT_SD=linux.sd` makes one with DOS from
the original of Milk-V (for its device tree); `mksd.sh` does this too.

## What was found on the board

- **The version register of the USB controller cannot be read during its reset.** `USB: reset failed (10 = a0000001)`: the driver
  read the version then, thought that the chip was older, and waited for a bit that never clears. It reads it before now.
- Right as assumed: SD clock 375 MHz, interrupts 30 (USB) and 44 (serial), the pins that switch USB-A on (all compared with
  Linux on the same board), the cache instructions, the reset, split transactions for keyboard and mouse behind the hub.
- U-Boot has its settings `nowhere`: `saveenv` does nothing useful. So the start is changed with the file `boot.sd`.
- U-Boot can write to the card (`fatwrite`), so a new file can also come over the serial cable (`loady`).
- With no card, the board shows up on a PC as `3346:1000 CVITEK USB Com Port`, again and again every 9 seconds.
- Quake stopped without a sound card (a mistake in the original); repaired.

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

- **Sound of the board itself:** the chip has an audio output on the pins; not looked at yet.

## Pictures of the games

Photos of the monitor, during the demos of the games (`-timedemo demo1`).

![Doom in DOS on the Milk-V Duo S](images/milkv-duo-s/doom-1.jpg)

![Doom in DOS on the Milk-V Duo S](images/milkv-duo-s/doom-2.jpg)

![Quake in DOS on the Milk-V Duo S](images/milkv-duo-s/quake-1.jpg)

![Quake in DOS on the Milk-V Duo S](images/milkv-duo-s/quake-2.jpg)

![Quake in DOS on the Milk-V Duo S](images/milkv-duo-s/quake-3.jpg)

![Quake II in DOS on the Milk-V Duo S](images/milkv-duo-s/quake2-1.jpg)

![Quake II in DOS on the Milk-V Duo S](images/milkv-duo-s/quake2-2.jpg)
