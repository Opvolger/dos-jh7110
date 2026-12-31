"""What the scripts must know of each board. BOARD=name in the environment chooses one (make sets it).
kernel, disk: where U-Boot loads them. booti moves the kernel to KERNEL_BASE in kernel/<board>/board.mk:
2 MB after the start of the RAM."""
import os

BOARDS = {
    'jh7110': dict(prompt=b'StarFive # ', kernel=0x40200000, disk=0x48000000, before='pci enum',
                   scan='pci enum; nvme scan', drive='nvme 0:1', crc=True),
    # U-Boot of Milk-V. The RAM disk stays below the memory of the second core and of U-Boot itself
    'sg2000': dict(prompt=b'soph# ', kernel=0x80200000, disk=0x9c000000, big_disk=0x90000000,
                   tftp=0x88000000,	# it refuses to load at the other addresses from the network, but it can copy
                   before='setenv initrd_high 0xffffffffffffffff; setenv fdt_high 0xffffffffffffffff',
                   mac='02:00:00:20:00:02',	# else U-Boot makes up another one, and gets another address, each time
                   scan='mmc rescan', drive=None, crc=False),
    # the same U-Boot, in 64 MB: it keeps 27 MB at the end free for a camera and works below that,
    # from about 0x81b00000. So not much more than 6 MB can be loaded
    'cv1800b': dict(prompt=b'cv180x_c906# ', kernel=0x80200000, disk=0x83000000, tftp=0x81400000,
                    before='setenv initrd_high 0xffffffffffffffff; setenv fdt_high 0xffffffffffffffff',
                    mac='02:00:00:18:00:02', scan='mmc rescan', drive=None, crc=False, modes=8),
    # U-Boot of SpacemiT. booti moves the kernel to 0x200000. Only the letter s stops the automatic start
    'k1': dict(prompt=b'=> ', stop=b's', kernel=0x10000000, disk=0x21000000, before='', scan='mmc dev 2', drive='mmc 2:1', crc='quiet',
               args=' ethaddr=${ethaddr}'),	# it does not put the address in the device tree
    'virt': dict(prompt=None),		# only in QEMU
}
name = os.environ.get('BOARD', 'jh7110')
board = BOARDS[name]
