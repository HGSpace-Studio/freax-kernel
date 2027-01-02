#!/usr/bin/env python3
"""Generate Freax's default 2D color-block wallpaper with the Freax logo.

Design: flat modernist color fields only — deep ink on the left carrying the
official Freax F+half-X lockup (the lockup's ink background is matched to the
wallpaper ink so it blends seamlessly), a warm bone field above a slate field
on the right, a deep teal column, one terracotta disc on the horizon seam and
a small coral square. No gradients, shadows, lighting or 3D.
"""
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "wallpapers" / "freax-colorfield-1.1.0.png"
LOGO = ROOT / "assets" / "branding" / "freax-lockup-stacked-1024.png"
W, H = 1920, 1200
SS = 2  # supersampling for crisp circle edges

INK = "#11161F"  # matches freax-lockup-stacked-1024.png background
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

    # Right-hand fields: warm bone above the horizon, slate below it.
    rect(d, 1040, 0, W, 744, BONE)
    rect(d, 1040, 744, W, H, SLATE)

    # Deep teal column rising from the bottom edge, left of the fields.
    rect(d, 744, 216, 1040, H, TEAL)

    # Terracotta disc sitting on the bone/slate horizon seam.
    disc(d, 1368, 744, 224, TERRACOTTA)

    # Small coral accent square on the slate field.
    rect(d, 1720, 920, 1840, 1040, CORAL)

    out = img.resize((W, H), Image.LANCZOS)

    # Official Freax lockup on the ink field; its baked background equals INK.
    if LOGO.is_file():
        logo = Image.open(LOGO).convert("RGBA").resize((560, 560), Image.LANCZOS)
        out.paste(logo, (150, 320), logo)

    OUT.parent.mkdir(parents=True, exist_ok=True)
    out.save(OUT, "PNG", optimize=True)
    print("wallpaper:", OUT, "%dx%d" % out.size, "%d bytes" % OUT.stat().st_size)


if __name__ == "__main__":
    main()
