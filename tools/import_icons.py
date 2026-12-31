#!/usr/bin/env python3
"""Bake Freax's own SVG icon set into an FDP ARGB header."""
import subprocess
import tempfile
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SIZE = 64
ICON_ROOT = ROOT / "assets" / "art" / "icons"
# Order matches AICON_* ids in usr/desktop.c (0..50).
ICON_NAMES = [
    "files", "terminal", "editor", "settings", "charmap", "store",
    "calendar", "monitor", "about", "power", "lock", "minimize",
    "maximize", "close", "restore", "browser", "bluetooth", "media",
    "brightness", "photos", "freax", "start", "user", "office",
    "calculator", "notes", "paint", "video", "clock", "pdf", "tasks",
    "taskmgr", "devmgr", "sysinfo", "eventvwr", "disk", "services",
    "wifi", "people", "control", "resmon", "weather", "security",
    "archive", "mines", "2048", "timer", "game", "gallery", "generic",
    "volume", "chess", "minecraft", "qq",
]
ICONS = [(name, str(ICON_ROOT / (name + ".svg"))) for name in ICON_NAMES]

def load(svg):
    with tempfile.TemporaryDirectory() as tmp:
        png = Path(tmp) / "icon.png"
        subprocess.run(["magick", "-background", "none", "-density", "192",
                        str(svg), "-resize", "%dx%d" % (SIZE, SIZE), str(png)],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        img = Image.open(png).convert("RGBA")
    canvas = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    canvas.alpha_composite(img, ((SIZE - img.width) // 2,
                                 (SIZE - img.height) // 2))
    return canvas


def main():
    lines = ["#ifndef FREAX_APP_ICONS_H", "#define FREAX_APP_ICONS_H",
             "#include <freax/types.h>", "",
             "#define APP_ICON_SIZE %d" % SIZE, "#define APP_ICON_COUNT %d" % len(ICONS),
             "static const u32 app_icon_argb[APP_ICON_COUNT][%d * %d] = {" % (SIZE, SIZE)]
    for name, svg in ICONS:
        img = load(Path(svg))
        vals = []
        for r, g, b, a in img.getdata():
            vals.append(((a << 24) | (r << 16) | (g << 8) | b) & 0xFFFFFFFF)
        lines.append("/* %s: %s */" % (name, svg))
        lines.append("{")
        for i in range(0, len(vals), 8):
            lines.append(",".join("0x%08x" % v for v in vals[i:i + 8]) + ",")
        lines.append("},")
    lines += ["};", "#endif", ""]
    out = ROOT / "usr" / "lib" / "app_icons.h"
    out.write_text("\n".join(lines))
    print("icons:", out, len(ICONS))


if __name__ == "__main__":
    main()
