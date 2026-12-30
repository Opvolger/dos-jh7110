"""What the scripts must know of each board. BOARD=name in the environment chooses one (make sets it).
kernel, disk: where U-Boot loads them; the kernel address is also in kernel/<board>/board.mk."""
import os

BOARDS = {
    'jh7110': dict(prompt=b'StarFive # ', kernel=0x40200000, disk=0x48000000, before='pci enum',
                   scan='pci enum; nvme scan', drive='nvme 0:1', crc=True),
    # U-Boot of Milk-V. The RAM disk stays below the memory of the second core and of U-Boot itself
    'sg2000': dict(prompt=b'soph# ', kernel=0x80200000, disk=0x9c000000, big_disk=0x90000000,
                   before='setenv initrd_high 0xffffffffffffffff; setenv fdt_high 0xffffffffffffffff',
                   scan='mmc rescan', drive=None, crc=False),
    # U-Boot of SpacemiT. Not tried
    'k1': dict(prompt=b'=> ', kernel=0x10200000, disk=0x21000000, before='', scan='', drive=None, crc=False),
    'virt': dict(prompt=None),		# only in QEMU
}
name = os.environ.get('BOARD', 'jh7110')
board = BOARDS[name]
