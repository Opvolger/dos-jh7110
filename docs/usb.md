# USB keyboard and mouse on the VisionFive 2 Lite: design

Status: design from before the driver was written. The driver (`kernel/jh7110/usb.c`, `kernel/hid.c`) works on the
board (2026-12-29): it finds the keyboard and the mouse behind both hubs, at the first try.

Labels used below:

- **[V]** verified: read in the source or log that is named.
- **[C]** calculated here from verified values.
- **[S]** from the public xHCI, USB 2.0 or HID specification or the usual PC mouse and keyboard interface, from memory: compare
  with the text while coding.
- **[A]** assumed: must be tested on the board (section 9).

Sources (short names):

| Name | What |
|---|---|
| `UB` | U-Boot tag `v2026.10`, <https://github.com/u-boot/u-boot>. The board runs a LibreELEC build of it; [A] without changes in the USB code |
| `L74` | `~/code/linux-drm-jh7110/linux-7.4` |
| `LVF` | `~/code/linux-drm-jh7110/linux-vf2-6.12`: StarFive's vendor kernel |
| `SCH` | [Lite schematic V1.10](https://doc-en.rvspace.org/VisionFive2Lite/PDF/VF2_LITE_V1.10_TF_20250818_SCH.pdf) |
| `LP` | coreboot libpayload, <https://github.com/coreboot/coreboot>, `payloads/libpayload/drivers/usb/`, branch `main` on 2026-12-29 |

Kernel files are named by function, not by line, because they are still changing.

## 1. Recommendation

- **Controller:** the Lite has **no VL805**. All USB-A ports hang on the JH7110's own Cadence controller ("cdns3") at `0x10100000`, with
  a standard xHCI 1.0 register block at `0x10110000`. PCIe 0 is not used at all, so `pci enum` does nothing for USB.
- **U-Boot switches it off at `booti`.** The kernel must start it itself: about 15 register writes (section 3). That is good news in one way: we do
  not depend on `usb start`.
- **Driver:** a new `kernel/jh7110/usb.c` (controller, xHCI, hubs) and `kernel/hid.c` (keyboard, mouse). Own code, small, one controller, USB 2.0 only,
  only control and interrupt-IN transfers. Polled first, interrupt 100 second.
- **Hubs are not optional:** one is soldered on the board, and the test setup has a second one behind it. Both test devices are low speed, so
  the transaction translator fields must be right from the first day.
- **DOS side:** `INT 16h` as before, a small new event call for games, and `INT 33h` for the mouse. Keys from the serial port stay possible.

| Part | Estimated lines |
|---|---|
| Pins, clocks, resets, PHY, Cadence wrapper | 70-90 |
| xHCI: rings, contexts, commands, events, control transfer, errors | 300-380 |
| Enumeration, descriptors, hubs, hot plug | 200-260 |
| Keyboard: report to keys, tables, repeat, LEDs, events | 170-220 |
| Mouse and `INT 33h` | 130-180 |
| Changes in `bios.c`, `trap.c`, `console.c` | 40-60 |
| **Total** | **about 900-1200** |

The estimates are guesses. For comparison: the xHCI files of `LP` have 2187 lines, its USB core, hub and HID files 1884 [V: counted].

## 2. Which controller, which ports

| Port | Goes to | Source |
|---|---|---|
| USB-A, 2x USB 2.0 (J9) | hub ports 1 and 2 | [V] `SCH` page 17 |
| USB-A, USB 3.0 stack (J10), upper | hub port 3 (USB 2.0 only) | [V] `SCH` page 17 |
| USB-A, USB 3.0 stack (J10), lower | hub port 4 for USB 2.0, plus SuperSpeed wires straight to the SoC | [V] `SCH` page 17 |
| USB-C (J13) | 5 V power input. Its data wires reach the SoC only through a switch, for device mode | [V] `SCH` page 22 |

```text
JH7110 cdns3 ── USB 2.0 ── switch U27 (GPIO62: 0 = hub, 1 = USB-C) ── hub U39 (FE1.1) ── 4 x USB-A
            └─ SuperSpeed over the PCIe 0 lane ───────────────────────────────────────── lower blue port only
```

- [V] `SCH` page 3: "Only PCIE0 support USB3.0". The PCIe 0 lane is used up by the blue port, so no PCIe USB chip can be there.
- [V] `L74/arch/riscv/boot/dts/starfive/jh7110-starfive-visionfive-2-lite.dtsi`: `usb0` is `okay` with `dr_mode = "host"`; only `pcie1` (NVMe) is enabled.
  StarFive's own file disables `pcie0` explicitly (`LVF/.../jh7110s-starfive-visionfive-2-lite.dts`).
- [V] `logs/uboot-info.log`, `pci`: only a bridge and the NVMe disk. `logs/first-boot.log`: `USB XHCI 1.00`, `Bus usb@0`.
- **Trap:** the logs in `~/code/linux-drm-jh7110/logs` do show a VL805 (`1106:3483`), but they are from a normal VisionFive 2 v1.3B
  ([V] "Machine model" in `boot-7.4-1.log`). They say nothing about the controller of the Lite. The same external hub, keyboard and
  mouse seem to have been connected there, so their USB IDs are useful.
- The USB-C port cannot host a keyboard: it has the resistors of a power *consumer* on CC1 and CC2 and cannot switch on 5 V ([V] page 22).

Addresses and interrupts, [V] `L74/.../jh7110.dtsi:580-657, 953-987`:

| Block | Address |
|---|---|
| Cadence wrapper ("otg") | `0x10100000` |
| **xHCI** | `0x10110000` |
| Device mode registers (not used) | `0x10120000` |
| USB 2.0 PHY | `0x10200000` |
| PCIe 0 / USB 3 PHY | `0x10210000` |
| STGCRG (clocks, resets) | `0x10230000` |
| STG syscon | `0x10240000` |
| SYSCRG, SYS syscon, pin control | `0x13020000`, `0x13030000`, `0x13040000` |
| **PLIC interrupt, host** | **100** (108 = device mode, 110 = otg) |

### What is connected now

[V] `logs/uboot-info.log` (Lite) for the tree, `boot-7.4-1.log` (other board) for the IDs of the last three:

| Device | Speed | ID |
|---|---|---|
| "USB 2.0 Hub" = the hub on the board | 480 Mb/s | [A] `1a40:....` |
| "USB 2.0 Hub [MTT]" = external hub | 480 Mb/s | `1a40:0201` |
| "USB OPTICAL MOUSE" | **1.5 Mb/s** | `0000:3825`, was on port 4 of the external hub |
| "CHICONY HP Basic USB Keyboard" | **1.5 Mb/s** | `03f0:0024`, was on port 5 |

## 3. What U-Boot leaves behind, and what we must do

### At the U-Boot prompt

[V] `UB/configs/starfive_visionfive2_defconfig:43`: the `preboot` variable already runs `usb start`. So at the prompt the controller runs and the devices
are found, without typing anything. This is ideal for experiments with `md.l`.

### At `booti`: everything off

[V] The chain, all in `UB`:

1. `arch/riscv/lib/bootm.c`, `boot_jump_linux` calls `bootm_final`; `boot/bootm.c:1266` calls `dm_remove_devices_active()`.
2. The StarFive wrapper driver has the flag `DM_FLAG_OS_PREPARE` (`drivers/usb/cdns3/cdns3-starfive.c:181`), so it is removed, and its children
   (xHCI, hubs, devices) before it (`drivers/core/device-remove.c`, `device_remove`).
3. xHCI is halted and reset, the wrapper powers the host part down (`drd.c:136`), the PHY's 125 MHz clock goes off, then **all four USB resets are asserted and the USB
   clocks are disabled** (`cdns_clk_rst_deinit`, `cdns3-starfive.c:70-74`).

This also means that U-Boot's controller cannot write into our memory after the start.

| Still good after `booti` | Lost |
|---|---|
| Pin settings: 5 V on (GPIO26 high), switch on "hub" (GPIO62 low). No code undoes them [V] | USB clocks (bit 31 cleared; the dividers stay) |
| STG and SYS syscon bits, divider of the 125 MHz clock [V: nothing writes them back] | Reset of all USB blocks |
| 5 V on the ports, so devices stay powered | xHCI state, device addresses |
| | [A] contents of the PHY registers, because of the reset |

**A read of a USB register now can hang the bus.** `STGCRG` itself is always safe: `kernel/jh7110/nvme.c` reads it too. Print a line on the serial port before each
step while developing. Only a power cycle or the watchdog helps after a hang.

### The start sequence

Bits not named stay as they are (read-modify-write, 32 bits). Sources: `UB` and `L74` `cdns3-starfive.c`, `phy-jh7110-usb*.c`, `drd.c`; clock and reset numbers from
`include/dt-bindings/*/starfive,jh7110-crg.h` (register = 4 * clock number). The values are [C] from [V] bit numbers.

| # | What | Write |
|---|---|---|
| 1 | GPIO62 = 0 (hub), GPIO26 = 1 (5 V on) | `0x1304007C` bits 16-22 = 0, `0x1304003C` bits 16-21 = 0; `0x13040058` bits 16-22 = 1, `0x13040018` bits 16-21 = 0 |
| 2 | Host mode, PLL on, reference clock | `0x10240004` bits 16-23 = `0xDA` |
| 3 | USB clocks LPM, STB, APB, AXI, UTMI | bit 31 of `0x10230010`, `14`, `04`, `0C`, `08` |
| 4 | PHY clock 125 MHz | bit 31 of `0x10230018` |
| 5 | Release resets 7 to 10 | clear `0x780` in `0x10230074`, wait for `(0x10230078 & 0x780) == 0x780` |
| 6 | USB 2.0 PHY: normal receiver power, keep-alive for low speed | `0x10200000` bit 1 = 1, `0x10200004` bit 4 = 1 |
| 7 | USB 2.0 without the USB 3 PHY | `0x13030018` bit 17 = 1 (see below) |
| 8 | Wrapper version | read `0x10100000`: not 0 = "v1", offsets below. 0 = "v0": command at `+00`, status at `+04` |
| 9 | Wrapper on | `0x10100040` = 1. Status `0x10100014`: bit 11 must be 0, bits 12-14 = 2 (host) |
| 10 | Ask for host mode | `0x10100010` = `0x0A`, wait for `0x10100014` bit 26 (up to 100 ms) |
| 11 | xHCI at `0x10110000` | section 4 |

Notes:

- Step 1 only repeats what U-Boot did. It makes the kernel independent of it.
- Step 2 comes before the clocks, as in Linux. U-Boot does it after the resets; both work.
- Do not touch `0x1302017C` (divider of the 125 MHz clock, from PLL0). U-Boot has set it with `clk_set_rate`, and it survives.
- Step 6 matters here: [V] U-Boot and Linux both comment bit 4 as "enable the LS speed keep-alive signal", and both of our devices are low speed. The receiver bit is
  written by Linux only.
- Every wait needs a time-out with a message, after which DOS goes on without USB.

**Step 7, the USB 3 PHY.** U-Boot on the Lite does use it, for SuperSpeed on one port. We do not need it, and [V] the driver comment calls bit 17 = 1 "usb 2.0 only
mode". [V] The device trees of the Milk-V Mars run this controller as host without the USB 3 PHY, so it should work ([A] on the Lite). It also avoids the PHY at `0x10210000`,
for which StarFive's Lite file adds a PCIe 0 clock and reset (`LVF/.../jh7110s-starfive-visionfive-2-lite.dts:161, 167`) and mainline does not.

If xHCI does not come out of reset this way, do what U-Boot does instead ([V] `UB/drivers/phy/starfive/phy-jh7110-pcie.c:45-90`), where step 7 is:
`0x10210028` = `0x91`, `0x10210080` = `0x0C`, `0x10240148` bits 20-21 = 1, `0x102401F4` bits 2-3 = 0 and bit 4 = 1, `0x1021007C` bit 4 = 1, `0x13030018` bit 17 = 0. Possibly first
clock `0x10230024` bit 31 and reset 16 (`0x10230074` bit 16) [A].

## 4. The xHCI driver

### DMA and caches: normal memory

- [V] Neither `usb0` nor its parent `soc` has `dma-noncoherent` in `jh7110.dtsi`; only the GPU (line 1228) and the display (line 1295) have it.
- [V] U-Boot's `flush_dcache_range` and `invalidate_dcache_range` do nothing on this CPU: they need the Zicbom extension (`UB/arch/riscv/lib/cache.c`), which
  the U74 lacks. U-Boot keeps its rings in normal cached memory and still finds all five devices. That is a practical proof that the controller sees the caches.
- So: normal memory, `volatile` or a compiler barrier, and `fence rw, rw` before the cycle bit, `fence iorw, iorw` before a doorbell. The same as `kernel/jh7110/nvme.c`. No uncached alias, no flush.
- Use static arrays in the kernel. They are below 4 GB, so it does not matter whether the controller supports 64-bit addresses (HCCPARAMS1 bit 0).

### Memory

| Structure | Size | Alignment |
|---|---|---|
| Device context pointers (DCBAA) | 17 * 8 bytes (limit to 16 slots) | 64 |
| Scratchpad list and pages | number from HCSPARAMS2, bits 21-25 and 27-31; page size from PAGESIZE | page |
| Command ring, event ring | 64 entries of 16 bytes each | 1024 |
| Event ring table | 1 entry of 16 bytes | 64 |
| One input context, shared | 33 * 32 or 64 bytes | 4096 |
| Per device: output context | 32 * 32 or 64 bytes | 2048 |
| Per device: ring of endpoint 0, up to 4 interrupt rings | 64 * 16 bytes each | 1024 |

About 120 KB for 16 devices with 64-byte contexts [C]. Context size: HCCPARAMS1 bit 2. [A] The number of scratchpad pages is small; reserve 32 and refuse to start with a message when more are
asked. A ring aligned to its size never crosses a 64 KB border, which xHCI forbids.

### Start

All [S], and the same order as [V] `UB/drivers/usb/host/xhci.c:184-221, 1226` and `xhci-mem.c:525`. `op` = base + CAPLENGTH (low byte of `+0`).

1. Stop: `op+00` bit 0 = 0, wait for `op+04` bit 0 (halted). Reset: `op+00` bit 1 = 1, wait until it is 0 and `op+04` bit 11 (not ready) is 0.
2. `op+38` = 16 slots. DCBAA to `op+30`; entry 0 = scratchpad list. Command ring + 1 (cycle) to `op+18`.
3. Interrupter 0 at base + RTSOFF + 0x20: table size 1 to `+08`, dequeue pointer to `+18`, then the table address to `+10`.
4. Run: `op+00` bit 0 = 1, wait for `op+04` bit 0 = 0.
5. 64-bit registers: two 32-bit writes, low half first, as U-Boot does.

The last entry of each ring we write is a Link entry with the "toggle cycle" bit. The event ring has none.

### One event loop, everything asynchronous

`usb_poll()` takes all new events: it never waits. Each transfer or command has a small record (busy, result code, length). A waiting version for enumeration is a
loop around `usb_poll()` with a time-out.

- **Interrupt endpoints:** put **8 to 16 reads** on each ring at the start, each with its own 8-byte buffer (or the packet size), and give each buffer back after use. The kernel
  keeps interrupts off during an `INT`, and disk or serial work can take long. With 16 buffers no key change is lost in that time; a mouse at 125 reports per second fills them
  in 128 ms [C], after which the mouse itself adds up the movement.
- **Errors:** result 6 (stall), 4 (transaction error) or 3 (babble) halts the endpoint. Reset Endpoint (14), Set TR Dequeue (16), and for an interrupt
  endpoint also CLEAR_FEATURE(HALT) to the device. After three errors in a row: leave the device alone until it is unplugged.
- "Short packet" (13) is normal, not an error.

### Polling or interrupt?

Start with polling, then add the interrupt. Both use the same `usb_poll()`.

| Called from | Delay |
|---|---|
| each `INT 16h` and `INT 33h` call, and `peek_key()` | none: a game asks many times per second |
| the 18.2 Hz tick | at most 55 ms; enough for Ctrl-C and for the buffers |
| interrupt 100 | needed so that a key wakes `wfi` in `wait_key()` at once; without it typing at the prompt has up to 55 ms of delay |

There is no locking problem: [V] the kernel runs with interrupts off, except in U-mode and at the one `wfi` in `wait_key()` (`entry.S`, `bios.c`). So the handler never interrupts
`usb_poll()` itself. Keep it that way, and never print from the handler.

For the interrupt:

- `console.c`: `uart_interrupt()` claims from the PLIC itself and treats every number as the UART. Move claim and complete to `trap.c` and choose on the number: 32 = UART, 100 = USB.
  The "useless interrupt" protection must stay with the UART.
- PLIC [C]: priority at `0x0C000190`; enable bit 4 of word 3, that is `0x0C002000 + 0x80 * context + 0x0C`; context = 2 * hart.
- xHCI: interrupter `+00` = 3 (enable, clear pending), `+04` = 4000 (at most one per ms), `op+00` bit 2. In the handler: clear `op+04` bit 3 (write 1), write 3 to
  interrupter `+00`, read events, write the dequeue pointer with bit 3 set.

### Starting a device

1. Root port: `op + 0x400 + 0x10 * (port - 1)`. If bit 0 (connected) is set: write bit 4 (reset), wait for bit 21, clear it.
   **Careful:** writing back a 1 in bit 1 switches the port *off*, and bits 17-23 are cleared by a 1. Mask them, as `xhci_port_state_to_neutral` does.
2. Enable Slot (9). Fill the input context: slot context and endpoint 0. Address Device (11). This command sends SET_ADDRESS itself.
3. Read 8 bytes of the device descriptor. For full speed, byte 7 may ask for another packet size than the 64 we assumed: Evaluate Context (13). Low speed is always 8.
4. Read the configuration descriptor, look for a hub or for HID interfaces. Configure Endpoint (12), then SET_CONFIGURATION.

Slot context fields, [V] `UB/drivers/usb/host/xhci-mem.c:743-880`:

| Field | Value |
|---|---|
| Route string (word 0, bits 0-19) | 4 bits per hub level: port on the first hub in bits 0-3, port on the second in bits 4-7 |
| Speed (word 0, bits 20-23) | 1 full, 2 low, 3 high |
| Multi-TT, hub (word 0, bits 25, 26) | see hubs |
| Root port (word 1, bits 16-23) | also for devices behind hubs: the same root port |
| **TT hub slot, TT port (word 2, bits 0-7, 8-15)** | for low and full speed: slot and port of the **nearest high speed hub** above it |

Example [C] for the present keyboard, if the external hub is in port *n* of the board and the keyboard still in its port 5 [A]: route = `0x50 + n`, TT port = 5, TT slot = slot of the *external* hub, not of the hub on the board.

Interval of an interrupt endpoint, [V] `xhci.c:278`: low and full speed: highest power of two in `bInterval * 8`, between 3 and 10. So 10 ms becomes 6 = 8 ms. High speed: `bInterval - 1`.

### Hubs

- [V] The hub on the board is an FE1.1 with 4 ports (`SCH` page 17). Power of all ports is switched together by GPIO26, not by the hub.
- **Use single-TT mode everywhere.** A multi-TT hub such as the external one starts in single-TT mode (interface setting 0) [S]. Leave it there and keep the
  multi-TT bit 0. One translator is plenty for a few keyboards and mice, and it saves a special case. U-Boot does switch to multi-TT.
- Order for a hub: configuration, hub descriptor (type `0x29`: number of ports, power delay in units of 2 ms, think time), **slot context with hub bit, number of ports and think time
  through Configure Endpoint**, and only then devices behind it ([V] `xhci_update_hub_device`, `xhci.c:1351`).
- Per port: SET_FEATURE power (8), wait at least 100 ms, GET_STATUS, if connected wait 100 ms, SET_FEATURE reset (4), wait for the "enabled" bit, read the speed: status bit 9 =
  low, bit 10 = high, neither = full. Clear the change bits, wait 10 ms.
- Only one device at a time may be between reset and address, because they all answer to address 0.
- Up to 5 hubs in a row; do it with a queue of ports to visit, not with recursion.
- Extra start-up time: about 0.3 s per level [C], so under a second for the present setup. Power on both hubs' ports at once where possible.

### Hot plug

A root port event, or a report on the hub's own interrupt endpoint (one bit per port), only sets a flag. The slow work is done by `usb_idle()`, a state machine that does one short
step per call and never waits. Call it from `wait_key()`, `INT 16h`, `INT 28h` and `INT 33h`. **Not** in the interrupt handler.

Unplugging: release all keys that were down (else a game keeps walking), stop and disable the slots of the device and of everything behind it (10 = Disable Slot). First version:
do the scan at start-up only, plus "a device went away". Plugging in comes second.

## 5. HID: keyboard and mouse

Keyboards use the boot protocol. A mouse tells in its report descriptor what is in its reports (`hid_mouse_layout`); the boot protocol is only used if that fails.

- Look at **all** interfaces of a device for class 3, subclass 1, protocol 1 (keyboard) or 2 (mouse), and take the interrupt-IN endpoint. This is what makes composite
  devices and wireless receivers with a USB dongle work: they show a keyboard interface and a mouse interface. U-Boot takes the first keyboard only.
- SET_PROTOCOL 0 (boot), then SET_IDLE 0 (report only changes). Many devices refuse SET_IDLE with a stall: ignore that and go on.
- All keyboards share one key state, and all mice one position, as on a PC.
- Not supported: Bluetooth, touchpads and gaming mice without a boot interface, media keys. [A] The present mouse (`0000:3825`) has a boot interface: check with `usb info`.

**Keyboard report** [S]: 8 bytes: modifiers, 0, six key numbers. Compare with the previous report: new number = press, missing number = release. When a key number is
1 (too many keys), ignore the whole report. Take the modifiers from byte 0 as eight separate keys.

HID key number to PC scan code (set 1), checked against [V] `L74/drivers/hid/usbhid/usbkbd.c` for the keys without E0:

| HID | Scan codes |
|---|---|
| 04-1D (A-Z) | 1E 30 2E 20 12 21 22 23 17 24 25 26 32 31 18 19 10 13 1F 14 16 2F 11 2D 15 2C |
| 1E-27 (1-9, 0) | 02 ... 0B |
| 28-39 | 1C 01 0E 0F 39 0C 0D 1A 1B 2B 2B 27 28 29 33 34 35 3A |
| 3A-45 (F1-F12) | 3B ... 44, 57 58 |
| 46-48 | E0 37, 46, Pause (special: E1 1D 45) |
| 49-52, all with E0 | 52 47 49 53 4F 51 4D 4B 50 48 |
| 53-63 (keypad) | 45, E0 35, 37 4A 4E, E0 1C, 4F 50 51 4B 4C 4D 47 48 49 52 53 |
| 64, 65 | 56, E0 5D |
| Modifier bits 0-7 | 1D 2A 38 E0 5B, E0 1D 36 E0 38 E0 5C |

**Repeat.** USB keyboards do not repeat; the kernel must. The last key pressed starts to repeat after 9 ticks (0.49 s) and then each tick (18 per second) [C]. Only add a repeat when the key buffer
is empty, so that the text does not go on after the key is released. Repeats go to `INT 16h` only, not to the event queue.

**LEDs.** SET_REPORT: request type `21`, request `09`, value `0200`, index = interface, 1 byte: bit 0 Num, 1 Caps, 2 Scroll. Send it without waiting, on all keyboards.

**Ctrl-Alt-Del:** call `restart()`. Not from inside `usb_poll()` while a disk command runs: set a flag and test it on return to U-mode.

**Mouse report** [S]: 3 bytes or more: buttons (bit 0 left, 1 right, 2 middle), X and Y as signed bytes. The wheel is not part of the boot protocol: many mice leave it out then, so the driver reads the report descriptor and does not switch to the boot protocol.

Layout: US, as the present table `scan_code()` in `bios.c`. For US-International, dead keys can come later with the FreeDOS `KEYB` idea; games do not care.

## 6. INT 16h and key events for games

### Into the existing code

`bios.c` has one place where keys enter: `peek_key()`. It returns "character + scan code * 256". Put a ring of 16 such words in front of it:

1. `usb_poll()`; if the ring has a word, that is the next key.
2. Otherwise a byte from the serial port, as now.

`con_peek`, `con_getc`, FreeCOM, Ctrl-C (`2E03`) and all `INT 21h` input then work without a change. Same word values as now for arrows (`4800`...) and function keys. Extra words [S]: Shift-F1 =
`5400`..., Ctrl-F1 = `5E00`..., Alt-F1 = `6800`..., Alt + letter = scan code with character 0, Alt-1 = `7800`....

| INT 16h, AH | Change |
|---|---|
| 02h, 12h | real shift state instead of 0: bit 0 right Shift, 1 left Shift, 2 Ctrl, 3 Alt, 4 Scroll, 5 Num, 6 Caps, 7 Insert |
| 03h | typematic: AX=0305h, BH = delay, BL = speed |
| 05h | put CX in the buffer; AL = 1 if full. Useful for tests |

### New: press and release events

Same style as the graphics calls in `docs/video-and-sound.md` (AH = F0h and up). Not a hook on `INT 09h` and port 60h: there are no real ports, and programs are recompiled anyway.

| INT 16h, AH | Meaning |
|---|---|
| F0h | AL = 1: event mode on. AL = 0: off. Empties both queues. Returns AX = 1. The present kernel ignores the call and leaves AX = F0xxh, so a program can see that it is not supported |
| F1h | next event in AX; `a6` bit 6 (zero) = 1 if there is none. Never waits |
| F2h | is a key down? BL = scan code, BH = 1 for an E0 key; returns AL = 1 or 0 |

An event is one word: bits 0-6 scan code, bit 7 = released, bit 8 = E0 key. So left Ctrl down = `001D`, right Ctrl up = `019D`, arrow up pressed = `0148`.

- In event mode keys do **not** go to the `INT 16h` buffer, so it cannot fill up while a game runs. Ctrl-C does nothing then: a game uses Ctrl to fire.
- **Always off when a program ends.** The right place is `return_user()` in `freedos/kernel/kernel/riscv/exec.c`: every end goes through it, also a crash. Otherwise the shell gets no keys.
- 64 events in the queue. When it is full, throw away everything and send a release for each key that was down.
- **Serial port in event mode:** make a press from each byte, and a release 100 ms later. Then games can be tried and tested without a person at the keyboard. Note: the test scripts cannot
  type on the USB keyboard.
- Doom: `DG_GetKey(int *pressed, unsigned char *key)` becomes one call of F1h plus a table from scan code to Doom key.

## 7. INT 33h, mouse

Convention of `kernel/trap.c`: `a7` = 33h; `a0`..`a5` = AX BX CX DX SI DI. Pointers (ES:DX) are flat addresses in `a3`. In `trap.c`, `INT 33h` now falls through to "Unsupported INT" and ends the program, so the case must
exist from the start; without a mouse, function 0 returns AX = 0.

Negative numbers: return 16 bits (`f->a2 = (uint16_t)dx`), as on a PC. Programs must cast to `short`; put that in a small `mouse.h` in `lib/`.

First version (enough for Doom, which needs 00h, 03h and 0Bh [A], and for simple programs):

| AX | Function | In | Out |
|---|---|---|---|
| 0000h | reset, is there a mouse? | | AX = FFFFh or 0, BX = 3 (buttons) |
| 0001h, 0002h | show, hide cursor (a counter, starts at -1) | | |
| 0003h | position and buttons | | BX = buttons, CX = x, DX = y |
| 0004h | set position | CX, DX | |
| 0005h, 0006h | presses, releases since last call | BX = button | AX = buttons, BX = count, CX, DX = place of the last one |
| 0007h, 0008h | limits for x, for y | CX = min, DX = max | |
| 000Ah | text cursor | BX = 0, CX = AND mask, DX = XOR mask | |
| **000Bh** | movement since last call | | CX, DX = signed steps |
| 000Fh | speed: steps per 8 pixels | CX, DX (default 8, 16) | |
| 0021h | software reset | | as 0000h |
| 0024h | version | | BX = version (0800h), CH = 4 (PS/2), CL = 0 |

Second version: 0009h (graphics cursor, `a3` = address of the 64-byte mask), 0010h (hide in an area), 0013h, 001Ah, 001Bh (speed), 0015h to 0017h (save state), and **000Ch / 0014h, the event handler**:
the kernel must call a function in the program. `break_handler()` in `trap.c` shows how to do that in U-mode. Do it only at the end of a trap that came from U-mode, never inside an `INT 21h` call. Editors in the
EDIT style use it; Doom does not.

- Coordinates [S]: 640 x 200 in text mode and in mode 13h. In text mode x and y go in steps of 8 (character = value / 8); in mode 13h the pixel is x / 2.
- Text cursor: invert the attribute of one cell. Only on HDMI, through the copy that `screen_update()` compares with (see `docs/video-and-sound.md` section 5), never in `cells`. Not on the serial terminal: every movement would
  cost characters at 115200 baud.

## 8. Code to reuse

| Code | Licence (first lines of the file) | Use |
|---|---|---|
| `UB/drivers/usb/host/xhci.c`, `xhci-mem.c`, `xhci-ring.c`, `include/usb/xhci.h` | [V] GPL-2.0+ | **reference and source for parts**: contexts, TT fields, intervals, port masks. Not as a whole: it needs the driver model, handles one transfer at a time and stops the machine (`BUG_ON`) on surprises |
| `UB/common/usb.c`, `usb_hub.c`, `usb_kbd.c` | [V] GPL-2.0+ | same; hub steps and time-outs. No mouse, no release events |
| `UB/drivers/phy/starfive/phy-jh7110-usb2.c`, `phy-jh7110-pcie.c`; `L74/drivers/phy/starfive/phy-jh7110-usb.c`, `-pcie.c` | [V] GPL-2.0+ | may be copied; it is six writes |
| `UB` and `L74` `drivers/usb/cdns3/*` (wrapper, `drd.c`, `cdns3-starfive.c`) | [V] **GPL-2.0 only** | register facts only, as in section 3 |
| `L74/drivers/usb/host/xhci*` | [V] **GPL-2.0 only** | do not copy |
| `LP` `xhci*.c`, `usb.c`, `usbhub.c`, `generic_hub.c`, `usbhid.c` | [V] BSD style (redistribution clause in each file) | **best example of a small polled driver**, with a queue of interrupt transfers; may be combined with GPL-2.0-or-later if the notice stays. Read each header before copying |
| SeaBIOS `src/hw/usb-xhci.c` | [V] LGPLv3 | 1206 lines, compact; copying makes the kernel version 3 or later. Reading only |
| CherryUSB | Apache-2.0 (README; not checked here) | not needed |

Advice: write our own, with the specification and `LP` next to it, and take small pieces from the GPL-2.0+ files of U-Boot with their copyright line. The driver has one controller, one interrupter and two kinds of transfer; the
existing drivers are mostly glue for things we do not have.

## 9. Experiments, in this order

Stop at the first one that fails. Numbers 1 to 5 are typed at the U-Boot prompt; `preboot` has already started USB there.

| # | Do | Expect |
|---|---|---|
| 1 | `usb tree`, `usb info` | five devices. Mouse and keyboard: "Human Interface", boot subclass, their endpoint, packet size and interval. Write these down, and the port numbers |
| 2 | `md.l 0x10230000 8` and `md.l 0x10230074 2` | bit 31 set in words 1 to 6; bits 7-10 are 0 in the first and 1 in the second reset word |
| 3 | `md.l 0x10240004 1`, `md.l 0x13030018 1`, `md.l 0x1302017c 1`, `md.l 0x10200000 2` | `xxDAxxxx`; bit 17 = 0 (U-Boot uses the USB 3 PHY); the divider; bit 4 of the second PHY word = 1 |
| 4 | `md.l 0x10100000 8`, `md.l 0x10110000 8` | first word not 0 ("v1"), word 5 has bit 26 set and bits 12-14 = 2. xHCI: version `0100` in the upper half of word 0; note slots, ports, scratchpads, context size |
| 5 | **Our sequence by hand:** `usb stop`; reset on (`mw.l 0x10230074`, old value + `0x780`); steps 2 to 7 of section 3; `usb start`. `mw.l` writes the whole word: read it first with `md.l` and change only the bits named | again five devices. U-Boot does not repeat steps 2 to 7 itself on a second start: the wrapper stays active and both PHY drivers remember their mode. So this tests **our** writes, and USB 2.0 only mode |
| 6 | Kernel: only print `0x10230000`..`1C` and `0x10230074`, `78` | clocks off, bits 7-10 of the resets on. This confirms section 3 |
| 7 | Kernel: steps 1 to 10, a line before each | "xHCI ready". A hang names the wrong step |
| 8 | xHCI reset, run, one No-Op command (type 23) | completion event with result 1. This also proves DMA in both directions |
| 9 | Root port reset, first descriptor | `1a40:....`, class 9 |
| 10 | All hubs and devices | `USB: keyboard 03f0:0024`, `USB: mouse 0000:3825`. Let `make test` check these lines |
| 11 | Print raw reports | `00 00 04 00 00 00 00 00` for A, and zeros after the release; mouse movement in bytes 1 and 2 |
| 12 | Type in FreeCOM, with Shift, arrows, Tab, Ctrl-C, hold a key, Caps Lock | as over serial; repeat stops at once; the LED lights |
| 13 | `USBTEST.EXE`: events and `INT 33h` on screen; three arrow keys + Ctrl together | each press has one release |
| 14 | Copy a large file to the disk while typing | no lost keys |
| 15 | Interrupt 100 on | same results; serial input still works; no storm |
| 16 | Unplug while a key is held; plug in again; a wireless receiver; another port; without the external hub | key is released; device comes back |

About number 5: `usb stop` removes the host part only ([V] `UB/drivers/usb/host/usb-uclass.c:181`), so it does **not** show what `booti` does. Number 6 does. If number 5 fails, repeat it with the USB 3 PHY variant to see which half is wrong.
Do not read `0x101xxxxx` or `0x102000xx` while the resets are on.

Do not set `stdin` in U-Boot to only `usbkbd`: the serial prompt, and with it the test scripts, would stop working until the next reset.

## 10. Risks

1. **Bus hangs** through a wrong order in section 3, or by touching USB registers when the start failed. Costs a power cycle each time. Experiment 5 finds most of it without code.
2. **Transaction translator fields.** Everything we can test with is low speed behind two hubs. A mistake there gives time-outs only, without a clear message. Plug the
   keyboard straight into the board as a second case: then the hub on the board is the translator.
3. **USB 2.0 only mode** is proven by device trees of other boards, not on the Lite. The fallback is known to work, because U-Boot uses it.
4. **Devices that break the rules:** no boot interface, a stall on SET_IDLE, a slow start after power-on. Try other mice early.
5. **Stuck keys** after a lost release, an unplug, or an event queue that is full. Handled in sections 4 and 6; test it.
6. **Hot plug** is where most of the complexity is. It is separate from the rest and can wait.
7. **Another U-Boot** (from the SD card or a later version) might leave other pins, dividers or PLL settings. Steps 1 to 7 of the start sequence cover all but the 125 MHz divider: print it at start-up.
8. **Licence:** the wrapper code is GPL-2.0-only everywhere. Use the register list above, not the files.
