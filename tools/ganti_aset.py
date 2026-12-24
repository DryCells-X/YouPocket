#!/usr/bin/env python3
"""Ganti gambar yang sudah ada di psp/images_ui.h, ukuran di layar tetap.
Pakai: python3 tools/ganti_aset.py assets/v1.8.12. Butuh Pillow."""
import glob
import os
import re
import sys
from PIL import Image

HEADER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "psp", "images_ui.h")

with open(HEADER, encoding="utf-8") as f:
    text = f.read()
for path in sorted(glob.glob(os.path.join(sys.argv[1], "*.png"))):
    name = os.path.basename(path)[:-4]
    size = re.search(rf"\bUI_{name.upper()} = \{{ (\d+), (\d+),", text)
    if not size:
        print("Dilewati (tidak ada di images_ui.h):", name)
        continue
    w, h = int(size[1]), int(size[2])
    im = Image.open(path).convert("RGBA").convert("RGBa").resize((w, h), Image.LANCZOS).convert("RGBA")
    px = []
    for y in range(h):
        for x in range(w):
            r, g, b, a = im.getpixel((x, y))
            px.append("0x0" if a < 40 else f"0x{a << 24 | b << 16 | g << 8 | r:X}")   # buang sisa latar kotak-kotak
    line = f"static const unsigned int UI_{name}_p[] = {{{','.join(px)}}};"
    text, n = re.subn(rf"static const unsigned int UI_{name}_p\[\] = \{{[^}}]*\}};", lambda m: line, text)
    assert n == 1, name
with open(HEADER, "w", encoding="utf-8") as f:
    f.write(text)
