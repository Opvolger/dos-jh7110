# Milk-V Jupiter (SpacemiT K1)

Status (2026-12-31): **the kernel started on the board** at the first try, over the network, and DOS works on the serial port with the RAM disk.
After that, drivers were written for the screen, USB, the eMMC, the network and the restart. They ran on the board for the first time on 2026-12-31:
**`make BOARD=k1 test` passes, the screen and USB work, and Doom, Quake and Quake II run their demos**, also from drive C: on the eMMC.

| Part | On the board | In QEMU |
| --- | --- | --- |
| Start, serial port, DOS on the RAM disk | **works** ; `make test` passes | `make test` passes |
| Restart (`reboot`) | **works**, with the watchdog; the way of the SBI fails with error -2 | only the SBI way |
| USB: keyboard, mouse, hub (USB 2.0) | **works**: the user played Quake II with keyboard and mouse | passes, also unplugging |
| Drive C: on the eMMC | **works**: `make testdisk` passes; 22 MB/s read, 28 MB/s write. Doom, Quake and Quake II are on it | passes |
| Network, 1 Gbit/s | **works**: `DHCP` and `PING`. Now and then an answer takes 160 to 300 ms instead of 2 ms; not known why. `HTGET` not tried yet | passes |
| Screen, HDMI 640x480 to 1280x1024 | **works**: `testvideo` and `testvesa` pass, all 12 sizes. In the first picture about 4 pixels at the left were missing, later not any more | there is no model of it |
| Sound | no driver, see [Sound](#sound) | |
| NVMe, SD card, USB 3, WiFi | no driver | |

The models in QEMU are made from the same sources as the drivers, by the same author: they find mistakes in the code, not wrong ideas about the chip.

## Do it yourself

You need the board, a 12 V supply, a USB serial adapter for 3.3 V on the debug pins (transmit, receive, ground), an SD card with
an image that starts U-Boot (here LibreELEC; an image of Milk-V has it too), and a network cable to a computer with a TFTP server. DOS is loaded into
the memory; nothing is written to the SD card.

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
- **Off is not off:** a USB hub with its own supply feeds the board. Pull it out, or take away the supply of the hub.
- **The board does not start when the power comes back.** After some power cuts at the plug it stayed off (0 W, no text), also
  after five minutes without power. It then needs the power button, about one second. So restart it with `reboot` or `reset`, and do not switch
  the plug. The reason is not known.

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
- **Drive C:** (`kernel/sdhci/sdhci.c`): the driver for the SD card of the Duo S, now shared and also for eMMC: 8 wires at 51.2 MHz, no DMA.
  DOS uses the eMMC and not the SD card, so the Linux on the card stays as it is. It uses partitions with a name that starts with `DOS`.
- **Network** (`kernel/k1/net.c`): the port that Linux calls `eth0`. The controller has four descriptors in one line of the cache, so receive buffers
  go back four at a time, and a frame is sent when the one before it is away.

## Speed

Pictures per second in `-timedemo demo1`, for example `quake -width 320 -height 240 -timedemo demo1`. HDMI, **without sound**, the games on a
RAM disk, one run each (2026-12-31).

| Size | Quake | Quake II |
| --- | --- | --- |
| 320x240 | 215.2 | 138.8 |
| 640x400 | 124.0 | 87.2 |
| 640x480 (default) | 104.6 | 76.2 |
| 800x600 | 74.2 | 56.7 |
| 1024x768 | 49.9 | 39.7 |
| 1280x1024 | 32.0 | 26.4 |

Doom: 360.5, Doom II: 303.4 (320x200).

## Sound

Not made. What the kernel of SpacemiT (6.6) does for sound over HDMI, for whoever goes on with it:

- Audio on in HDMI: bit 0 of `0xc0400530`. Samples go to `0xc0883980`, by a small DMA unit at `0xc0883800` with an enable bit at `0xc0882050`.
- Descriptors of 16 bytes (bytes, source, destination, next) are in memory on the chip at `0xc08d0000`, the samples at `0xc08d0400` (15 KB).
- 48 kHz only. Each sample is a word with 24 bits of sound and the status bits of IEC 60958, made by the CPU.
- The interrupt of the DMA unit arrives **through a second processor** (RCPU) that runs its own firmware. We would have to look at the
  registers instead. Not known: whether the clock (`0x2044` in the unit of the RCPU) is on when Linux has not started. Look with `md` in U-Boot
  first; a unit without a clock hangs the CPU.

The other possibility is a USB sound card, as on the Duo S; the xHCI driver cannot do that kind of transfer yet.

## Next

1. On the board: `HTGET`, and why some answers to `PING` are slow.
2. DOS that starts by itself. Drive C: is there: `make BOARD=k1 formatnvme` (**this erases the eMMC**) made it, `make BOARD=k1 installdoom`, `installquake` and `installquake2` fill it.
3. Play Doom and Quake by hand.
4. Sound.
