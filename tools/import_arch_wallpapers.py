#!/usr/bin/env python3
"""Convert the provided Arch wallpaper JPEGs into Freax PNG assets.

Full images are center-cropped to 16:10 at 1440x900; 56x34 thumbnails are
written with the same crop for the wallpaper picker.
"""
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "圆角图标" / "Arch"
OUT = ROOT / "build" / "arch-wallpapers"
FULL = (1440, 900)
THUMB = (56, 34)


def crop_16_10(img):
    w, h = img.size
    if w * 10 > h * 16:
        cw = h * 16 // 10
        x = (w - cw) // 2
        return img.crop((x, 0, x + cw, h))
    ch = w * 10 // 16
    y = (h - ch) // 2
    return img.crop((0, y, w, y + ch))


def up_to_date(out, src):
    return out.exists() and out.stat().st_mtime >= src.stat().st_mtime


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    files = sorted(p for p in SRC.glob("*.jpg") if p.is_file())
    for idx, src in enumerate(files, 1):
        full = OUT / ("arch-%02d.png" % idx)
        thumb = OUT / (".thumb-%02d.png" % idx)
        if not up_to_date(full, src):
            im = Image.open(src).convert("RGB")
            im = crop_16_10(im).resize(FULL, Image.LANCZOS)
            im.save(full, "PNG", optimize=True, compress_level=9)
        if not up_to_date(thumb, src):
            im = Image.open(src).convert("RGB")
            im = crop_16_10(im).resize(THUMB, Image.LANCZOS)
            im.save(thumb, "PNG", optimize=True, compress_level=9)
    total = sum(p.stat().st_size for p in OUT.glob("*.png") if not p.name.startswith("."))
    print("arch wallpapers: %d files, %.1f MiB" % (len(files), total / 1048576.0))


if __name__ == "__main__":
    main()
