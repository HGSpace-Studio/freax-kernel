#!/usr/bin/env python3
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "usr" / "lib" / "mono_font.h"
FONT = "/usr/share/fonts/noto/NotoSansMono-Regular.ttf"
SIZE = 14
CELL_W = 8
CELL_H = 16

font = ImageFont.truetype(FONT, SIZE)
glyphs = []
for cp in range(32, 127):
    img = Image.new("L", (CELL_W, CELL_H), 0)
    d = ImageDraw.Draw(img)
    d.text((0, 0), chr(cp), font=font, fill=255, anchor="la")
    rows = []
    for y in range(CELL_H):
        bits = 0
        for x in range(CELL_W):
            if img.getpixel((x, y)) >= 96:
                bits |= 0x80 >> x
        rows.append(bits)
    glyphs.append(rows)

lines = ["#ifndef FREAX_MONO_FONT_H", "#define FREAX_MONO_FONT_H", "",
         "#define MONO_FONT_W %d" % CELL_W, "#define MONO_FONT_H %d" % CELL_H,
         "static const unsigned char mono_font[95][%d] = {" % CELL_H]
for rows in glyphs:
    lines.append("{" + ",".join(str(v) for v in rows) + "},")
lines.append("};")
lines.append("#endif")
OUT.write_text("\n".join(lines) + "\n")
print("mono glyphs", len(glyphs), "bytes", OUT.stat().st_size)

preview = Image.new("RGB", (600, 200), (26, 30, 40))
pd = ImageDraw.Draw(preview)
for i, text in enumerate(("freax> fastfetch", "Freax 0.3.5", "type 'help' for commands")):
    for j, ch in enumerate(text):
        for y in range(CELL_H):
            for x in range(CELL_W):
                if glyphs[ord(ch) - 32][y] & (0x80 >> x):
                    pd.point((10 + j * CELL_W + x, 20 + i * 40 + y), fill=(200, 232, 200))
preview.save("/tmp/mono_preview.png")
