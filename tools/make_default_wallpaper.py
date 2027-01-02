#!/usr/bin/env python3
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "wallpapers" / "freax-colorfield-1.1.0.png"
LOGO = ROOT / "assets" / "branding" / "freax-lockup-stacked-1024.png"
W, H = 1920, 1200
SS = 2

INK = "#11161F"
BONE = "#EDE6D8"
TEAL = "#1D4F52"
SLATE = "#275A78"
TERRACOTTA = "#BC5A43"
CORAL = "#E88363"


def rect(d, x0, y0, x1, y1, color):
    d.rectangle((x0 * SS, y0 * SS, x1 * SS - 1, y1 * SS - 1), fill=color)


def disc(d, cx, cy, r, color):
    d.ellipse(((cx - r) * SS, (cy - r) * SS, (cx + r) * SS, (cy + r) * SS),
              fill=color)


def main():
    img = Image.new("RGB", (W * SS, H * SS), INK)
    d = ImageDraw.Draw(img)
    rect(d, 1040, 0, W, 744, BONE)
    rect(d, 1040, 744, W, H, SLATE)
    rect(d, 744, 216, 1040, H, TEAL)
    disc(d, 1368, 744, 224, TERRACOTTA)
    rect(d, 1720, 920, 1840, 1040, CORAL)
    out = img.resize((W, H), Image.LANCZOS)
    if LOGO.is_file():
        logo = Image.open(LOGO).convert("RGBA").resize((560, 560), Image.LANCZOS)
        out.paste(logo, (150, 320), logo)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    out.save(OUT, "PNG", optimize=True)
    print("wallpaper:", OUT, "%dx%d" % out.size, "%d bytes" % OUT.stat().st_size)


if __name__ == "__main__":
    main()
