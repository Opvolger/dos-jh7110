"""Make the file boot.sd that U-Boot of the Milk-V Duo S and Duo starts by itself, with DOS in it instead of Linux.
usage: mkfit.py original-boot.sd kernel.img disk.img out
The device tree comes from the original file. The format is FIT: a device tree with files in it."""
import struct, sys, zlib

BEGIN, END, PROP, LAST = 1, 2, 3, 9
def read(b):
    """the tree as {name: bytes or another tree}"""
    if b[:4] != b'\xd0\r\xfe\xed': sys.exit(f'{sys.argv[1]}: not a FIT file')
    p, strings = struct.unpack_from('>2I', b, 8)
    root = {}; stack = [root]
    while True:
        token, = struct.unpack_from('>I', b, p); p += 4
        if token == BEGIN:
            e = b.index(0, p); node = {}
            stack[-1][b[p:e].decode()] = node; stack.append(node)
            p = (e + 4) & ~3
        elif token == END: stack.pop()
        elif token == PROP:
            n, name = struct.unpack_from('>2I', b, p); p += 8
            e = b.index(0, strings + name)
            stack[-1][b[strings + name:e].decode()] = b[p:p + n]
            p = (p + n + 3) & ~3
        elif token == LAST: return root['']
def write(tree):
    names, out = bytearray(), bytearray()
    def pad(): out.extend(bytes(-len(out) % 4))
    def node(name, t):
        out.extend(struct.pack('>I', BEGIN) + name.encode() + b'\0'); pad()
        for k, v in t.items():
            if isinstance(v, dict): node(k, v); continue
            at = (b'\0' + names).find(b'\0' + k.encode() + b'\0')
            if at < 0: at = len(names); names.extend(k.encode() + b'\0')
            out.extend(struct.pack('>3I', PROP, len(v), at) + v); pad()
        out.extend(struct.pack('>I', END))
    node('', tree); out.extend(struct.pack('>I', LAST))
    head = 40 + 16		# the header and an empty list of reserved memory
    return struct.pack('>10I', 0xd00dfeed, head + len(out) + len(names), head, head + len(out), 40, 17, 16, 0,
                       len(names), len(out)) + bytes(16) + out + names

def text(s): return s.encode() + b'\0'
def image(data, kind, **more):
    return {'description': text('DOS ' + kind), 'data': data, 'type': text(kind), 'arch': text('riscv'),
            'compression': text('none'), **more,
            'hash-1': {'value': struct.pack('>I', zlib.crc32(data)), 'algo': text('crc32')}}

old, kernel, disk, out = sys.argv[1:]
old = read(open(old, 'rb').read())
(config, c), = old['configurations'].items()	# U-Boot asks for this name
dtb = old['images'][c['fdt'].rstrip(b'\0').decode()]['data']
base = struct.pack('>Q', 0x80200000)		# KERNEL_BASE in kernel/<board>/board.mk
linux = {'os': text('linux')}
fit = write({
    'timestamp': old['timestamp'], 'description': text('DOS for RISC-V'), '#address-cells': struct.pack('>I', 2),
    'images': {'kernel-1': image(open(kernel, 'rb').read(), 'kernel', **linux, load=base, entry=base),
               'ramdisk-1': image(open(disk, 'rb').read(), 'ramdisk', **linux), 'fdt-1': image(dtb, 'flat_dt')},
    'configurations': {config: {'description': text('DOS'), 'kernel': text('kernel-1'), 'ramdisk': text('ramdisk-1'),
                                'fdt': text('fdt-1')}}})
assert read(fit)['images']['fdt-1']['data'] == dtb
open(out, 'wb').write(fit)
