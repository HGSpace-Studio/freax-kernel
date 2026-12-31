#!/usr/bin/env python3
"""Build the runtime CJK atlas used by FDP and other FR2D clients."""
import argparse
import struct
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
FONT = "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"
FONT_INDEX = 2
SIZE = 30
MAGIC = b"FXAA"
VERSION = 1


def points():
    pts = []
    pts += range(32, 127)
    pts += range(0xA0, 0x180)
    pts += range(0x2000, 0x2070)
    pts += range(0x20A0, 0x20D0)
    pts += range(0x3000, 0x3040)
    pts += range(0x30A0, 0x3100)
    pts += range(0x370, 0x400)
    pts += range(0x400, 0x500)
    pts += range(0x4E00, 0xA000)
    pts += range(0xFF00, 0xFFF0)
    return sorted(set(pts))


def ui_points():
    """Subset used by HiDPI UI atlases: full Latin/Greek/Cyrillic/punctuation
    plus every CJK character used by the Freax userland.  Rare characters
    outside the subset fall back to the scaled 30 px atlas at runtime."""
    pts = set()
    pts.update(range(32, 127))
    pts.update(range(0xA0, 0x180))
    pts.update(range(0x370, 0x400))
    pts.update(range(0x400, 0x500))
    pts.update(range(0x2000, 0x2070))
    pts.update(range(0x20A0, 0x20D0))
    pts.update(range(0x3000, 0x3040))
    pts.update(range(0x30A0, 0x3100))
    pts.update(range(0xFF00, 0xFFF0))
    for sub in ("usr", "kernel", "init"):
        base = ROOT / sub
        if not base.exists():
            continue
        for path in base.rglob("*"):
            if path.suffix not in (".c", ".h", ".txt"):
                continue
            try:
                text = path.read_text(encoding="utf-8", errors="ignore")
            except OSError:
                continue
            for ch in text:
                cp = ord(ch)
                if (0x3400 <= cp <= 0x4DBF) or (0x4E00 <= cp <= 0x9FFF):
                    pts.add(cp)
    return sorted(pts)


def build(out_path, size=SIZE, pts=None, logical_size=None):
    if pts is None:
        pts = points()
    font = ImageFont.truetype(FONT, size, index=FONT_INDEX)
    adv_font = ImageFont.truetype(FONT, logical_size or size,
                                  index=FONT_INDEX)
    ascent, descent = font.getmetrics()
    line = ascent + descent
    glyphs = []
    bitmap = bytearray()
    for cp in pts:
        ch = chr(cp)
        img = Image.new("L", (size * 2, size * 2), 0)
        draw = ImageDraw.Draw(img)
        try:
            draw.text((size // 2, size // 2), ch, font=font, fill=255)
        except RuntimeError:
            glyphs.append((cp, 0, 0, 0, 0, 0, 0))
            continue
        box = img.getbbox()
        adv = int(adv_font.getlength(ch))
        if not box:
            glyphs.append((cp, 0, 0, 0, 0, adv, 0))
            continue
        x0, y0, x1, y1 = box
        off = len(bitmap)
        bitmap.extend(img.crop((x0, y0, x1, y1)).tobytes())
        glyphs.append((cp, x1 - x0, y1 - y0, x0 - size // 2,
                       y0 - size // 2, adv, off))
    header = MAGIC + struct.pack("<IIIII", VERSION, size, line, len(glyphs),
                                 len(bitmap))
    out = bytearray(header)
    for g in glyphs:
        out += struct.pack("<IHHhhHI", *g)
    out += bitmap

    path = Path(out_path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(out)
    print("atlas: %s glyphs=%d bitmap=%d bytes total=%d" %
          (path, len(glyphs), len(bitmap), len(out)))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "build" / "aa_font.bin"))
    ap.add_argument("--size", type=int, default=SIZE)
    ap.add_argument("--subset", action="store_true",
                    help="UI subset (source CJK characters + Latin)")
    ap.add_argument("--logical-size", type=int, default=0,
                    help="keep glyph advances in this logical px size")
    args = ap.parse_args()
    build(args.out, args.size, ui_points() if args.subset else None,
          args.logical_size or None)
