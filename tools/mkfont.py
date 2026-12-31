#!/usr/bin/env python3
import sys
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/TTF/DejaVuSansMono.ttf"
W, H = 8, 16

def main(out_path):
    font = ImageFont.truetype(FONT, 15)
    rows = []
    for code in range(32, 127):
        img = Image.new("L", (W, H), 0)
        d = ImageDraw.Draw(img)
        ch = chr(code)
        bbox = d.textbbox((0, 0), ch, font=font)
        gw = bbox[2] - bbox[0]
        gh = bbox[3] - bbox[1]
        x = (W - gw) // 2 - bbox[0]
        y = (H - gh) // 2 - bbox[1]
        d.text((x, y), ch, fill=255, font=font)
        data = []
        for yy in range(H):
            bits = 0
            for xx in range(W):
                if img.getpixel((xx, yy)) > 96:
                    bits |= 1 << (7 - xx)
            data.append(bits)
        rows.append((code, data))
    with open(out_path, "w") as f:
        f.write("/* generated from DejaVu Sans Mono, 8x16 bitmap */\n")
        f.write("#ifndef FREAX_FONT8X16_H\n#define FREAX_FONT8X16_H\n\n")
        f.write("#include <freax/types.h>\n\n")
        f.write("static const u8 font8x16[95][16] = {\n")
        for code, data in rows:
            f.write("    {" + ", ".join("0x%02x" % b for b in data) + "},\n")
        f.write("};\n\n")
        f.write("#define FONT8X16_FIRST 32\n#define FONT8X16_LAST 126\n")
        f.write("#define FONT8X16_WIDTH 8\n#define FONT8X16_HEIGHT 16\n\n")
        f.write("#endif\n")

if __name__ == "__main__":
    main(sys.argv[1])
