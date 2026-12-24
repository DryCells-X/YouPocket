#!/usr/bin/env python3
"""Tambahkan aset ke psp/images_ui.h (format Image_, ABGR).
Pakai: python3 tools/png2header.py assets/v1.8.10. Butuh Pillow."""
import os
import re
import sys
from PIL import Image

MARK = "/* --- aset v1.8.10 (dibuat tools/png2header.py) --- */\n"
# (nama, lebar, tinggi[, nama file sumber jika beda])
ASSETS = [("dlg_confirm", 32, 32), ("dlg_error", 32, 32), ("dlg_premiere", 32, 32), ("dlg_download", 32, 32),
          ("dlg_ok", 32, 32, "ui_check"), ("ui_check", 14, 14),
          ("more_channel", 20, 20), ("more_playlist", 20, 20), ("more_stats", 20, 20), ("more_download", 20, 20),
          ("menu_sub", 14, 14), ("menu_speed", 14, 14), ("menu_sponsor", 14, 14), ("menu_chapter", 14, 14),
          ("menu_related", 14, 14), ("search_history", 14, 14)]


def convert(folder, name, w, h, source=None):
    im = Image.open(os.path.join(folder, (source or name) + ".png")).convert("RGBA")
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
    for a in ASSETS:                # buang definisi lama bernama sama
        old = re.sub(rf"static const [^\n]*\bUI_({a[0]}_p\[\]|{a[0].upper()} =)[^\n]*\n", "", old)
    with open(header, "w", encoding="utf-8") as f:
        f.write(old + MARK + "".join(convert(sys.argv[1], *a) for a in ASSETS))


if __name__ == "__main__":
    main()
