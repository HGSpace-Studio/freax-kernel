#!/usr/bin/env python3
import sys
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"
SIZE = 16
CHARS = [0x5218, 0x6D2A, 0x65ED]


def main(out):
    font = ImageFont.truetype(FONT, SIZE)
    rows = []
    for code in CHARS:
        img = Image.new("L", (16, 16), 0)
        d = ImageDraw.Draw(img)
        d.text((0, 0), chr(code), font=font, fill=255)
        bits = []
        for y in range(16):
            hi = 0
            lo = 0
            for x in range(8):
                if img.getpixel((x, y)) > 96:
                    hi |= 1 << (7 - x)
            for x in range(8, 16):
                if img.getpixel((x, y)) > 96:
                    lo |= 1 << (15 - x)
            bits.append((hi, lo))
        rows.append((code, bits))
    with open(out, "w") as f:
        f.write("#ifndef FREAX_FONT_CJK_H\n#define FREAX_FONT_CJK_H\n\n")
        f.write("#include <freax/types.h>\n\n")
        f.write("struct cjk_glyph { u32 codepoint; u16 rows[16]; };\n\n")
        f.write("static const struct cjk_glyph cjk_glyphs[] = {\n")
        for code, bits in rows:
            f.write("    { 0x%04x, {" % code)
            f.write(", ".join("0x%02x%02x" % (hi, lo) for hi, lo in bits))
            f.write("} },\n")
        f.write("};\n\n#define CJK_GLYPH_COUNT (sizeof(cjk_glyphs)/sizeof(cjk_glyphs[0]))\n\n")
        f.write("#endif\n")


if __name__ == "__main__":
    main(sys.argv[1])