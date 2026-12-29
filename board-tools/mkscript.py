"""Make a U-Boot script image (as "mkimage -T script" does). usage: mkscript.py in.txt out.scr"""
import struct, sys, zlib
text = open(sys.argv[1], 'rb').read()
data = struct.pack('>II', len(text), 0) + text
def header(crc):	# magic, header crc, time, size, load, entry, data crc, Linux, RISC-V, script, not compressed
    return struct.pack('>7I4B32s', 0x27051956, crc, 0, len(data), 0, 0, zlib.crc32(data), 5, 26, 6, 0, b'DOS for RISC-V')
open(sys.argv[2], 'wb').write(header(zlib.crc32(header(0))) + data)
