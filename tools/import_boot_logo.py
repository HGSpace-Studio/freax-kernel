#!/usr/bin/env python3
"""Bake the HGSpace Studio wordmark for the boot splash into C headers.

The logo is flattened onto the Freax boot background (#101418) so both the
UEFI loader and the kernel can draw it with simple opaque fills.
"""
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "圆角图标" / "HGSpace横版.png"
BG = (0x10, 0x14, 0x18)
# Different targets have different size budgets (kernel boot area is tight).
SPECS = (("bootloader/include/hgspace_logo.h", 344, 92),
         ("include/freax/hgspace_logo.h", 160, 43))


def main():
    source = Image.open(SRC).convert("RGBA")
    for rel, w, h in SPECS:
        img = source.resize((w, h), Image.LANCZOS)
        vals = []
        for r, g, b, a in img.getdata():
            vals.append(((a & 0xFF) << 24) | (r << 16) | (g << 8) | b)
        lines = [
            "#ifndef FREAX_HGSPACE_LOGO_H",
            "#define FREAX_HGSPACE_LOGO_H",
            "#define HGS_LOGO_W %d" % w,
            "#define HGS_LOGO_H %d" % h,
            "#define HGS_LOGO_BG 0x00101418u",
            "static const unsigned int hgs_logo_pixels[%d * %d] = {" % (w, h),
        ]
        for i in range(0, len(vals), 8):
            lines.append(",".join("0x%08x" % v for v in vals[i:i + 8]) + ",")
        lines += ["};", "#endif", ""]
        out = ROOT / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text("\n".join(lines))
        print("boot logo:", out, w, h)


if __name__ == "__main__":
    main()
