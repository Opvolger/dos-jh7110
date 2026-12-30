# Milk-V Jupiter (SpacemiT K1)

Status (2026-12-30): preparation. The kernel starts, reads the RAM disk and passes the DOS tests **in QEMU**, on a very small model
with the addresses of the K1. It has not run on the board. There is only the serial port: no screen, USB, disk, sound or network.

## What the kernel uses

From Linux 7.3 (`arch/riscv/boot/dts/spacemit/k1.dtsi`) and the notes of the user about this board.

| Part | Value |
| --- | --- |
| RAM | from address 0: 2 GB, then a hole, the rest from `0x100000000`. DOS uses only the first part, below `0x70000000` |
| Clock | time CSR at 24 MHz |
| Serial | UART0 `0xd4017000`, interrupt 42, 115200 baud, registers 4 bytes apart |
| Interrupts | PLIC `0xe0000000`, 159 interrupts; S-mode of core n is context 2n+1 |
| Reset | SBI |
| U-Boot | 2022.10 of SpacemiT, prompt `=> `, its own data around `0x76ec0000` |

- **The kernel runs at `0x00200000`.** `booti` copies a kernel to 2 MB after the start of the RAM; on this board the
  RAM starts at 0. A kernel of Linux was seen there too.
- **The UART is the Intel XScale kind:** bit 6 of the interrupt register switches the whole port on. Writing 1 there, as on the other
  boards, would switch it off. Bit 4 gives an interrupt when less has arrived than the limit of the buffer; without
  it single keys would not be seen. The model in QEMU has a normal UART and cannot test this.

## First time on the board

```bash
make BOARD=k1 run      # then make BOARD=k1 test
```

At the prompt, by hand (from an SD card, `mmc 0`; the eMMC is `mmc 2`):

```text
load mmc 0:1 0x10000000 DOS/KERNEL.IMG
load mmc 0:1 0x21000000 DOS/DISK.IMG
setenv bootargs
booti 0x10000000 0x21000000:${filesize} ${fdtcontroladdr}
```

This U-Boot has `tftpboot` (`tftp` prints nothing). Whether `dhcp` and `loady` work is not known.
`setenv fdt_addr_r 0x31000000` and a device tree of Linux there is the other possibility for the last argument.

## The next drivers

In this order, because each one makes the next easier to test:

1. **USB.** A DWC3 controller at `0xc0a00000`, interrupt 125: xHCI, so most of `kernel/jh7110/usb.c` can be used. The part
   for the hubs and devices should then move to a common file. New: the start of the chip (`phy-k1-usb2.c`,
   `phy-k1-pcie.c` for the USB 3 PHY, clock and reset in the APMU, GPIO 97 for the 5 V), and the **cache**: devices do not see
   it here. The K1 has the standard instructions (`cbo.clean`, `cbo.flush`, lines of 64 bytes).
   Devices reach only the first 2 GB of the RAM, which is all that DOS uses.
2. **Screen.** Linux 7.3 has no driver for HDMI on this chip; the kernel of SpacemiT (6.1 or 6.6) has. U-Boot of SpacemiT can
   show a picture (`splashimage`, `vidconsole`), so first look whether its frame buffer is still shown after `booti`: then
   the kernel only needs its address, from the registers of the display unit. The other possibility is the DisplayLink driver of the Duo S, when
   it is put on top of xHCI.
3. **Disk.** The SD card (`0xd4280000`) and eMMC (`0xd4281000`) are SDHCI, as on the Duo S; `kernel/sg2000/sdhci.c` is the
   start. NVMe: PCIe must be started by U-Boot or by us, and in the user's tests with Linux the disk was not found.
4. **Network:** two controllers at `0xcac80000` and `0xcac81000`, not of the DesignWare kind (`k1_emac.c` of Linux).
5. **Sound:** I2S to HDMI, or a USB sound card.
