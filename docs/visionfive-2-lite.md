# StarFive VisionFive 2 Lite

Status (2026-12-31): **works on the board**: HDMI picture and sound, USB keyboard and mouse, an NVMe disk as drive C:, network at 1 Gbit/s, Doom,
Quake and Quake II. This was the first board of the project. All automatic tests pass on it.

![SYSFETCH in DOS on the VisionFive 2 Lite](images/visionfive-2-lite/sysfetch.png)

## Do it yourself

### What you need

- A **StarFive VisionFive 2 Lite** (JH7110S) with U-Boot in its SPI flash. This is the only board it was tested on
  (8 GB of RAM, U-Boot 2026.10). The normal VisionFive 2 has its USB ports on another controller, so expect
  at least the keyboard and mouse not to work there.
- A USB serial adapter for **3.3 V**, on the 40-pin header: pin 6 = ground, pin 8 = transmit of the board (to
  RX of the adapter), pin 10 = receive (to TX). Do not connect the 5 V or 3.3 V wire.
- An HDMI screen, a USB keyboard and mouse.
- An NVMe disk **that may be erased**. Without it DOS runs from a RAM disk, but nothing is kept and Doom does not fit.
- A Linux computer. A network cable from the board to the same network makes loading fast; it also works
  over the serial cable alone, at about 11 KB/s (a few minutes for DOS, too slow for Doom).

First get the source and build it, see *Get the source and build it* in the [README](../README.md#get-the-source-and-build-it). The VisionFive is
the default board, so `make -j8` is enough.

### 1. Prepare loading

Your user must be allowed to use the serial port (group `dialout`; log in again after
`sudo usermod -aG dialout $USER`). If it is not `/dev/ttyUSB0`, set `SERIAL_PORT`.

For loading over the network, serve this directory with TFTP, for example:

```bash
docker run -d --name tftp --network host -v "$(pwd)":/var/tftpboot pghalliday/tftp
sudo firewall-cmd --add-service=tftp        # Fedora, until the next restart of the firewall
```

The board gets its address with DHCP. `TFTP_SERVER` overrides the address of your computer.

### 2. First start, without changing anything on the board

Switch the board on with the serial cable connected, press a key when U-Boot says `Hit any key to stop autoboot`, and close
your terminal program at the prompt `StarFive # `. Then:

```bash
make run
```

DOS appears on the HDMI screen, and you can type on the USB keyboard. The same screen is on the serial port:
`picocom -b 115200 /dev/ttyUSB0` (leave with Ctrl-A Ctrl-X). `make test` runs the self test. Everything is in RAM until here.

### 3. Install it on the NVMe disk

```bash
make formatnvme     # ERASES the whole NVMe disk of the board (asks first) and makes drive C: of 8 GB
make installdos     # copies DOS to C:\BOOT
```

Type `reset` at the U-Boot prompt, or switch the board off and on: DOS starts by itself in about 15 seconds. This uses
`bootflow scan`, the boot command of recent versions of U-Boot. If yours does something else, stop it and try
`load nvme 0:1 0x43900000 /BOOT/BOOT.SCR; setenv devtype nvme; setenv devnum 0; setenv distro_bootpart 1; source 0x43900000`
(not tested on other versions).

### 4. Doom

The game data is not included and not free, except the shareware `DOOM1.WAD`. Give your own files:

```bash
make installdoom WADS="/path/to/DOOM.WAD /path/to/DOOM2.WAD"
```

Without `WADS` it looks for the Steam versions. Every WAD file gets its own directory. On the board:

```text
c:
cd \doom
doom
```

`cd \doom2` for Doom II. Ctrl fires, space opens doors, Shift runs; the mouse works too.

### 5. Quake

Quake needs `PAK0.PAK` (shareware) and, for the complete game, `PAK1.PAK`. Give the directory that has `id1` in it:

```bash
make installquake QUAKE=/path/to/Quake                       # without QUAKE: the Steam version
make installquake GAMES="id1 hipnotic rogue"                 # also the two mission packs
make installquake GAMES=none                                 # only a new QUAKE.EXE
```

On the board: `c:`, `cd \quake`, `quake`. The mission packs: `quake -hipnotic`, `quake -rogue`. The mouse looks around
(`-nomlook` for walking, as in 1996). It starts in 640x480; choose another size in the menu under *Options*,
*Video Options*, or with `-width 1024`. Speed of `quake -width W -height H -timedemo demo1`, with sound:

| Size | Pictures per second |
| --- | --- |
| 320x240 | 156 |
| 640x400 | 78 |
| 640x480 | 65 |
| 800x600 | 44 |
| 1024x768 | 28 |
| 1280x720 | 25 |
| 1280x1024 | 17 |

### 6. Quake II

Quake II needs the directory `baseq2` with `PAK0.PAK`. Give the directory that has it:

```bash
make installquake2 QUAKE2="/path/to/Quake 2"                 # without QUAKE2: the Steam version
make installquake2 PARTS="pak0 more players"                 # without the films
make installquake2 PARTS=players                             # only what the other players look like
make installquake2 PARTS=none                                # only a new QUAKE2.EXE
```

It copies 370 MB in four parts, which takes about 11 minutes. On the board: `c:`, `cd \quake2`, `quake2`. F6 saves and F9
loads quickly. The size of the picture is in the menu under *Video*, or use `-width 1024`. Speed of
`quake2 -width W -height H -timedemo demo1`, with sound:

| Size | Pictures per second |
| --- | --- |
| 320x240 | 101 |
| 640x400 | 56 |
| 640x480 | 48 |
| 800x600 | 34 |
| 1024x768 | 23 |
| 1280x720 | 21 |
| 1280x1024 | 15 |

There is no music yet, and the mission packs do not work: each of them needs its own program. Playing with others: see
[network.md](network.md).

### 7. Network

`dhcp`, `ping`, `htget` and playing with others: see [network.md](network.md#use-it).

### If something goes wrong

- **Nothing on the serial port:** swap RX and TX, check the ground wire.
- **`*** TFTP failed`:** the firewall, or the TFTP server serves another directory.
- **`*** TIMEOUT waiting for b'StarFive # '`:** the scripts can restart the board from the DOS prompt, not from a game. Quit
  the game, or switch the board off and on and start the script at once.
- **Black HDMI screen:** the kernel starts with 640x480 at 60 Hz; what it found is on the serial port. If only a
  game is black, your screen may not know that size: try another one (`vidtest v` lists them, `vidtest v 105` tests one).
- **No drive C: in DOS:** only GPT partitions whose name starts with `DOS` are used.
- **The clock is wrong:** there is no battery clock yet. Use `date` and `time`.
- **Your own programs:** see *A new program* in the README, under *Working with the board*. Old `.EXE` files for a PC do not run.

## Board facts

- StarFive VisionFive 2 **Lite**, 8 GB RAM at `0x40000000`; OpenSBI uses the first `0x60000` bytes.
- U-Boot 2026.10 (LibreELEC build) from SPI flash, prompt `StarFive # `, boot hart 4, SBI 3.0.
- UART0 `0x10000000`: 8250 type, registers 4 bytes apart, 32-bit access. Time base 4 MHz.
- NVMe: 477 GB, PCI `1ed0:2283`; one 8 GB FAT32 partition `DOS`, the rest is free. **May be wiped.**
- USB: XHCI, with a keyboard and mouse connected (behind two hubs).
- **Reboot:** SBI SRST hangs (`pmic_ops: cannot read pmic power register`). The kernel uses the
  JH7110 watchdog instead (`kernel/jh7110/board.c`), which works.
- Without a network cable U-Boot says `EQOS_DMA_MODE_SWR stuck`: no clock from the PHY, not a fault.
- `booti` prints two `reserving fdt memory region failed` errors; harmless so far.

More about the drivers: [usb.md](usb.md), [video-and-sound.md](video-and-sound.md), [network.md](network.md).

## Pictures of the games

Taken from the HDMI output with a capture device.

![Doom in DOS on the VisionFive 2 Lite](images/visionfive-2-lite/doom.jpg)

![Quake in DOS on the VisionFive 2 Lite](images/visionfive-2-lite/quake.jpg)

![Quake II in DOS on the VisionFive 2 Lite](images/visionfive-2-lite/quake2.jpg)
