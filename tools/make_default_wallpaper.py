#!/usr/bin/env python3
"""Generate Freax's default 3D studio-style wallpaper (no text/version marks)."""
import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "wallpapers" / "freax-aurora-0.3.31.png"
W, H = 2400, 1500


def norm(v):
    v = np.asarray(v, dtype=np.float32)
    return v / np.linalg.norm(v)


def blend(img, color, alpha):
    img[:] = img * (1.0 - alpha[..., None]) + color * alpha[..., None]


def add_blur_layer(img, layer, radius):
    """Add a float RGB layer with gaussian blur (used for shadows/glows)."""
    if layer.max() <= 0:
        return
    if radius > 0:
        im = Image.fromarray(np.clip(layer * 255, 0, 255).astype(np.uint8))
        im = im.filter(ImageFilter.GaussianBlur(radius))
        layer = np.asarray(im, dtype=np.float32) / 255.0
    img += layer


def background():
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    u = xx / (W - 1)
    v = yy / (H - 1)
    # Deep midnight sapphire vertical gradient with a warmer horizon glow.
    top = np.array([0.012, 0.020, 0.050], dtype=np.float32)
    mid = np.array([0.020, 0.065, 0.130], dtype=np.float32)
    bot = np.array([0.006, 0.014, 0.030], dtype=np.float32)
    t = v[..., None]
    img = np.where(t < 0.52, top + (mid - top) * (t / 0.52),
                   mid + (bot - mid) * ((t - 0.52) / 0.48))
    # Large soft cyan-blue key glow right of centre.
    def glow(cx, cy, rx, ry, color, strength):
        d = ((u - cx) / rx) ** 2 + ((v - cy) / ry) ** 2
        g = np.exp(-d * 2.2) * strength
        return g[..., None] * np.array(color, dtype=np.float32)

    img += glow(0.70, 0.42, 0.44, 0.55, (0.05, 0.25, 0.42), 1.15)
    img += glow(0.90, 0.22, 0.26, 0.34, (0.45, 0.25, 0.10), 0.75)
    img += glow(0.52, 0.78, 0.34, 0.30, (0.04, 0.24, 0.22), 0.55)
    # Subtle diagonal light shafts from the upper right.
    for xoff, width, strength in ((0.24, 0.055, 0.055), (0.36, 0.03, 0.035),
                                  (0.13, 0.02, 0.025)):
        line = u * 0.75 + v * 0.65 - 1.15 + xoff
        beam = np.exp(-(line / width) ** 2) * (0.45 + 0.55 * (1.0 - v))
        img += beam[..., None] * strength * np.array([0.35, 0.65, 0.85], dtype=np.float32)
    # Vignette.
    vig = 1.0 - 0.42 * np.clip(((u - 0.62) ** 2) * 1.6 + ((v - 0.48) ** 2) * 1.1, 0, 1)
    img *= vig[..., None]
    return img


def torus_shadow(img, cx, cy, rx, ry, rot, tube, strength=0.55):
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    dx = xx - cx
    dy = yy - cy
    c, s = math.cos(rot), math.sin(rot)
    x = dx * c + dy * s
    y = -dx * s + dy * c
    ang = np.arctan2(y / max(ry, 1.0), x / max(rx, 1.0))
    px = np.cos(ang) * rx
    py = np.sin(ang) * ry
    d = np.sqrt((x - px) ** 2 + (y - py) ** 2)
    shadow = np.exp(-((d / (tube * 3.2)) ** 2)) * strength
    layer = shadow[..., None] * np.array([0.0, 0.01, 0.03], dtype=np.float32)
    add_blur_layer(img, layer, 16)
    # Darken instead of add for physical shadow.
    img *= (1.0 - shadow[..., None] * 0.55)


def draw_torus(img, cx, cy, rx, ry, rot, tube, base, rim, emissive, opacity=1.0,
               accent=None):
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    # Local bounding box optimisation.
    pad = tube * 2.2
    xmin = max(0, int(cx - max(rx, ry) - pad))
    xmax = min(W, int(cx + max(rx, ry) + pad))
    ymin = max(0, int(cy - max(rx, ry) - pad))
    ymax = min(H, int(cy + max(rx, ry) + pad))
    X = xx[ymin:ymax, xmin:xmax] - cx
    Y = yy[ymin:ymax, xmin:xmax] - cy
    c, s = math.cos(rot), math.sin(rot)
    x = X * c + Y * s
    y = -X * s + Y * c
    # Parametric ellipse ring point nearest by angle.
    ang = np.arctan2(y / max(ry, 1.0), x / max(rx, 1.0))
    px = np.cos(ang) * rx
    py = np.sin(ang) * ry
    ox = x - px
    oy = y - py
    d = np.sqrt(ox * ox + oy * oy) + 1e-4
    q = d / tube
    inside = q < 1.06
    if not inside.any():
        return
    # Smooth tube edge.
    edge = np.clip((1.04 - q) / 0.10, 0.0, 1.0)
    z = np.sqrt(np.maximum(0.0, 1.0 - np.minimum(q, 1.0) ** 2))
    nx = (ox / d) * np.minimum(q, 1.0)
    ny = (oy / d) * np.minimum(q, 1.0)
    # Rotate ring-space normal back to screen/world.
    wx = nx * c - ny * s
    wy = nx * s + ny * c
    wz = z
    n = np.stack([wx, wy, wz], axis=-1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True) + 1e-6
    # Studio environment reflection: cyan key from upper-left, gold from right.
    l1 = norm([-0.55, -0.70, 0.65])
    l2 = norm([0.85, -0.25, 0.45])
    l3 = norm([0.10, 0.80, 0.45])
    diff1 = np.clip(n @ l1, 0, 1)
    diff2 = np.clip(n @ l2, 0, 1)
    diff3 = np.clip(n @ l3, 0, 1)
    fres = (1.0 - np.clip(wz, 0, 1)) ** 2.4
    view = norm([0.0, -0.25, 1.0])
    h1 = norm(l1 + view)
    h2 = norm(l2 + view)
    spec1 = np.clip(n @ h1, 0, 1) ** 90
    spec2 = np.clip(n @ h2, 0, 1) ** 55
    # Environment gradient based on normal and ring angle.
    env_top = np.array([0.16, 0.42, 0.60], dtype=np.float32)
    env_bot = np.array([0.015, 0.035, 0.075], dtype=np.float32)
    env = env_bot + (env_top - env_bot) * np.clip(n[..., 2] * 0.75 + n[..., 1] * -0.35 + 0.3, 0, 1)[..., None]
    basec = np.array(base, dtype=np.float32)
    rimc = np.array(rim, dtype=np.float32)
    col = (basec * (0.22 + 0.72 * diff1[..., None]) +
           env * (0.50 + 0.55 * diff2[..., None]) +
           rimc * (diff2[..., None] ** 1.7) * 0.65 +
           rimc * (diff3[..., None] ** 2.0) * 0.25 +
           rimc * (spec2[..., None] + spec1[..., None] * 0.55) * 1.15 +
           rimc * fres[..., None] * 0.42)
    if accent is not None:
        ac = np.array(accent, dtype=np.float32)
        # Anodized colour band flowing around the ring.
        band = np.clip(np.sin(ang * 1.0 + 0.7) * 0.5 + 0.5, 0, 1) ** 2
        col += ac * band[..., None] * (0.12 + 0.40 * diff2[..., None])
    col += np.array(emissive, dtype=np.float32) * (0.35 + 0.65 * fres[..., None])
    a = (edge * opacity)[..., None]
    region = img[ymin:ymax, xmin:xmax]
    region[:] = region * (1.0 - a) + col * a


def draw_sphere(img, cx, cy, r, palette="glass"):
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    pad = r * 1.5
    xmin = max(0, int(cx - pad)); xmax = min(W, int(cx + pad))
    ymin = max(0, int(cy - pad)); ymax = min(H, int(cy + pad))
    X = (xx[ymin:ymax, xmin:xmax] - cx) / r
    Y = (yy[ymin:ymax, xmin:xmax] - cy) / r
    rr = np.sqrt(X * X + Y * Y)
    edge = np.clip((1.02 - rr) / 0.035, 0, 1)
    # Soft contact/ambient glow halo behind sphere.
    halo = np.exp(-np.maximum(rr - 1.0, 0.0) * 5.0) * 0.28 * (rr > 0.85)
    region = img[ymin:ymax, xmin:xmax]
    region += (halo * edge)[..., None] * np.array([0.12, 0.30, 0.46], dtype=np.float32)
    if not (edge > 0).any():
        return
    z = np.sqrt(np.maximum(0.0, 1.0 - np.minimum(rr, 1.0) ** 2))
    n = np.stack([X, Y, z], axis=-1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True) + 1e-6
    l1 = norm([-0.55, -0.70, 0.65])
    l2 = norm([0.80, -0.20, 0.55])
    view = norm([0.0, -0.10, 1.0])
    h1 = norm(l1 + view); h2 = norm(l2 + view)
    spec1 = np.clip(n @ h1, 0, 1) ** 120
    spec2 = np.clip(n @ h2, 0, 1) ** 40
    fres = (1.0 - np.clip(z, 0, 1)) ** 2.2
    if palette == "glass":
        base = np.array([0.04, 0.16, 0.28], dtype=np.float32)
        rim = np.array([0.30, 0.72, 0.95], dtype=np.float32)
        warm = np.array([1.0, 0.72, 0.42], dtype=np.float32)
        col = (base * (0.35 + 0.4 * np.clip(n @ l1, 0, 1)[..., None]) +
               rim * fres[..., None] * 0.95 +
               rim * spec1[..., None] * 1.4 +
               warm * spec2[..., None] * 0.55)
        a = edge * (0.80 + 0.20 * fres)
    else:
        base = np.array([0.14, 0.10, 0.06], dtype=np.float32)
        rim = np.array([1.0, 0.66, 0.30], dtype=np.float32)
        col = (base * (0.5 + 0.6 * np.clip(n @ l1, 0, 1)[..., None]) +
               rim * fres[..., None] * 0.75 +
               rim * spec2[..., None] * 1.2 +
               np.array([0.4, 0.7, 0.9], dtype=np.float32) * spec1[..., None] * 0.5)
        a = edge
    region[:] = region * (1.0 - a[..., None]) + col * a[..., None]


def draw_bokeh(img):
    rng = np.random.default_rng(7)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    layer = np.zeros_like(img)
    # Soft luminous dust and bokeh discs clustered right and centre.
    for _ in range(90):
        cx = rng.uniform(0.05, 0.98) * W
        cy = rng.uniform(0.05, 0.95) * H
        if cx / W < 0.35 and rng.random() < 0.55:
            continue
        r = rng.uniform(3, 28)
        d = np.sqrt((xx - cx) ** 2 + (yy - cy) ** 2)
        disc = np.clip((r - d) / max(r * 0.35, 1.0), 0, 1)
        glow = np.exp(-(d / r) ** 2 * 1.8) * 0.6
        col = np.array([0.35, 0.68, 0.95], dtype=np.float32)
        if rng.random() < 0.35:
            col = np.array([1.0, 0.72, 0.42], dtype=np.float32)
        a = (disc * 0.16 + glow * 0.10) * rng.uniform(0.3, 1.0)
        layer += a[..., None] * col
    # Sparse crisp sparkles.
    for _ in range(70):
        cx = int(rng.uniform(0.0, 1.0) * (W - 1))
        cy = int(rng.uniform(0.0, 1.0) * (H - 1))
        if cx / W < 0.3:
            continue
        s = rng.uniform(1.0, 2.8)
        y0, y1 = max(0, int(cy - 8)), min(H, int(cy + 9))
        x0, x1 = max(0, int(cx - 8)), min(W, int(cx + 9))
        gy, gx = np.mgrid[y0:y1, x0:x1].astype(np.float32)
        g = np.exp(-((gx - cx) ** 2 + (gy - cy) ** 2) / (s * s))
        layer[y0:y1, x0:x1] += g[..., None] * np.array([0.65, 0.85, 1.0], dtype=np.float32) * 0.55
    add_blur_layer(img, layer, 0)


def main():
    img = background()
    # Ground/backdrop shadow pool behind the sculpture.
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    pool = np.exp(-(((xx - W * 0.70) / (W * 0.30)) ** 2 +
                    ((yy - H * 0.62) / (H * 0.34)) ** 2) * 2.3)
    img *= (1.0 - pool[..., None] * 0.35)

    # Distant dark metallic ring (depth layer).
    torus_shadow(img, W * 0.74, H * 0.47, W * 0.21, H * 0.175, -0.38, 34, 0.50)
    draw_torus(img, W * 0.74, H * 0.47, W * 0.21, H * 0.175, -0.38, 34,
               base=(0.025, 0.075, 0.145), rim=(0.35, 0.68, 0.92),
               emissive=(0.02, 0.08, 0.16), opacity=0.94)
    # Hero sapphire-gold ribbon ring.
    torus_shadow(img, W * 0.665, H * 0.51, W * 0.225, H * 0.155, 0.42, 54, 0.65)
    draw_torus(img, W * 0.665, H * 0.51, W * 0.225, H * 0.155, 0.42, 54,
               base=(0.035, 0.095, 0.220), rim=(0.95, 0.66, 0.36),
               emissive=(0.05, 0.04, 0.02), accent=(0.10, 0.45, 0.85))
    # Inner glass torus crossing through the hero ring.
    torus_shadow(img, W * 0.705, H * 0.46, W * 0.115, H * 0.115, -0.18, 26, 0.40)
    draw_torus(img, W * 0.705, H * 0.46, W * 0.115, H * 0.115, -0.18, 26,
               base=(0.03, 0.14, 0.20), rim=(0.55, 0.95, 1.0),
               emissive=(0.03, 0.12, 0.15), opacity=0.92)
    # Small champagne-gold orbit ring.
    torus_shadow(img, W * 0.815, H * 0.35, W * 0.060, H * 0.060, 0.62, 13, 0.30)
    draw_torus(img, W * 0.815, H * 0.35, W * 0.060, H * 0.060, 0.62, 13,
               base=(0.18, 0.11, 0.04), rim=(1.0, 0.75, 0.40),
               emissive=(0.04, 0.03, 0.01), accent=(0.85, 0.45, 0.12))

    # Floating glass and gold spheres.
    draw_sphere(img, W * 0.565, H * 0.61, 86, "glass")
    draw_sphere(img, W * 0.810, H * 0.665, 42, "gold")
    draw_sphere(img, W * 0.520, H * 0.32, 30, "glass")
    draw_sphere(img, W * 0.875, H * 0.500, 22, "glass")

    draw_bokeh(img)

    # Keep gradients clean and PNG-compressible (no random grain).
    img = np.clip(img, 0.0, 1.0)
    # Slight S-curve contrast and saturation lift.
    img = img ** 0.96
    lum = img @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
    img = np.clip(lum[..., None] + (img - lum[..., None]) * 1.08, 0, 1)
    out = Image.fromarray((img * 255.0 + 0.5).astype(np.uint8), "RGB")
    out = out.resize((1920, 1200), Image.LANCZOS)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    out.save(OUT, "PNG", optimize=True)
    print("wallpaper:", OUT)


if __name__ == "__main__":
    main()
