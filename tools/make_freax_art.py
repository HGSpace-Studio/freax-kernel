#!/usr/bin/env python3
"""Generate Freax's own SVG art: app icons, Start emblem and version wallpaper.

The desktop bakes the 48x48 icons into an ARGB header.  The wallpaper is a
design master; the compositor draws the same composition procedurally so it
stays crisp at every framebuffer resolution.
"""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ICON_DIR = ROOT / "assets" / "art" / "icons"
WALL_DIR = ROOT / "assets" / "wallpapers"
VERSION = re.search(r'FREAX_VERSION_STRING "([^"]+)"',
                    (ROOT / "include/freax/version.h").read_text()).group(1)

GLASS = """
<defs>
  <linearGradient id="glass" x1="0" y1="0" x2="0.9" y2="1">
    <stop offset="0" stop-color="#31455c"/>
    <stop offset="0.52" stop-color="#182431"/>
    <stop offset="1" stop-color="#0c131c"/>
  </linearGradient>
  <linearGradient id="aqua" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#8fe4e0"/>
    <stop offset="1" stop-color="#1f8f9b"/>
  </linearGradient>
  <linearGradient id="blue" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#73c9ff"/>
    <stop offset="1" stop-color="#1f67b5"/>
  </linearGradient>
  <linearGradient id="coral" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#ff846f"/>
    <stop offset="1" stop-color="#b52d26"/>
  </linearGradient>
  <linearGradient id="cream" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#fffaf0"/>
    <stop offset="1" stop-color="#d9cdb4"/>
  </linearGradient>
</defs>
"""


def tile(body, accent="#6fe0da"):
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48" width="48" height="48">
{GLASS}
  <rect x="3" y="3" width="42" height="42" rx="6" fill="url(#glass)" stroke="#9db4c8" stroke-opacity=".55"/>
  <path d="M4.5 8.5Q4.5 4.5 8.5 4.5H39.5Q43.5 4.5 43.5 8.5V15H4.5Z" fill="#ffffff" opacity=".13"/>
  <path d="M4 38H44" stroke="{accent}" stroke-width="1" opacity=".32"/>
{body}
</svg>
'''


def bare(body):
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48" width="48" height="48">
{GLASS}
{body}
</svg>
'''


ICONS = {
    "files": tile('''
  <path d="M9 16H20L23 20H39V35Q39 38 36 38H12Q9 38 9 35Z" fill="url(#blue)"/>
  <path d="M9 16H20L23 20H39V24H9Z" fill="#a9dcff" opacity=".42"/>
  <path d="M12 25H36" stroke="#0a315c" stroke-width="1.5" opacity=".45"/>
  <path d="M12 29H29" stroke="#0a315c" stroke-width="1.5" opacity=".3"/>
'''),
    "terminal": tile('''
  <rect x="9" y="12" width="30" height="24" rx="2.5" fill="#071016" stroke="url(#aqua)" stroke-width="1.4"/>
  <path d="M14 19L20 24L14 29" fill="none" stroke="#8fe4e0" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>
  <path d="M23 30H32" stroke="#f3f7fa" stroke-width="2.2" stroke-linecap="round"/>
  <path d="M11 15H37" stroke="#ffffff" stroke-opacity=".15"/>
'''),
    "editor": tile('''
  <path d="M13 8H31L37 14V38Q37 40 35 40H13Q11 40 11 38V10Q11 8 13 8Z" fill="url(#cream)" stroke="#93a3b2" stroke-width=".8"/>
  <path d="M31 8V14H37" fill="#d7dce1" stroke="#93a3b2" stroke-width=".8"/>
  <path d="M16 20H31M16 25H33M16 30H28" stroke="#386fa6" stroke-width="2" stroke-linecap="round"/>
  <path d="M28 33L38 23L41 26L31 36L27 37Z" fill="url(#coral)" stroke="#7b1f1b" stroke-width=".5"/>
'''),
    "settings": tile('''
  <g transform="translate(24 24)" fill="url(#cream)">
    <circle r="9"/><circle r="5.5" fill="#182431"/>
    <g id="teeth">
      <rect x="-2.5" y="-16" width="5" height="7" rx="1"/>
      <rect x="-2.5" y="9" width="5" height="7" rx="1"/>
      <rect x="-16" y="-2.5" width="7" height="5" rx="1"/>
      <rect x="9" y="-2.5" width="7" height="5" rx="1"/>
    </g>
    <use href="#teeth" transform="rotate(45)"/>
  </g>
'''),
    "locale": tile('''
  <circle cx="24" cy="24" r="13" fill="url(#aqua)" stroke="#d9ffff" stroke-width="1"/>
  <ellipse cx="24" cy="24" rx="6" ry="13" fill="none" stroke="#0b4d55" stroke-width="1.2"/>
  <path d="M11 24H37M13.5 17.5H34.5M13.5 30.5H34.5" stroke="#0b4d55" stroke-width="1.2" fill="none"/>
'''),
    "store": tile('''
  <path d="M13 18H35L37 39H11Z" fill="url(#coral)" stroke="#7f1c19" stroke-width=".8"/>
  <path d="M18 20V15Q18 9 24 9Q30 9 30 15V20" fill="none" stroke="#ffe9db" stroke-width="2.2"/>
  <path d="M20 27H27M23.5 24V33" stroke="#fff7ec" stroke-width="2.2" stroke-linecap="round"/>
'''),
    "game": tile('''
  <path d="M13 19Q9 20 8 27L9 33Q10 37 14 36L19 33H29L34 36Q38 37 39 33L40 27Q39 20 35 19Q31 19 29 21H19Q17 19 13 19Z" fill="url(#coral)" stroke="#6e1714" stroke-width=".8"/>
  <path d="M15 25V31M12 28H18" stroke="#fff3e8" stroke-width="2" stroke-linecap="round"/>
  <circle cx="33" cy="26" r="2" fill="#ffe9dc"/><circle cx="36" cy="30" r="2" fill="#7fe7df"/>
'''),
    "monitor": tile('''
  <rect x="8" y="11" width="32" height="21" rx="2" fill="#07121c" stroke="url(#aqua)" stroke-width="1.2"/>
  <path d="M19 37H29M24 32V37" stroke="#b9c9d7" stroke-width="2"/>
  <path d="M12 25L17 20L21 26L26 18L31 24L36 21" fill="none" stroke="#73e6c9" stroke-width="1.8" stroke-linejoin="round"/>
'''),
    "about": tile('''
  <circle cx="24" cy="24" r="13" fill="none" stroke="url(#aqua)" stroke-width="2.2"/>
  <circle cx="24" cy="16.5" r="2.2" fill="#dffdfa"/>
  <path d="M24 22V32" stroke="#dffdfa" stroke-width="3" stroke-linecap="round"/>
'''),
    "power": bare('''
  <circle cx="24" cy="25" r="12" fill="none" stroke="url(#cream)" stroke-width="3" stroke-dasharray="62 14" transform="rotate(58 24 25)"/>
  <path d="M24 9V23" stroke="#fffaf0" stroke-width="3.4" stroke-linecap="round"/>
'''),
    "lock": bare('''
  <rect x="13" y="21" width="22" height="17" rx="2.5" fill="url(#cream)" stroke="#8f8168"/>
  <path d="M17 21V15Q17 9 24 9Q31 9 31 15V21" fill="none" stroke="#fffaf0" stroke-width="3"/>
  <circle cx="24" cy="29" r="2.5" fill="#22303e"/><path d="M24 30V35" stroke="#22303e" stroke-width="2"/>
'''),
    "minimize": bare('''<path d="M13 33H35" stroke="#ffffff" stroke-width="2.4" stroke-linecap="square"/>'''),
    "maximize": bare('''<rect x="13" y="13" width="22" height="22" fill="none" stroke="#ffffff" stroke-width="2.2"/>'''),
    "close": bare('''<path d="M14 14L34 34M34 14L14 34" stroke="#ffffff" stroke-width="2.6" stroke-linecap="square"/>'''),
    "restore": bare('''<rect x="16" y="11" width="19" height="19" fill="none" stroke="#ffffff" stroke-width="2"/><rect x="11" y="17" width="19" height="19" fill="none" stroke="#ffffff" stroke-width="2"/>'''),
    "network": bare('''
  <path d="M8 20Q24 7 40 20" fill="none" stroke="#eaf7ff" stroke-width="3" stroke-linecap="round"/>
  <path d="M13 26Q24 17 35 26" fill="none" stroke="#9fe7ff" stroke-width="3" stroke-linecap="round"/>
  <path d="M18 32Q24 27 30 32" fill="none" stroke="#ffffff" stroke-width="3" stroke-linecap="round"/>
  <circle cx="24" cy="38" r="2.3" fill="#ffffff"/>
'''),
    "bluetooth": bare('''<path d="M23 7V41L34 31L14 17M23 7L34 17L14 31" fill="none" stroke="#dff5ff" stroke-width="2.6" stroke-linejoin="round" stroke-linecap="round"/>'''),
    "volume": bare('''
  <path d="M10 20H17L25 13V35L17 28H10Z" fill="#f4fbff"/>
  <path d="M29 18Q34 24 29 30M33 14Q41 24 33 34" fill="none" stroke="#9fe7ff" stroke-width="2.2" stroke-linecap="round"/>
'''),
    "brightness": bare('''
  <circle cx="24" cy="24" r="7" fill="#fff4d2" stroke="#e7b34e" stroke-width="1.5"/>
  <g stroke="#ffe7a8" stroke-width="2" stroke-linecap="round">
    <path d="M24 7V12M24 36V41M7 24H12M36 24H41M12 12L15.5 15.5M32.5 32.5L36 36M36 12L32.5 15.5M15.5 32.5L12 36"/>
  </g>
'''),
    "wallpaper": tile('''
  <rect x="9" y="11" width="30" height="26" rx="1.5" fill="#dff2ff" stroke="#8aa8bd"/>
  <path d="M11 34L20 23L26 30L31 25L37 34Z" fill="#2d83c3"/>
  <circle cx="32" cy="17" r="3" fill="#ffd26b"/>
'''),
    "freax": tile('''
  <circle cx="24" cy="24" r="13.5" fill="#f6ead2" stroke="#8f2b24" stroke-width="1.2"/>
  <circle cx="24" cy="24" r="11.5" fill="url(#coral)"/>
  <path d="M19 15H23V34H19ZM23 15H32L30.4 20H23ZM23 23H30L28.4 28H23Z" fill="#fff4e2"/>
''', accent="#ff8b7b"),
    "start": bare('''
  <circle cx="24" cy="24" r="19" fill="#0a1622" stroke="#8fb6d4" stroke-opacity=".55"/>
  <circle cx="24" cy="24" r="15.5" fill="url(#coral)"/>
  <circle cx="24" cy="24" r="15.5" fill="none" stroke="#ffd8c4" stroke-opacity=".7"/>
  <path d="M18 12H23V37H18ZM23 12H35L32.5 19H23ZM23 23H32L29.5 30H23Z" fill="url(#cream)"/>
  <path d="M11 15Q24 3 37 15" fill="none" stroke="#ffffff" stroke-opacity=".38" stroke-width="2"/>
'''),
}


def wallpaper():
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1440 900" width="1440" height="900">
  <defs>
    <linearGradient id="sky" x1="0" y1="0" x2="0.25" y2="1">
      <stop offset="0" stop-color="#07111f"/>
      <stop offset="0.48" stop-color="#0d2942"/>
      <stop offset="1" stop-color="#123b56"/>
    </linearGradient>
    <linearGradient id="beamA" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="#5ee0d6" stop-opacity="0"/>
      <stop offset="0.5" stop-color="#5ee0d6" stop-opacity=".20"/>
      <stop offset="1" stop-color="#5ee0d6" stop-opacity="0"/>
    </linearGradient>
    <linearGradient id="beamB" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="#6db6ff" stop-opacity="0"/>
      <stop offset="0.55" stop-color="#6db6ff" stop-opacity=".15"/>
      <stop offset="1" stop-color="#6db6ff" stop-opacity="0"/>
    </linearGradient>
    <radialGradient id="glow" cx="0.5" cy="0.5" r="0.5">
      <stop offset="0" stop-color="#7ff2e3" stop-opacity=".30"/>
      <stop offset="1" stop-color="#7ff2e3" stop-opacity="0"/>
    </radialGradient>
    <linearGradient id="fbar" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="#f8eedb" stop-opacity=".94"/>
      <stop offset="1" stop-color="#c9dddf" stop-opacity=".74"/>
    </linearGradient>
  </defs>
  <rect width="1440" height="900" fill="url(#sky)"/>
  <ellipse cx="430" cy="760" rx="620" ry="420" fill="url(#glow)"/>
  <g opacity=".95">
    <polygon points="760,900 1110,0 1235,0 885,900" fill="url(#beamA)"/>
    <polygon points="1000,900 1290,0 1370,0 1080,900" fill="url(#beamB)"/>
    <polygon points="80,900 250,560 340,560 170,900" fill="url(#beamB)" opacity=".5"/>
  </g>
  <g transform="translate(800 120) skewY(-7)" opacity=".92">
    <rect x="0" y="0" width="86" height="560" fill="url(#fbar)" opacity=".78"/>
    <rect x="86" y="0" width="250" height="94" fill="url(#fbar)" opacity=".66"/>
    <rect x="86" y="150" width="184" height="88" fill="url(#fbar)" opacity=".58"/>
    <rect x="86" y="0" width="8" height="560" fill="#ff7b68" opacity=".9"/>
    <rect x="86" y="0" width="250" height="6" fill="#ffb3a5" opacity=".55"/>
  </g>
  <g transform="translate(96 86)">
    <path d="M0 22V0H53L46 10H11V15H41L34 22Z" fill="#f8ead2"/>
    <path d="M22 0V22H0V0Z" fill="#d94737"/>
    <text x="68" y="18" font-family="DejaVu Sans" font-weight="bold" font-size="27" letter-spacing="7" fill="#f8ead2">FREAX</text>
    <text x="69" y="38" font-family="DejaVu Sans" font-size="10" letter-spacing="4" fill="#8fe4df">FREE / FREAK / UNIX</text>
  </g>
  <g transform="translate(104 760)">
    <text x="0" y="0" font-family="DejaVu Sans" font-weight="bold" font-size="26" letter-spacing="2" fill="#eaf4f4">SIGNAL</text>
    <text x="0" y="28" font-family="DejaVu Sans" font-size="14" letter-spacing="4" fill="#7aa8bb">FREAX OS {VERSION}</text>
  </g>
  <g transform="translate(1230 780)" opacity=".8">
    <circle cx="24" cy="24" r="23" fill="none" stroke="#8fe4df" stroke-opacity=".55"/>
    <path d="M16 10H20V38H16ZM20 10H34L31 17H20ZM20 23H31L28 30H20Z" fill="#f8ead2"/>
  </g>
</svg>
'''


def main():
    ICON_DIR.mkdir(parents=True, exist_ok=True)
    WALL_DIR.mkdir(parents=True, exist_ok=True)
    for name, svg in ICONS.items():
        (ICON_DIR / (name + ".svg")).write_text(svg)
    wall = WALL_DIR / ("freax-signal-%s.svg" % VERSION)
    wall.write_text(wallpaper())
    preview = WALL_DIR / ("freax-signal-%s.png" % VERSION)
    subprocess.run(["rsvg-convert", str(wall), "-w", "1440", "-h", "900",
                    "-o", str(preview)], check=True)
    print("art: %d icons" % len(ICONS))
    print("wallpaper:", wall)
    print("preview:", preview)


if __name__ == "__main__":
    main()
