#!/usr/bin/env python3
"""Bake HGSpace Studio / XingJi Interactive logos into an ARGB header."""
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "圆角图标"
OUT = ROOT / "usr" / "lib" / "brand_assets.h"

SPECS = [
    ("brand_hgspace", "HGSpace横版.png", 240, 64),
    ("brand_xingji", "XINGJI_blueback.png", 240, 72),
]


def bake(path, w, h):
    img = Image.open(path).convert("RGBA")
    img = img.resize((w, h), Image.LANCZOS)
    values = []
    for r, g, b, a in img.getdata():
        values.append(((a << 24) | (r << 16) | (g << 8) | b) & 0xFFFFFFFF)
    return values


def main():
    lines = ["#ifndef FREAX_BRAND_ASSETS_H", "#define FREAX_BRAND_ASSETS_H",
             "#include <freax/types.h>", "",
             "struct brand_logo {",
             "    int width;",
             "    int height;",
             "    const freax_u32 *pixels;",
             "};", ""]
    for name, fname, w, h in SPECS:
        vals = bake(SRC / fname, w, h)
        lines.append("#define %s_W %d" % (name.upper(), w))
        lines.append("#define %s_H %d" % (name.upper(), h))
        lines.append("static const freax_u32 %s_pixels[%d * %d] = {" % (name, w, h))
        for i in range(0, len(vals), 8):
            lines.append(",".join("0x%08x" % v for v in vals[i:i + 8]) + ",")
        lines.append("};")
        lines.append("static const struct brand_logo %s = { %d, %d, %s_pixels };"
                     % (name, w, h, name))
        lines.append("")
    lines += ["#endif", ""]
    OUT.write_text("\n".join(lines))
    print("brand:", OUT)


if __name__ == "__main__":
    main()
