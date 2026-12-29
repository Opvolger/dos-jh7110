#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""frames.py png DIR OUT.png [COLUMNS]   all *.raw frames of DIR in one picture (game data: only in build/ or /tmp)
frames.py compare DIR1 DIR2           compare the frames.txt files of dosrun and host.
                                      Doom sometimes draws a few pixels from memory next to a texture, and
                                      those are different in every run, so 1% of the frames may differ"""
import glob
import sys

def picture(name):
    from PIL import Image
    data = open(name, "rb").read()
    size = {w * h: (w, h) for w, h in ((320, 200), (320, 240), (640, 400), (640, 480), (800, 600), (1024, 768),
                                       (1280, 720), (1280, 1024))}[len(data) - 768]
    im = Image.frombytes("P", size, data[768:])
    im.putpalette([v << 2 | v >> 4 for v in data[:768]])
    return im.convert("RGB")

def main():
    if len(sys.argv) >= 4 and sys.argv[1] == "png":
        from PIL import Image
        names, cols = sorted(glob.glob(sys.argv[2] + "/*.raw")), int((sys.argv + ["4"])[4])
        w, h = (v + 4 for v in picture(names[0]).size)
        sheet = Image.new("RGB", (cols * w, -(-len(names) // cols) * h), "white")
        for i, n in enumerate(names):
            sheet.paste(picture(n), (i % cols * w, i // cols * h))
        sheet.save(sys.argv[3])
        print(len(names), "frames:", " ".join(n[-10:-4] for n in names))
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "compare":
        a, b = ([l.split() for l in open(d + "/frames.txt")] for d in sys.argv[2:4])
        bad = [x[0] for x, y in zip(a, b) if x != y]
        print(f"{len(a)} and {len(b)} frames, {len(bad)} differ" + (f", first {bad[0]}" if bad else ""))
        return len(bad) * 100 > len(a) or len(a) != len(b)
    print(__doc__)
    return 2

sys.exit(main())
