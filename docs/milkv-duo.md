# Milk-V Duo (the first one, 64 MB) on its IO board

Status (2026-12-31): **starts on the board, and the user played Doom (with sound), Quake and Quake II on it, and joined a
Quake II server over the network.** `make test` and `testdisk` pass on the board. This is for the first Milk-V Duo, with the Sophgo **CV1800B**
and 64 MB of memory, on the *Duo USB & Ethernet IO board* (4 x USB-A, network, USB-C for power). There is also a Duo 256M with the
SG2002: look at the text on the chip. This kernel is not made for that one.

The CV1800B is a small SG2000. In the sources of Milk-V all devices that we use have the same addresses and interrupts, so
`BOARD=cv1800b` uses the drivers of the Duo S (`SHARED` in `kernel/cv1800b/board.mk`). Read [milkv-duo-s.md](milkv-duo-s.md) too: screen,
sound, network and the card work in the same way.

Labels: **[S]** read in the sources or documentation of Milk-V; **[A]** assumed, look at it on the board.

![SYSFETCH in DOS on the Milk-V Duo, photo of the monitor](images/milkv-duo/sysfetch.jpg)

## Differences from the Duo S

| Part | Duo |
| --- | --- |
| RAM | 64 MB at `0x80000000`. The last 768 KB are for the second core **[S]**; DOS stays below `0x83f40000` |
| USB | always goes to the hub on the IO board, there is no pin to switch **[S: `usb-host.sh`]**. A USB hub with its own 5 V supply also feeds the board through the IO board (seen by the user): pull it out too for a real cold start |
| U-Boot | prompt `cv180x_c906# `; starts `boot.sd` from the first partition **[S]** |
| Serial port | pin 16 = transmit, pin 17 = receive, pin 18 = ground; 115200 baud, 3.3 V **[S]**. The IO board has a serial header; which pin is what: see the print on it |
| Largest picture | 1024 x 768 (`MAX_W`, `MAX_H` in `board.h`) |

## Memory

U-Boot reserves 26.5 MB at the end for a camera, and puts itself and the RAM disk below that **[S]**. DOS would get much less than half
of the memory. So the kernel moves the RAM disk to the end of the memory, over U-Boot (`REUSE_BOOT_MEMORY`). DOS then has **52 MB**.

Measured in the model, with 64 MB. "Used" is how much memory was ever written to:

| Program | Result | Used |
| --- | --- | --- |
| Doom II | demos play | 28 MB |
| Quake, and the expansion *hipnotic* | demos and maps play. It takes 32 MB when 64 MB is not there; `-mem 16` is possible too | 9 to 13 MB |
| Quake II | all 39 maps of the game load, 6 or 7 after each other in one run | 26 to 29 MB |

Quake II asked for 16 MB in one piece for each map; the second map failed. Now it takes the largest piece there is
(`games/quake2generic/riscvdos/q_hunk_riscvdos.c`).

On the board DOS has the same 52 MB.

## Speed

Measured on both boards, with sound and the picture on a DisplayLink adapter: pictures per second in `-timedemo demo1`, for example
`quake -width 320 -height 240 -timedemo demo1`. One run each.

| Game | Duo | Duo S |
| --- | --- | --- |
| Doom, 320x200 | 70.3 | 70.6 |
| Doom II, 320x200 | 65.7 | 69.1 |
| Quake, 320x240 | 41.3 | 43.3 |
| Quake, 640x400 | 28.7 | 29.8 |
| Quake, 640x480 (default) | 24.3 | 25.2 |
| Quake, 800x600 | 17.2 | 17.8 |
| Quake, 1024x768 | 11.6 | 12.0 |
| Quake II, 320x240 | 30.7 | 32.2 |
| Quake II, 640x480 (default) | 19.0 | 19.8 |
| Quake II, 800x600 | 13.9 | 14.4 |
| Quake II, 1024x768 | 9.6 | 10.0 |

The same card and the same programs on both. The Duo is 1 to 5% slower: the processor is the same, the memory perhaps not **[A]**. Doom needs
35 for normal play. For Quake and Quake II 320x240 is the best choice.

## Make the card

```bash
make -j8 BOARD=cv1800b
BOARD=cv1800b board-tools/mksd.sh milkv-duo-musl-riscv64-sd_v2.0.2.img build/duo-dos.img
```

The first image is from [the releases of Milk-V](https://github.com/milkv-duo/duo-buildroot-sdk-v2/releases); the script stops if it is
the one of another board. Write it to a card as for the Duo S. It has a partition of 1 GB for drive C:, where the games go.

## The first start

1. Only the card and the serial port. If it stays silent, exchange RX and TX. It shows: `DOS for RISC-V (CV1800B)`, `Memory: 63 MB, for DOS: 52 MB`, and a prompt.
2. `make BOARD=cv1800b test`, with the network cable: U-Boot loads the kernel from this computer. There is room for about 6 MB, so
   the games go on the card in the PC.
3. The USB devices: DisplayLink adapter, keyboard, mouse, sound card. The hub is already on the IO board. If nothing is found, first look
   for the 5 V on the ports.
4. `testdisk`, `DHCP`, then Doom, Quake and Quake II.

### One card for the Duo and the Duo S

Only `fip.bin` and `boot.sd` on the first partition differ. The card of the Duo S started the Duo after these two were replaced by those of
the Duo image; the partitions and the games stayed. The old ones are on it as `fip-duos.bin` and `boot-duos.sd`, to change back. The games
must be the newest builds, for 64 MB.

## In QEMU

`make testqemu` runs the tests on the machine `duo` (64 MB) too: DOS, SD card, USB, VESA modes, network and the speed of the picture.
The devices are those of the model of the Duo S.

## Pictures of the games

Photos of the monitor, during the demos of the games (`-timedemo demo1`).

![Doom in DOS on the Milk-V Duo](images/milkv-duo/doom-1.jpg)

![Doom in DOS on the Milk-V Duo](images/milkv-duo/doom-2.jpg)

![Doom in DOS on the Milk-V Duo](images/milkv-duo/doom-3.jpg)

![Doom in DOS on the Milk-V Duo](images/milkv-duo/doom-4.jpg)

![Quake in DOS on the Milk-V Duo](images/milkv-duo/quake-1.jpg)

![Quake in DOS on the Milk-V Duo](images/milkv-duo/quake-2.jpg)

![Quake in DOS on the Milk-V Duo](images/milkv-duo/quake-3.jpg)

![Quake II in DOS on the Milk-V Duo](images/milkv-duo/quake2-1.jpg)

![Quake II in DOS on the Milk-V Duo](images/milkv-duo/quake2-2.jpg)

![Quake II in DOS on the Milk-V Duo](images/milkv-duo/quake2-3.jpg)

![Quake II in DOS on the Milk-V Duo](images/milkv-duo/quake2-4.jpg)
