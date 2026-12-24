#!/usr/bin/env python3
"""Tambahkan aset UI New ke psp/images_ui.h (format Image_, ABGR).
Pakai: python3 tools/png2header.py <folder assets>. Butuh Pillow."""
import os
import sys
from PIL import Image

MARK = "/* --- aset v1.8.9 (dibuat tools/png2header.py) --- */\n"
ASSETS = [("lib_live", 48, 48), ("empty", 56, 56), ("opt_channel", 14, 14), ("opt_download", 14, 14),
          ("opt_queue", 14, 14), ("opt_follow", 14, 14), ("opt_move", 14, 14)]


def convert(folder, name, w, h):
    im = Image.open(os.path.join(folder, name + ".png")).convert("RGBA")
    # perkecil dengan alpha premultiplied agar tepi tidak bergaris
    im = im.convert("RGBa").resize((w, h), Image.LANCZOS).convert("RGBA")
    px = []
    for r, g, b, a in (im.getpixel((x, y)) for y in range(h) for x in range(w)):
        if a < 8:                       # buang sisa latar kotak-kotak
            r = g = b = a = 0
        px.append(f"0x{a << 24 | b << 16 | g << 8 | r:X}")
    return (f"static const unsigned int UI_{name}_p[] = {{{','.join(px)}}};\n"
            f"static const Image_ UI_{name.upper()} = {{ {w}, {h}, UI_{name}_p }};\n")


def main():
    header = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "psp", "images_ui.h")
    with open(header, encoding="utf-8") as f:
        old = f.read().split(MARK)[0]
    with open(header, "w", encoding="utf-8") as f:
        f.write(old + MARK + "".join(convert(sys.argv[1], *a) for a in ASSETS))


if __name__ == "__main__":
    main()
