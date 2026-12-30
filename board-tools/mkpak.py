#!/usr/bin/env python3
"""Usage: mkpak.py out.pak directory [subdirectory...]: a PAK file for Quake (II) with the files of these
subdirectories. Names in a PAK file can be 55 characters; names in DOS have only 8.3."""
import os
import struct
import sys

out, top, *parts = sys.argv[1:]
names = sorted(os.path.relpath(os.path.join(d, f), top) for p in parts for d, _, fs in os.walk(os.path.join(top, p)) for f in fs)
if not names or len(names) > 4096:
    sys.exit(f'{len(names)} files in {top}: {" ".join(parts)}; it must be 1 to 4096')
with open(out, 'wb') as pak:
    pak.write(bytes(12))
    table = b''
    for name in names:
        with open(os.path.join(top, name), 'rb') as f:
            data = f.read()
        inside = name.lower().encode()
        if len(inside) > 55:
            sys.exit(f'name too long: {name}')
        table += struct.pack('<56sii', inside, pak.tell(), len(data))
        pak.write(data)
    start = pak.tell()
    pak.write(table)
    pak.seek(0)
    pak.write(struct.pack('<4sii', b'PACK', start, len(table)))
