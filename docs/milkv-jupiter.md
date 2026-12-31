# Milk-V Jupiter (SpacemiT K1)

Status (2026-12-31): **works on the board**, all tests pass. DOS starts by itself from the eMMC, with HDMI picture and sound, USB keyboard and mouse
and network. Doom, Quake and Quake II were played on it, from drive C: on the eMMC.

| Part | On the board | In QEMU |
| --- | --- | --- |
| Start, serial port, DOS on the RAM disk | **works** ; `make test` passes | `make test` passes |
| Restart (`reboot`) | **works**, with the watchdog; the way of the SBI fails with error -2 | only the SBI way |
| USB: keyboard, mouse, hub (USB 2.0) | **works**: the user played Quake II with keyboard and mouse | passes, also unplugging |
| Drive C: on the eMMC | **works**: `make testdisk` passes; 22 MB/s read, 28 MB/s write. Doom, Quake and Quake II are on it | passes |
| Network, 1 Gbit/s | **works**: `DHCP`, `PING` (0.7 to 1.1 ms to the router), `HTGET` from the internet. About slow answers see [Things that went wrong](#things-that-went-wrong) | passes |
| Screen, HDMI 640x480 to 1280x1024 | **works**: `testvideo` and `testvesa` pass, all 12 sizes. In the first picture about 4 pixels at the left were missing, later not any more | there is no model of it |
| Sound over HDMI | **works**: `testsound` passes, and the user played Doom, Quake and Quake II with it. See [Sound](#sound) | there is no model of it |
| Start without a computer | **works**: DOS from the eMMC, 6.6 s after U-Boot begins, see [By itself](#by-itself) | |
| NVMe, SD card, USB 3, WiFi | no driver | |

The models in QEMU are made from the same sources as the drivers, by the same author: they find mistakes in the code, not wrong ideas about the chip.

![SYSFETCH in DOS on the Milk-V Jupiter](images/milkv-jupiter/sysfetch.png)

## Do it yourself

You need the board, a 12 V supply, a USB serial adapter for 3.3 V on the debug pins (transmit, receive, ground), an SD card with
an image that starts U-Boot (here LibreELEC; an image of Milk-V has it too), and a network cable to a computer with a TFTP server. DOS is loaded into
the memory; nothing is written to the SD card, until you want DOS to [start by itself](#by-itself).

```bash
make -j8 BOARD=k1            # build/k1/kernel.img and build/disk.img
make BOARD=k1 run            # load and start; make BOARD=k1 test does the tests too
picocom -b 115200 /dev/ttyUSB0
```

By hand, at the prompt of U-Boot (`=> `), with your own address for the TFTP server:

```text
dhcp
setenv serverip 192.168.1.2
tftpboot 0x10000000 build/k1/kernel.img
tftpboot 0x21000000 build/disk.img
setenv bootargs
booti 0x10000000 0x21000000:${filesize} ${fdtcontroladdr}
```

### By itself

1. `make BOARD=k1 formatnvme` makes drive C: on the eMMC. **This erases the eMMC.** Skip it if C: is there.
2. `make BOARD=k1 installdos` puts the kernel, the RAM disk and a start script (`board-tools/boot-k1.txt`) in `C:\BOOT`. Do this again after each change.
3. Change one line of `env_k1-x.txt` on the partition `bootfs` (the fifth) of the SD card. Keep a copy of the file. The line `bootcmd=...` becomes:

```text
bootcmd=if load mmc 2:1 0x20f00000 /BOOT/BOOT.SCR; then source 0x20f00000; fi; run autoboot
```

U-Boot stays on the SD card, so the card must stay in the board. When `C:\BOOT` is not there, the system on the SD card (LibreELEC) starts as before.
To start that system once: press `s` while U-Boot waits, then type `run autoboot`.

### Getting to the prompt of U-Boot

- **The key that stops the start is the letter `s`**, not Ctrl-C or any key. Do not send it before the text `U-Boot 2022` is there.
- The image had no waiting time. In `env_k1-x.txt` on the partition `bootfs` (the fifth) of the SD card, `bootdelay=0` was changed to `bootdelay=3`.
- Keep the first four partitions of the SD card (`fsbl`, `env`, `opensbi`, `uboot`): the board starts from them.

### Things that went wrong

- **Nothing on the serial port, or keys do not arrive:** transmit and receive were the wrong way round, or a wire was loose.
- **U-Boot restarts with "Failed to allocate ... device tree - allocation error"** when the size of the RAM disk is not a multiple of 4 KB. `run.py` rounds
  it up. By hand: do the same with the size after `booti ... :`.
- **`crc32` of this U-Boot prints nothing.** Give it a third address and look there with `md.b`; `run.py` does that.
- **USB: the reset of xHCI does not end** when the USB 3 PHY (`0xc0b10000`) is off, also when only USB 2.0 is used.
- **Slow answers to `PING` (50 to 300 ms) were not the fault of DOS.** The computer that answered had a cable and WiFi in the same network. Linux answers
  the question "who has this address" on both, and when WiFi was first, all packets went that way. Seen in the counters of the computer: in the slow
  series the bytes came in through WiFi. Switch WiFi off on that computer (or set `net.ipv4.conf.all.arp_ignore=1`; not tried). To the router every answer took about 1 ms.
- **Off is not off:** a USB hub with its own supply feeds the board. Pull it out, or take away the supply of the hub.
- **The board does not start when the power comes back.** After some power cuts at the plug it stayed off (0 W, no text), also
  after five minutes without power. It then needs the power button, about one second. So restart it with `reboot` or `reset`, and do not switch
  the plug. The reason is not known. On 2026-12-31 it stayed off again after a
  minute without power at the plug; taking the power out and putting it in again by hand started it, and DOS came up by itself.

## What the kernel uses

From Linux 7.3 (`k1.dtsi` and its drivers), and U-Boot 2022.10 and Linux 6.6 of SpacemiT. **[B]** was seen on the board.

| Part | Value |
| --- | --- |
| RAM | from address 0: 2 GB **[B]**, then a hole, the rest from `0x100000000`. DOS uses only the first part, below `0x70000000` |
| Kernel | runs at `0x00200000` **[B]**: `booti` copies it to 2 MB after the start of the RAM |
| Clock | time CSR at 24 MHz. `set_timer` of the SBI never gives an interrupt **[B]**, writing `stimecmp` (CSR `0x14d`) does **[B]** |
| Serial | UART0 `0xd4017000`, interrupt 42, registers 4 bytes apart **[B]** |
| Interrupts | PLIC `0xe0000000`, 159 interrupts; S-mode of core n is context 2n+1 **[B]** |
| Restart | watchdog `0xd4080000`, its clock in MPMU `0xd4050200` |
| Clocks and resets | APMU `0xd4282800`: USB `+0x5c`, HDMI `+0x1b8`, eMMC `+0x54` and `+0xe0`, network `+0x3e4` |
| Pins | functions `0xd401e000`, 4 bytes for each pin, the pins of the network at `4 * (n + 1)`; GPIO `0xd4019000` |
| USB | DWC3 `0xc0a00000`, interrupt 125; PHY `0xc0a30000`; hub VL817: GPIO 123 power, 124 reset, 97 the 5 V |
| Screen | display unit `0xc0440000`, HDMI `0xc0400500` |
| Sound | power APMU `+0x14c`, DMA `0xc0883800`, memory `0xc08d0000` **[B]**, see [Sound](#sound) |
| eMMC | SDHCI `0xd4281000`, `mmc 2` in U-Boot **[B]**; the SD card is `0xd4280000`, `mmc 0` **[B]** |
| Network | `0xcac80000`, PHY RTL8211F at address 1; its reset is GPIO 110 |
| U-Boot | puts itself at `0x76ec0000`, switches off both watchdogs and leaves HDMI on at 1920x1080 before it starts a kernel |

- **The UART is the Intel XScale kind:** bit 6 of the interrupt register switches the whole port on. Writing 1 there, as on the other
  boards, would switch it off. Bit 4 gives an interrupt when less has arrived than the limit of the buffer; without it single keys would not be seen.
- **Devices do not look in the cache.** The K1 has the standard instructions `cbo.clean` and `cbo.flush`, for lines of 64 bytes, and OpenSBI allows
  them for our kernel. `dma_flush` in `kernel/k1/board.h` is used wherever a device reads or writes memory; on boards where it is not needed it does nothing.
- **Devices reach only the first 2 GB** of the RAM, which is all that DOS uses.

## The drivers

- **USB** (`kernel/xhci/usb.c`, `kernel/k1/usb_power.c`): the xHCI driver of the VisionFive, now shared. Only the start of the chip is
  different. The USB 3 lines are not used; a keyboard does not need them.
- **Screen** (`kernel/k1/hdmi.c`): U-Boot has switched on the power and the clocks; the driver changes the signal and the PLL and shows its own picture.
  When U-Boot has not done that, the kernel says so and goes on without a screen. The numbers for the PLL are computed; they are the same
  as in the kernel of SpacemiT for the one signal that could be compared (108 MHz).
- **Sound** (`kernel/k1/sound.c`, `kernel/pcm/pcm.c`): see [Sound](#sound). `pcm.c` has the part that is the same for the USB sound card of the Duo S.
- **Drive C:** (`kernel/sdhci/sdhci.c`): the driver for the SD card of the Duo S, now shared and also for eMMC: 8 wires at 51.2 MHz, no DMA.
  DOS uses the eMMC and not the SD card, so the Linux on the card stays as it is. It uses partitions with a name that starts with `DOS`.
- **Network** (`kernel/k1/net.c`): the port that Linux calls `eth0`. The controller has four descriptors in one line of the cache, so receive buffers
  go back four at a time, and a frame is sent when the one before it is away.

## Speed

Pictures per second in `-timedemo demo1`, for example `quake -width 320 -height 240 -timedemo demo1`. HDMI, with sound, the games on
drive C:, one run each (2026-12-31). Without sound, before the driver was there, it was 1 to 5% more.

| Size | Quake | Quake II |
| --- | --- | --- |
| 320x240 | 203.8 | 132.5 |
| 640x400 | 118.5 | 84.3 |
| 640x480 (default) | 100.4 | 74.0 |
| 800x600 | 71.6 | 55.3 |
| 1024x768 | 48.5 | 38.9 |
| 1280x1024 | 31.3 | 26.0 |

Doom: 348.0, Doom II: 292.9 (320x200).

## Sound

48 kHz, 16 bits, stereo, over HDMI. Made after Linux 6.6 of SpacemiT (`adma-spacemit.c`, `spacemit-snd-pcm-dma.c`); all of this was seen on the board.

- **Power:** after U-Boot the audio part is off, and the CPU would hang at the first access. In APMU `+0x14c`: bits 13 (power) and 12 (clock), then
  0, 2 and 3 (out of reset), and wait for bit 23. The second processor in there (RCPU) stays off; no firmware is needed.
- **Clocks:** bits 10 and 11 of `0xd4090104`; `0x1ff7` in `0xc0882044` (24.576 MHz / 512); the bus in bits 4 to 6 of `0xc088c038`.
- **Way of the sound:** a DMA unit (`0xc0883800`, on with `0xc0882050`) copies words from memory on the chip to `0xc0883980`; bit 0 of `0xc0400530` sends them.
  `+0x30` first descriptor, `+0x40` control, `+0x10` the address where it is now. Do not write the stop bit (20) again when you start it.
- **Descriptors** of 16 bytes (bytes, source, destination, next) are at `0xc08d0000`, the sound at `0xc08d0400`: 15 KB, that is 40 ms.
- **Only this memory is good enough.** From the RAM, and also from the other memory on the chip (`0xc0800000`), the DMA unit runs but the sound is broken.
- **No interrupt:** it only goes to the RCPU. So the clock interrupt comes 146 times per second, and each time the kernel fills the 40 ms again.
- **Each sample** is a word: the sound in bits 8 to 23, bit 24 always 1, status bit 26 (1 in frames 25 and 32 of 192: 48 kHz), parity 27, first of 192 frames 30, always 1: 31.
- **640x480 has another signal than usual.** With the normal 25.2 MHz and 800 pixels per line the sound breaks off all the time, also with 27.7 MHz and 880 pixels;
  with 28.35 MHz and 900 it is good. We use 30.24 MHz and 960 pixels: the number of lines and the 60 Hz are the same. Why is not known. The larger sizes are good.

A USB sound card, as on the Duo S, does not work here: the xHCI driver cannot do that kind of transfer.

## Next

NVMe, SD card, WiFi: no driver.

## Pictures of the games

Taken from the HDMI output with a capture device.

![Doom in DOS on the Milk-V Jupiter](images/milkv-jupiter/doom.jpg)

![Quake in DOS on the Milk-V Jupiter](images/milkv-jupiter/quake.jpg)

![Quake II in DOS on the Milk-V Jupiter](images/milkv-jupiter/quake2.jpg)
