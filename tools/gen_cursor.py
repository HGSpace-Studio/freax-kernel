#!/usr/bin/env python3
"""Convert the host Xcursor left_ptr image into an FDP cursor header."""
import argparse
import struct
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DEFAULT = Path.home() / ".local/share/icons/GrokBot-Soft-Pointer/cursors/left_ptr"


def load_xcursor(path):
    data = Path(path).read_bytes()
    magic, header, version, ntoc = struct.unpack_from("<IIII", data, 0)
    if magic != 0x72756358:
        raise SystemExit("not an Xcursor file")
    poses = []
    for i in range(ntoc):
        typ, subtype, pos = struct.unpack_from("<III", data, header + i * 12)
        poses.append((typ, subtype, pos))
    images = []
    for typ, subtype, pos in poses:
        if typ != 0xFFFD0002:
            continue
        (chdr, ctyp, size, cver, w, h, xhot, yhot, delay) = \
            struct.unpack_from("<IIIIIIIII", data, pos)
        if ctyp != 0xFFFD0002:
            continue
        raw = data[pos + chdr:pos + chdr + w * h * 4]
        img = Image.new("RGBA", (w, h))
        px = []
        for (argb,) in struct.iter_unpack("<I", raw):
            a = (argb >> 24) & 0xFF
            r = (argb >> 16) & 0xFF
            g = (argb >> 8) & 0xFF
            b = argb & 0xFF
            px.append((r, g, b, a))
        img.putdata(px)
        images.append((size, img, xhot, yhot))
    if not images:
        raise SystemExit("no image chunks")
    images.sort(key=lambda item: item[0])
    best = min(images, key=lambda item: abs(item[0] - 32))
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cursor", default=str(DEFAULT))
    ap.add_argument("--out", default=str(ROOT / "usr" / "lib" / "cursor.h"))
    args = ap.parse_args()
    size, img, xhot, yhot = load_xcursor(args.cursor)
    if img.size != (32, 32):
        sx = 32.0 / img.width
        sy = 32.0 / img.height
        xhot = round(xhot * sx)
        yhot = round(yhot * sy)
        img = img.resize((32, 32), Image.LANCZOS)
    values = []
    for r, g, b, a in img.getdata():
        values.append(((a << 24) | (r << 16) | (g << 8) | b) & 0xFFFFFFFF)
    lines = ["#ifndef FREAX_CURSOR_H", "#define FREAX_CURSOR_H",
             "#include <freax/types.h>", "",
             "#define CURSOR_WIDTH 32", "#define CURSOR_HEIGHT 32",
             "#define CURSOR_XHOT %d" % xhot, "#define CURSOR_YHOT %d" % yhot,
             "", "static const u32 cursor_argb[32 * 32] = {"]
    for i in range(0, len(values), 8):
        lines.append(",".join("0x%08x" % v for v in values[i:i + 8]) + ",")
    lines += ["};", "#endif", ""]
    out = Path(args.out)
    out.write_text("\n".join(lines))
    print("cursor: %s source=%dpx hotspot=%d,%d" % (out, size, xhot, yhot))


if __name__ == "__main__":
    main()
