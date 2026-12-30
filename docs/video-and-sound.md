# Video and sound on the VisionFive 2 Lite: design

Status: design from before the drivers were written. Both now work on the board: `kernel/jh7110/hdmi.c` (the picture for programs: `kernel/video.c`) and
`kernel/jh7110/sound.c`. What had to be added for sound is in *Found on the board* in section 7.

Labels used below:

- **[V]** verified: read in the source that is named.
- **[C]** calculated here from verified values.
- **[A]** assumed: must be tested on the board (section 9).

Sources (short names):

| Name | What |
|---|---|
| `L74` | `~/code/linux-drm-jh7110/linux-7.4`: mainline 7.4-rc1 plus our own patches |
| `P74` | `~/code/linux-drm-jh7110/linux-7.4-patches` |
| `LVF` | `~/code/linux-drm-jh7110/linux-vf2-6.12`: StarFive's vendor kernel |
| `SFU` | <https://github.com/starfive-tech/u-boot>, branch `JH7110_VisionFive2_devel`, `drivers/video/starfive/` |
| `SCH` | [Lite schematic V1.10](https://doc-en.rvspace.org/VisionFive2Lite/PDF/VF2_LITE_V1.10_TF_20250818_SCH.pdf) |

## 1. Recommendation

- **Video:** bring HDMI up ourselves in a new `kernel/video.c`. One fixed mode, 640x480 at 60 Hz, 32 bits per
  pixel, no EDID. Text is drawn from the existing `cells[25][80]`; the serial terminal keeps working. The
  fallback mode is 1280x720.
- **Sound:** HDMI is the only sound output of the Lite. New `kernel/jh7110/sound.c`: I2S transmitter 0 fed by a DMA ring,
  48 kHz, 16 bit, stereo. Start only when the picture works, because sound travels inside the picture signal.
- **Do not** try to use U-Boot's screen (there is none) or the PWM-DAC (its pins go to the WiFi module on the Lite).

| Part | Estimated lines (without font data) |
|---|---|
| Power, clocks, resets, HDMI, PLL, display controller | 200-250 |
| Text drawing, cursor, hooks in `bios.c` | 80-120 |
| Mode 13h, palette, show frame | 60-90 |
| Sound: clocks, I2S, HDMI audio, DMA ring | 150-200 |
| Sound: INT interface and beep | 50-100 |
| Font | 4096 bytes of data |

The estimates are guesses based on the number of register writes below.

## 2. Does U-Boot help?

No.

- [V] `logs/uboot-info.log` (our U-Boot 2026.10): `stdout` only offers `serial@10000000`, `help` has no `bmp` or `cls`,
  and the memory map has no framebuffer reservation.
- [V] Upstream `configs/starfive_visionfive2_defconfig` has no `CONFIG_VIDEO`, in v2026.10 and in master, and
  `drivers/video` has no driver for this display controller or HDMI block. No config option or environment variable
  can turn it on.
- [V] StarFive's own U-Boot does have a driver (`SFU/sf_vop.c`, `sf_hdmi.c`, 1920x1080), but it switches HDMI off before
  it starts an OS (`sf_vop_remove`, `DM_FLAG_OS_PREPARE`). Using it means patching it and reflashing the boot flash.

StarFive's driver is still valuable: it is a second, bare-metal example of the same register sequence.

## 3. Video bring-up

Rule that matters most: **access to a block without power, clock or released reset can hang the bus** (comment in
`L74/drivers/phy/starfive/phy-jh7110-inno-hdmi.c`, `recalc_rate`). A trap handler does not help then; only the watchdog or a power cycle does. So
print a line on the serial port before each step while developing.

Base addresses [V] `L74/arch/riscv/boot/dts/starfive/jh7110.dtsi`:

| Block | Address | Line |
|---|---|---|
| L2 cache controller | `0x02010000` | 374 |
| STGCRG (clocks for DMA) | `0x10230000` | 635 |
| I2S transmitter 0 | `0x120B0000` | 809 |
| SYSCRG | `0x13020000` | 953 |
| Pin control (sys) | `0x13040000` | 987 |
| AXI DMA | `0x16050000` | 1151 |
| Power controller (PMU) | `0x17030000` | 1203 |
| Display controller DC8200 | `0x29400000`, irq 95 | 1299 |
| HDMI | `0x29590000`, irq 99 | 1318 |
| Display syscon | `0x295B0000` | 1344 |
| VOUTCRG | `0x295C0000` | 1349 |

Clock registers: bit 31 = on, bits 24-29 = input select, low bits = divider. The register is at `4 * index`
(`clk-starfive-jh71x0.h`, `dt-bindings/clock/starfive,jh7110-crg.h`). `kernel/jh7110/board.c` already works this way for the watchdog.

### Step 1: power, clocks, resets

Sources: `L74/drivers/pmdomain/starfive/jh71xx-pmu.c`, `L74/drivers/clk/starfive/clk-starfive-jh7110-{sys,vout}.c`,
`L74/drivers/reset/starfive/reset-starfive-jh7110.c`, clock and reset numbers in `include/dt-bindings`. All [V].

| # | What | Write |
|---|---|---|
| 1 | Display power domain (bit 4). Skip if `PMU+0x80` bit 4 is already set | `PMU+0x0C = 0x10`, then `PMU+0x44 = 0xFF`, `0x05`, `0x50`; wait for `PMU+0x80` bit 4 |
| 2 | Wait 50 ms (`sf_vop.c` does this) | |
| 3 | Bus clock for the display | `SYSCRG+0xF0` bit 31 |
| 4 | Release reset 26 | clear `SYSCRG+0x2F8` bit 26, wait for `+0x308` bit 26 |
| 5 | Clocks into the display block: source, AXI, AHB, HDMI MCLK | bit 31 of `SYSCRG+0xE8`, `0xF8`, `0xF4`, `0xFC` |
| 6 | Release reset 43 | clear `SYSCRG+0x2FC` bit 11, wait for `+0x30C` bit 11 |
| 7 | Clocks of DC8200: AXI, core, AHB | bit 31 of `VOUTCRG+0x10`, `0x14`, `0x18` |
| 8 | Clocks of HDMI: MCLK, BCLK, SYS | bit 31 of `VOUTCRG+0x3C`, `0x40`, `0x44` |
| 9 | Release resets 0, 1, 2 (DC8200) and 9 (HDMI) | clear bits in `VOUTCRG+0x48`, wait for `+0x4C` |

Keep the dividers as they are (read-modify-write). [A] The reset-value dividers are usable. Linux and the vendor code
also leave most of them alone. If the DC8200 stays silent, print these registers first.

### Step 2: display syscon

[V] `L74/drivers/gpu/drm/bridge/jh7110-inno-hdmi.c:168-180`:

- `0x295B0004`: bits 25-30 become `0x0C000000` (take the picture from the parallel output, 8 bits, RGB).
- `0x295B0008`: clear bit 4 (panel 0).

### Step 3: HDMI block and PLLs

A register number `r` is at `0x29590000 + 4 * r`; values are 8 bits. "Set bit" is read-modify-write.
Sources: `L74/drivers/gpu/drm/bridge/inno-hdmi.c:531-608, 805-934`, `L74/drivers/phy/phy-inno-hdmi.c:270-303`,
`L74/drivers/phy/starfive/phy-jh7110-inno-hdmi.c`. Order of the writes is the same in `SFU/sf_hdmi.c`.

1. Reset: reg `00` set bit 5, wait 100 us, set bit 6, wait 100 us. Then bit 4 = 1, bit 2 = 0, bit 0 = 1.
2. Standby: reg `00` bit 1 = 1; `E2`=0, `E3`=0, `E1`=0, `E0`=0x15.
3. Bias: `1B0` set bit 2; `1CC` = 0x0F.
4. Pre-PLL (pixel clock): `1A0` set bit 0 (off), clear bit 1. Write the values of the mode, then clear `1A0` bit 0 and wait
   for `1A9` bit 0 (up to 100 ms).
5. Post-PLL (serial clock): write `1AB`, `1AC`, `1AD`, then `1AA` = 0x0E. Wait for `1AF` bit 0.
6. Output drivers: `1B4` = 0x07, `1BE` = 0x71, `1B2` = 0x8F. Wait 50 ms. `CE` = 0, then `CE` = 1 (from `sf_hdmi.c:434-441`).
7. Pixel clock of the DC8200 from the HDMI PLL: `VOUTCRG+0x1C` = bit 31 + bit 24. Same for `+0x20`.

PLL values:

| Register | 640x480, 25.2 MHz | 1280x720, 74.25 MHz | 1920x1080, 148.5 MHz |
|---|---|---|---|
| `1A1` | 01 | 01 | 01 |
| `1A2` | **40** (fraction on) | 70 | 70 |
| `1A3` | 64 | 63 | 63 |
| `1A4` | 2F | 1A | 15 |
| `1A5` | 6C | 41 | 41 |
| `1A6` | 64 | 64 | 42 |
| `1D1` / `1D2` / `1D3` | **CC / CC / CD** | 0 | 0 |
| `1AB` / `1AC` / `1AD` | 01 / 50 / 0D | 01 / 14 / 01 | 01 / 14 / 01 |

About the 640x480 column:

- [V] Linux and StarFive both use `1A2` = 70 or F0 without a fraction for "25.2 MHz".
- [C] With the formula in `phy-inno-hdmi.c:168-250` that is 24 MHz * 100 / 96 = **25.0 MHz**, 0.8% too low (59.5 Hz).
  With a fraction of 0.8 (the bold values) it is exactly 25.2 MHz. The VCO is then 2419 MHz, inside the 1.4-3.2 GHz
  range that the same file mentions.
- [A] The fraction works for this table entry. If it does not lock, use 70 and accept 25.0 MHz.

The 720p and 1080p columns are exact [C]. Do not use 720x400 at 70 Hz: its table entry runs the VCO at 680 MHz [C], out of
range.

### Step 4: display controller DC8200

Offsets from `0x29400000`, output 0. Sources: `L74/drivers/gpu/drm/verisilicon/vs_crtc.c:55-73`,
`vs_primary_plane.c`, `vs_bridge.c`, `vs_*_regs.h`. All [V] except the packed values, which are [C].

First read the identity: `+0x20` = 0x8200, `+0x24` = 0x5720. Anything else: stop here.

| Offset | Meaning | 640x480 | 1280x720 |
|---|---|---|---|
| `1430` | total << 16, visible width | 03200280 | 06720500 |
| `1438` | horizontal sync | C1780290 | 42CB056E |
| `1440` | total << 16, visible height | 020D01E0 | 02EE02D0 |
| `1448` | vertical sync | C0F601EA | 416D02D5 |
| `1518` | format 5 (X8R8G8B8) << 26 | 14000000 | 14000000 |
| `1400` | framebuffer address | address | address |
| `1408` | bytes per line | 00000A00 | 00001400 |
| `24D8` | top left | 0 | 0 |
| `24E0`, `1810` | height << 15, width | 00F00280 | 01680500 |
| `2510` | no blending | 2 | 2 |
| `1CC0` | plane on + commit | 3000 | 3000 |
| `1CD0` | DisplayPort off | 0 | 0 |
| `14B8` | RGB888 output | 5 | 5 |
| `1418` | enable, data, clock, running | 1111 | 1111 |
| `1CCC` | start output 0 | 1 | 1 |
| `2518` | commit | 1 | 1 |

Sync value: `start | end << 15 | 1 << 30`, plus bit 31 for negative polarity.

Note the shift of 15, not 16, for sizes and positions ([V] `vs_plane.h:19-20`).

If this short list gives no picture, compare with the complete list for 1080p in `SFU/sf_vop.c:512-559`. It also writes a
few registers that Linux leaves alone (`1CE8`, `2508`, `2500`, `1540`-`154C`, `2540`-`254C`, `1468`, `24E8`).

### Step 5: HDMI timing and picture on

Same register numbering as step 3. [V] `inno-hdmi.c:805-985`, values [C].

| Registers | 640x480 | 1280x720 |
|---|---|---|
| `05` mute | 03 | 03 |
| `52` mode | 00 (DVI) | 00 |
| `08` polarity | 01 | 0D |
| `09` .. `12` | 20 03 A0 00 90 00 60 00 0D 02 | 72 06 72 01 04 01 28 00 EE 02 |
| `13` `14` `15` | 2D 23 02 | 1E 19 05 |
| `ED` `E7` `E8` | 1E 2C 01 | 1E 2C 01 |
| `01` `02` `04` | 01 30 18 | 01 30 18 |
| `03` | bit 7 = 0, bit 0 = 1 | same |
| `05` unmute | 00 | 00 |
| `00` | clear bit 1 (power up) | same |

- **EDID and I2C are not needed** for a fixed mode [V: `read_edid` in StarFive's U-Boot is a stub]. 640x480 is the mode every
  HDMI screen must accept.
- Is a screen connected? `C8` bit 7. Useful for a message, not needed to start.
- DVI mode needs no extra data packets. Sound needs HDMI mode, see section 7.
- Test aid: `C9` = 0x00 shows the test pattern of the HDMI block itself, `C9` = 0x10 is normal (`sf_hdmi.c:386`). It separates
  "HDMI is wrong" from "DC8200 is wrong".

### Power supplies

[V] `SCH`: the HDMI supplies come from the power chip (ALDO3 1.8 V, ALDO5 0.9 V); the 5 V for the plug is always on through a
diode (page 14). Linux does not switch them for HDMI. [A] They are on when U-Boot is done. If the PLL does not lock, check
this first (power chip at I2C5, address 0x36).

## 4. Framebuffer and caches

- 640 * 480 * 4 = 1.2 MB, below 4 GB because the address register is 32 bits. A static, 4 KB aligned array in the kernel is
  the simplest; DOS memory starts at `_end` and moves up by itself.
- [V] The display does not see the CPU caches: `dma-noncoherent` at `jh7110.dtsi:1295`.
- **Preferred: write through the uncached alias.** [V] RAM at `0x0_4000_0000` appears again, uncached, at `0x4_4000_0000`
  (`P74/0028-riscv-errata-sifive-Add-an-errata-to-simulate-Svpbmt.patch`). So the CPU uses `address + 0x4_0000_0000` and the
  DC8200 gets `address`. [A] Works in S-mode with paging off, and the PMP settings of OpenSBI allow it.
- Before the first use, remove old lines of the array from the cache, or they may later overwrite the picture.
- **Alternative: flush.** For each 64 bytes write the 64-bit address to `0x02010200`, with a `fence` before and after
  (`L74/drivers/cache/sifive_ccache.c:47, 148-165`). A full screen is 19200 writes.
- Reading from the uncached alias is slow. Never scroll by copying pixels; scroll `cells` and draw again.

Programs should not get the alias. Give them normal memory and let the kernel copy (section 6).

### Font

Use `default8x16.psfu.gz` from the **kbd** package, installed here in `/usr/lib/kbd/consolefonts/`.

- [V] The package is GPL-2.0-or-later, the same as this kernel. 256 characters of 8x16 after a 32 byte header.
- [V] Looked at 11 characters: smiley, cedilla, shading, single and double lines, block, sharp s and square are on their CP437
  places. The Unicode table of the font agrees.
- [A] The remaining characters. Compare the whole table with CP437 before use. The per-font origin is not recorded in the package; the licence is that of the package as a whole.

Not chosen: `L74/lib/fonts/font_8x16.c` is also CP437 but is marked GPL-2.0 (only), which would bind the whole kernel to that.
Generate a `.c` or `.bin` once and commit it, so that the build does not depend on kbd.

## 5. Text mode

- Draw 80x25 characters of 8x16 = 640x400, centred, with 40 black lines above and below.
- Keep `cells` in `kernel/bios.c` as the only truth. Add one function, `screen_cell(y, x)`, that draws one cell. Call it from:
  `draw` (after its loop), `fill`, `line_feed` (all rows), `con_putc`, and the `J` and `K` cases of `ansi`.
- Simpler: keep a second array with what is on the screen, and let `screen_update()` draw only the differences. Then `bios.c`
  needs one call at the end of `int10` and `con_putc`, and scrolling costs little when lines look alike. **Recommended.**
- Cursor: invert the lowest two lines of the cell; blink from the 18.2 Hz tick. Hide it with the existing `hidden`.
- Characters below 0x20 do have a picture here. `con_putc` drops them now because a terminal cannot show them; store them in `cells`
  and only skip the serial output.
- Colours: the 16 standard VGA colours, for example brown = `AA5500`. Bit 7 of the attribute is blink; bright background is easier
  and enough to start with.

## 6. Graphics for programs

Programs are recompiled, so real VGA ports and `A000:0000` are not needed. Proposed:

| Call | Meaning |
|---|---|
| INT 10h AX=0013h | 320x200, 256 colours. The kernel clears a 64000 byte buffer |
| INT 10h AX=0003h | back to text |
| INT 10h AX=1010h, 1012h | set one or more palette entries (6 bits per colour, as on VGA) |
| INT 10h AH=F0h (new) | returns the address of the 320x200 buffer in A0 |
| INT 10h AH=F1h (new) | show the buffer; with AL=1 wait for the vertical blank first |

**Built (2026-12-30):** this, and the VESA functions for other sizes; see *Design* in the README. HDMI signals, all 60 Hz:

| Signal | Clock | Horizontal: porch, sync, porch | Vertical | Sync | PHY `1A1`-`1A6` |
|---|---|---|---|---|---|
| 640x480 | 25.2 MHz | 16, 96, 48 | 10, 2, 33 | negative | 01 40 64 2F 6C 64, fraction CC CC CD |
| 800x600 | 40 MHz | 40, 128, 88 | 1, 4, 23 | positive | 01 70 50 2A 4C 42 |
| 1024x768 | 65 MHz | 24, 136, 160 | 3, 6, 29 | negative | 01 70 82 2A 0C 42 |
| 1280x720 | 74.25 MHz | 110, 40, 220 | 5, 5, 20 | positive | 01 70 63 1A 41 64 |
| 1280x1024 | 108 MHz | 48, 112, 248 | 1, 3, 38 | positive | 01 70 5A 30 05 42 |

PHY `1AB`-`1AD`: 01 50 0D for 640x480, 01 14 01 for the others. [V] To change the signal, stop the controller first
(`1CCC` = 0, `2518` = 1, wait one picture): while it runs it ignores new sizes. The sound needs a new CTS (= clock in kHz).

- The kernel converts through a table of 256 32-bit colours and doubles each pixel to 640x400. That is 256000 writes per frame, to uncached
  memory; write 64 bits (two pixels) at a time, so 128000. [A] Fast enough for the 35 frames per second of Doom; measure it.
- [V] Vertical blank: `DC8200+0x10` bit 0, enabled with `+0x14` bit 0, irq 95. Polling `+0x10` is enough.
- Doom fits: doomgeneric draws in its own buffer and calls one function per frame.
- A program that wants text at `B800:0000` can get the address of `cells` the same way, plus a "show" call.
- Later, if it is too slow:
  - Double buffering: draw in a second array and change `DC8200+0x1400`, then commit with `1CC0`.
  - The hardware can scale up to 3x ([V] `P74/0045`), but filters, so pixels get blurred.
  - A hardware palette seems to exist (format 9, table at `1818`/`1820`, `LVF/drivers/gpu/drm/verisilicon/vs_dc_hw.h`). [A] Nobody
    here has tested it.

## 7. Sound

### What the Lite has

- [V] `SCH`: no audio jack and no codec. The only output is HDMI.
- [V] The pins that carry PWM-DAC sound on the normal VisionFive 2 (GPIO33 and GPIO34) are `WL_REG_ON` and `WL_WAKE_HOST` of the WiFi module
  here (page 8). **Never program them for sound.** StarFive's own device tree for the Lite disables the PWM-DAC too
  (`LVF/arch/riscv/boot/dts/starfive/jh7110s-starfive-visionfive-2-lite.dts`).
- [V] The 12.288 MHz clock chip for sound is drawn as fitted (U2, page 8) and goes to GPIO4.
- An I2S DAC on the 40-pin header is possible, but is extra hardware.
- Our Linux work already played 48 kHz and 32 kHz over HDMI, but on a normal VisionFive 2, not on a Lite.

### Clocks and pin

[V] `L74/sound/soc/dwc/dwc-i2s.c:740-800, 915` and `pinctrl-starfive-jh7110.c`:

1. GPIO4 as input for the external clock, with 32-bit read-modify-write in `0x13040000`: `+0x04` bits 0-7 = 1 (output off), `+0x9C` bits
   16-23 = 6 (GPIO number + 2, for signal 30), `+0x130` set bit 0 (input on).
2. `SYSCRG+0x284` bit 31 (I2S APB clock); `+0x48` input 0 (inner clock); `+0x288` bit 31.
3. Release resets 101 and 102: clear `SYSCRG+0x304` bits 5 and 6, wait for `+0x314`.
4. `SYSCRG+0x48` input 1 (external 12.288 MHz).
5. Bit clock = 64 * rate: `SYSCRG+0x288` = `0x80000004` for 48 kHz, `0x80000006` for 32 kHz.
6. `SYSCRG+0x290`, the left/right clock, must divide by 64. Linux never sets it. [A] The reset value is right; print it and set it if not.

44.1 kHz cannot be made from this clock. Resample in software: 11025 and 22050 Hz sounds (Doom uses 11025) are stretched to 48 kHz.

### I2S transmitter

Offsets from `0x120B0000`, [V] `L74/sound/soc/dwc/local.h`, `dwc-i2s.c`. In this order:
`2C`=0, `34`=2 (16 bit), `4C`=7 (half of the FIFO, minus 1), `2C`=1, `10`=0, `18`=1, `00`=1, `08`=1, `0C`=1.

For a first test no DMA is needed: when `38` bit 4 is set, write left to `20` and right to `24`.

[C] The FIFO holds about 16 samples = 0.33 ms, so neither the 18.2 Hz tick nor an INT handler can keep it filled. No interrupt is listed for
this block. Hence DMA.

### HDMI side

[V] `inno-hdmi.c:672-733`, HDMI registers as in step 3:

| Registers | Value |
|---|---|
| `35` | 81 (I2S; CTS from our registers) |
| `37` | 02 = 48 kHz, 03 = 32 kHz |
| `38`, `39` | 04, 00 |
| `3F` `40` `41` (N = 6144 for 48 kHz) | 00 18 00 |
| `45` `46` `47` (CTS) | 25.2 MHz: 00 62 70. 74.25 MHz: 01 22 0A |
| `52` | 02: HDMI mode instead of DVI |
| `9F` = 06, then `A0`... | AVI infoframe (13 bytes + 3 header, + checksum) |
| `9F` = 08, then `A0`... | audio infoframe: 84 01 0A 70 01 00 00 ... |
| `05` | clear bit 1 (sound on) |

CTS = pixel clock * N / (128 * rate). It must match the **real** pixel clock: 25000 (`00 61 A8`) if the PLL runs without the fraction.

### DMA ring

[V] `L74/drivers/dma/dw-axi-dmac/`. Clocks `STGCRG+0x6C`, `+0x70` bit 31; resets: clear `STGCRG+0x74` bits 5 and 6, wait for `+0x78`.
Then `DMA+0x10` = 3 (on, interrupts on). Channel 0 starts at `DMA+0x100`.

Descriptor, 64 bytes, aligned to 64 (`dw-axi-dmac.h:77-92`):

| Offset | Value |
|---|---|
| 00 | source address |
| 08 | `0x120B01C8` (I2S transmit DMA register) |
| 10 | number of stereo frames - 1 |
| 18 | address of the next descriptor; the last one points to the first |
| 20 | `0x00044A40` [C]: 32-bit reads, 16-bit writes, fixed destination, bursts of 4 |
| 24 | `0x800F87C0` [C]: valid, bursts of 16 |

Channel: `+20` = `0x0001780F` (linked lists, request line 47), `+24` = 1 (memory to device), `+28` = first descriptor, `+80` and `+90` = interrupts,
then `DMA+0x18` = `0x101` to start [C]. Interrupt 73 goes through the PLIC that `kernel/console.c` already uses.

Two points to design around:

- The DMA clears the "valid" bit of a used descriptor, and Linux sets it again in the interrupt and restarts the channel
  (`axi_chan_block_xfer_complete`). [A] A ring without the "last" bit keeps running as long as we set "valid" again in time.
- The kernel keeps interrupts off during an INT (`kernel/entry.S`), and printing on the serial port is slow: a full screen takes about 0.17 s
  at 115200 baud [C]. So use a long ring, for example 16 blocks of 20 ms, and refresh all used descriptors at once from the timer tick or irq 73.

[V] Unlike the display, the DMA controller is not marked `dma-noncoherent`, so normal cached memory should do. [A] Also without paging; test.

### Found on the board (2026-12-29)

- The DMA gets no requests until the I2S interrupt mask allows them: clear bits 4 and 5 of I2S `+3C`.
- After reset all four I2S channels are on. Each takes a turn with the DMA data, so the sound is 4 times too fast. Clear `+2C`,
  `+6C`, `+AC` and `+EC` first, then switch on channel 0.
- The external clock is 12.288 MHz and divider 4 is right for 48 kHz, as described above.
- Cached memory works for the ring, and a ring without the "last" bit keeps running.

## 8. Sound interface for programs

Not a Sound Blaster: programs are recompiled, so ports and DMA channels of a PC make no sense. Proposed: one free INT number (for example
66h, which DOS sound drivers often used):

| AH | Meaning |
|---|---|
| 00h | present? Returns version |
| 01h | open: rate (for example 11025), 8 or 16 bit, 1 or 2 channels |
| 02h | write samples; returns how many fitted, never waits |
| 03h | samples still to be played |
| 04h | stop and forget everything |
| 05h | tone: frequency in Hz, length in ms; returns at once |

- The kernel converts to 48 kHz, 16 bit, stereo and copies into the ring. Mixing is for the program (Doom does it itself).
- **PC speaker:** yes. Character 07h and call 05h make a square wave in the same ring. `sound()`, `nosound()` in `lib/conio.c` can use
  05h. Real port 42h/61h programming is not supported.
- Keep the ring always running, filled with silence. Many screens and capture devices drop the first part of a sound when the stream starts.
- A `SOUND` device can be added later on top of 02h.

## 9. Experiments on the board, in this order

Stop at the first one that fails. Steps 1 to 5 can probably be typed at the U-Boot prompt with `mw.l` and `md.l`, before any code is written.

| # | Do | Expect |
|---|---|---|
| 1 | Step 1 of section 3, then read `0x29400020`, `0x29400024` | `8200`, `5720`. A hang means a missing clock or reset |
| 2 | Steps 2 and 3 up to the pre-PLL; read `0x295906A4` (`1A9`) | bit 0 = 1. If not: supplies, then `1A2` = 70 |
| 3 | Post-PLL; read `0x295906BC` (`1AF`) | bit 0 = 1 |
| 4 | Step 5 with `C9` = 00 (`0x29590324`) | test pattern on the capture device, reported as 640x480 at 60 Hz |
| 5 | `C9` = 10, step 4, framebuffer filled with one colour (`mw.l` to the uncached alias, address + `0x400000000`; our U-Boot has no `dcache` command) | the screen has that colour |
| 6 | Same in the kernel, colour bars through the alias `+0x4_0000_0000` | clean bars. Noise or stripes: cache lines. Access fault: PMP |
| 7 | All 256 characters in 16 colours | correct CP437 table, readable in a capture |
| 8 | `dir` and the editor, with the serial terminal next to it | the same text on both |
| 9 | 320x200 pattern with a palette that changes each frame; measure the time per frame | smooth; under 10 ms per frame |
| 10 | HDMI mode (`52` = 02) with the AVI infoframe, still no sound | picture stays |
| 11 | Sound clocks and I2S; read `SYSCRG+0x290`; count frames in 1 s by polling | divider 64; about 48000 |
| 12 | 1 kHz tone, polled, for 2 s | tone in the recording. The capture card's "Digital In" switch must be on |
| 13 | DMA ring with the tone, while typing a long file on the serial port | no gaps |
| 14 | `echo ^G`, then an 11025 Hz sample | beep and sample at the right pitch |

If 4 fails but 2 and 3 pass: try 1280x720 before looking for errors, because the capture device may refuse 640x480.

## 10. Risks

1. **Bus hangs** through a wrong order of power, clock and reset. Costs a power cycle each time.
2. **HDMI supplies** might be off after U-Boot on the Lite. Then a small I2C driver for the power chip is needed (about 80 lines).
3. **Uncached alias** might be blocked. Then use the flush, which is slower and easier to forget.
4. The capture device or screen may not like 640x480. Then use 1280x720 with the 640x400 picture
   centred. Doubling does not fit (800 lines).
5. **DMA ring** behaviour without the "last" bit is not proven by Linux, which restarts the channel for every block.
6. **Licence.** Part of the sources is GPL-2.0-only: `inno-hdmi.c` and `verisilicon/*`; others say "GPL-2.0" (`phy-jh7110-inno-hdmi.c`, `sf_vop.c`).
   Use the register facts and write our own code; copying it would make this kernel GPL-2.0-only. `phy-inno-hdmi.c`, `jh71xx-pmu.c` and
   StarFive's `sf_hdmi.c` are "or later".
7. Everything comes from code for the VisionFive 2 with the JH7110. The Lite has the JH7110S. [V] StarFive's device tree for the Lite uses the same
   HDMI sound path; [A] the display registers are the same.
