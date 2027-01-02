#!/usr/bin/env python3
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "wallpapers" / "freax-starlight-1.1.0.png"
MARK = ROOT / "assets" / "branding" / "freax-mark-light-1024.png"
FONT_BOLD = "/usr/share/fonts/noto/NotoSans-Bold.ttf"
W, H = 1920, 1200

yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
u = xx / (W - 1)
v = yy / (H - 1)

c0 = np.array([0.012, 0.038, 0.115], np.float32)
c1 = np.array([0.028, 0.135, 0.385], np.float32)
c2 = np.array([0.060, 0.315, 0.700], np.float32)
img = c0[None, None, :] + (c1 - c0)[None, None, :] * (np.clip(v * 1.12, 0, 1) ** 1.15)[..., None]
u0, v0 = 0.66, 0.44
glow = np.exp(-(((u - u0) / 0.62) ** 2 + ((v - v0) / 0.58) ** 2) * 1.5)
img += (c2 - c1)[None, None, :] * glow[..., None] * 1.35
img = np.clip(img, 0, 1)


def screen(base, layer):
    return 1.0 - (1.0 - base) * (1.0 - np.clip(layer, 0, 1))


T = np.clip(np.sin(np.pi * u), 0, 1) ** 0.45
d0 = yy - (0.54 * H - 0.25 * xx)
img = screen(img, np.exp(-(d0 / (0.26 * H)) ** 2)[..., None] * np.array([0.08, 0.24, 0.46], np.float32))

beams = [
    (1560, -0.33, 90, 0.34, (0.16, 0.48, 0.95), 1.2, 0.10),
    (1320, -0.29, 42, 0.36, (0.24, 0.66, 1.00), 2.1, 0.45),
    (1160, -0.31, 16, 0.50, (0.55, 0.86, 1.00), 2.8, 0.25),
    (980, -0.27, 70, 0.30, (0.14, 0.44, 0.92), 1.5, 0.72),
    (840, -0.33, 9, 0.58, (0.78, 0.95, 1.00), 3.3, 0.60),
    (690, -0.28, 54, 0.38, (0.20, 0.58, 1.00), 1.8, 0.33),
    (520, -0.35, 120, 0.23, (0.10, 0.36, 0.84), 1.0, 0.82),
    (360, -0.30, 22, 0.42, (0.46, 0.80, 1.00), 2.4, 0.15),
    (180, -0.32, 64, 0.26, (0.16, 0.50, 0.96), 1.4, 0.55),
    (30, -0.26, 12, 0.46, (0.68, 0.92, 1.00), 3.0, 0.40),
    (1710, -0.37, 26, 0.30, (0.38, 0.74, 1.00), 2.6, 0.77),
    (1460, -0.24, 36, 0.30, (0.30, 0.68, 1.00), 2.2, 0.05),
    (1250, -0.40, 6, 0.44, (0.82, 0.96, 1.00), 3.8, 0.50),
    (1100, -0.21, 130, 0.18, (0.08, 0.32, 0.80), 1.1, 0.28),
    (760, -0.38, 5, 0.40, (0.80, 0.96, 1.00), 4.1, 0.18),
    (420, -0.25, 28, 0.28, (0.34, 0.72, 1.00), 2.9, 0.66),
]
for b, slope, sig, amp, col, freq, phase in beams:
    d = yy - (b + slope * xx)
    core = np.exp(-(d / sig) ** 2)
    halo = np.exp(-(d / (sig * 3.4)) ** 2)
    mod = 0.42 + 0.58 * (0.5 + 0.5 * np.sin(2 * np.pi * (u * freq + phase)))
    mod *= 0.55 + 0.45 * (0.5 + 0.5 * np.sin(2 * np.pi * (u * freq * 1.9 + phase * 2.3)))
    env = 0.25 + 0.75 * T
    layer = (core * 0.72 + halo * 0.28) * mod * env * amp
    img = screen(img, layer[..., None] * np.array(col, np.float32))

for b, slope, sig, amp in [(1500, -0.30, 22, 0.22), (1050, -0.34, 30, 0.18), (640, -0.27, 26, 0.2), (300, -0.36, 18, 0.18)]:
    d = yy - (b + slope * xx)
    layer = np.exp(-(d / (sig * 2.4)) ** 2) * amp * (0.35 + 0.65 * T)
    img = np.clip(img * (1.0 - layer[..., None] * np.array([0.72, 0.62, 0.45], np.float32)), 0, 1)

vig = 1.0 - 0.26 * np.clip(((u - 0.66) ** 2) * 1.15 + ((v - 0.46) ** 2) * 0.85, 0, 1)
left = 0.76 + 0.24 * np.clip(u / 0.36, 0, 1)
top = 0.86 + 0.14 * np.clip(v / 0.35, 0, 1)
img = np.clip(img * vig[..., None] * left[..., None] * top[..., None], 0, 1)
base = Image.fromarray((img * 255.0 + 0.5).astype(np.uint8), "RGB").convert("RGBA")

mark = Image.open(MARK).convert("RGBA").resize((250, 250), Image.LANCZOS)
overlay = Image.new("RGBA", (W, H), (0, 0, 0, 0))
d = ImageDraw.Draw(overlay)
font = ImageFont.truetype(FONT_BOLD, 126)
sub_font = ImageFont.truetype(FONT_BOLD, 23)
letters = "FREAX"
spacing = 10
widths = [font.getlength(ch) for ch in letters]
total_w = sum(widths) + spacing * (len(letters) - 1)
right_edge = 1832
text_x = int(right_edge - total_w)
text_y = 790
x = text_x
for ch, w in zip(letters, widths):
    color = (229, 72, 59, 255) if ch == "X" else (243, 238, 228, 255)
    d.text((x, text_y), ch, font=font, fill=color)
    x += w + spacing
d.text((text_x + 6, text_y + 138), "FREE  ·  FREAK  ·  X", font=sub_font, fill=(188, 216, 244, 235))
overlay.alpha_composite(mark, (1082, 752))

shadow = overlay.filter(ImageFilter.GaussianBlur(10))
shadow.putalpha(shadow.getchannel("A").point(lambda p: int(p * 0.55)))
shadow_bg = Image.new("RGBA", (W, H), (0, 0, 0, 0))
shadow_bg.paste((4, 16, 38), (0, 6), shadow.getchannel("A"))
base.alpha_composite(shadow_bg)
base.alpha_composite(overlay)

refl = overlay.crop((0, 748, W, 1020)).transpose(Image.FLIP_TOP_BOTTOM).filter(ImageFilter.GaussianBlur(1.2))
fade = np.linspace(0.26, 0.0, refl.height) ** 1.25
arr = np.asarray(refl.getchannel("A")).astype(np.float32) * fade[:, None]
refl.putalpha(Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8)))
base.alpha_composite(refl, (0, 1020))

out = base.convert("RGB")
OUT.parent.mkdir(parents=True, exist_ok=True)
out.save(OUT, "PNG", optimize=True)
print("wallpaper:", OUT, "%dx%d" % out.size, "%d bytes" % OUT.stat().st_size)
