#!/usr/bin/env python3
"""Generate the Fluent-style Freax application icon SVG set (no background tiles)."""
from pathlib import Path
import math

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "art" / "icons"


def lin(gid, a, b, x1=0, y1=0, x2=0, y2=1):
    return ('<linearGradient id="%s" x1="%s" y1="%s" x2="%s" y2="%s">'
            '<stop offset="0" stop-color="%s"/>'
            '<stop offset="1" stop-color="%s"/></linearGradient>' % (gid, x1, y1, x2, y2, a, b))


def wrap(defs, body):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" width="64" height="64">\n'
            '<defs>%s</defs>\n%s\n</svg>\n' % (defs, body))


def gear_path(cx, cy, r_out, r_root, r_hole, teeth=8):
    pts = []
    step = 2 * math.pi / teeth
    for i in range(teeth):
        a = i * step
        for da, r in ((-0.28, r_root), (-0.19, r_out), (0.19, r_out), (0.28, r_root)):
            ang = a + da * step
            pts.append((cx + math.cos(ang) * r, cy + math.sin(ang) * r))
    outer = "M" + " L".join("%.2f %.2f" % p for p in pts) + " Z"
    inner = ("M%.2f %.2f A%.2f %.2f 0 1 0 %.2f %.2f A%.2f %.2f 0 1 0 %.2f %.2f Z" %
             (cx + r_hole, cy, r_hole, r_hole, cx - r_hole, cy, r_hole, r_hole, cx + r_hole, cy))
    return outer + " " + inner


ICONS = {}

ICONS["files"] = wrap(
    lin("f1", "#D89312", "#B7770B") + lin("f2", "#FFD35A", "#F2AE00"),
    '''<path d="M7 17 Q7 13 11 13 H23 L28.5 19 H51 Q56 19 56 23.5 V48 Q56 53 51 53 H13 Q7 53 7 48 Z" fill="url(#f1)"/>
<path d="M7 24 H57 V48 Q57 53 52 53 H12 Q7 53 7 48 Z" fill="url(#f2)"/>
<path d="M10 25 H54" stroke="#FFE7A3" stroke-width="1.4" opacity=".75"/>
<path d="M12 49.5 H52" stroke="#D99410" stroke-width="1.2" opacity=".55"/>''')

ICONS["terminal"] = wrap(
    lin("t1", "#354354", "#171D26") + lin("t2", "#4B5A6E", "#2F3B4B"),
    '''<rect x="6.5" y="9.5" width="51" height="45" rx="8" fill="url(#t1)" stroke="#4D5D72" stroke-width="1.2"/>
<path d="M6.5 18 Q6.5 9.5 15 9.5 H49 Q57.5 9.5 57.5 18 V20.5 H6.5 Z" fill="url(#t2)"/>
<circle cx="13" cy="15" r="1.5" fill="#7C8CA1"/>
<circle cx="18" cy="15" r="1.5" fill="#7C8CA1"/>
<circle cx="23" cy="15" r="1.5" fill="#7C8CA1"/>
<path d="M15 29 L23 35 L15 41" fill="none" stroke="#F2F6FB" stroke-width="3.2" stroke-linecap="round" stroke-linejoin="round"/>
<path d="M28 42 H42" stroke="#63B3FF" stroke-width="3.2" stroke-linecap="round"/>''')

ICONS["editor"] = wrap(
    lin("e1", "#F8FBFF", "#E8EFF7") + lin("e2", "#3A90EA", "#1E68C0"),
    '''<path d="M15 8 Q12 8 12 11 V53 Q12 57 16 57 H48 Q52 57 52 53 V8 Z" fill="#000000" opacity="0" />
<path d="M16 7 H48 Q52 7 52 11 V25 H12 V11 Q12 7 16 7 Z" fill="url(#e2)"/>
<path d="M12 25 H52 V53 Q52 57 48 57 H16 Q12 57 12 53 Z" fill="url(#e1)" stroke="#C5D1DE" stroke-width="1"/>
<path d="M19 33 H45" stroke="#8FA6BD" stroke-width="2.4" stroke-linecap="round"/>
<path d="M19 40 H41" stroke="#A8BBCD" stroke-width="2.2" stroke-linecap="round"/>
<path d="M19 47 H36" stroke="#A8BBCD" stroke-width="2.2" stroke-linecap="round"/>
<circle cx="19" cy="13" r="1.7" fill="#FFFFFF" opacity=".85"/>
<circle cx="26" cy="13" r="1.7" fill="#FFFFFF" opacity=".85"/>
<circle cx="33" cy="13" r="1.7" fill="#FFFFFF" opacity=".85"/>''')

ICONS["settings"] = wrap(
    lin("s1", "#5C9BEA", "#2365B6"),
    '''<path d="%s" fill="url(#s1)" fill-rule="evenodd"/>
<circle cx="32" cy="32" r="15" fill="none" stroke="#FFFFFF" stroke-width="1.2" opacity=".22"/>''' %
    gear_path(32, 32, 27, 20.5, 7.5, 8))

ICONS["charmap"] = wrap(
    lin("c1", "#FFFFFF", "#EDF2F8"),
    '''<rect x="9" y="12" width="46" height="40" rx="6" fill="url(#c1)" stroke="#BFCDDC" stroke-width="1.2"/>
<path d="M17 40 L23.5 21 L30 40 M19.7 33.5 H27.3" fill="none" stroke="#2E7CD5" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>
<rect x="35" y="22" width="12" height="4" rx="2" fill="#9BB0C5"/>
<rect x="35" y="30" width="12" height="4" rx="2" fill="#9BB0C5"/>
<rect x="35" y="38" width="8" height="4" rx="2" fill="#C6D2DF"/>''')

ICONS["store"] = wrap(
    lin("st1", "#3B91F0", "#185CBA") + lin("st2", "#2A78D0", "#124E9F"),
    '''<path d="M23 22 C23 10.5 41 10.5 41 22" fill="none" stroke="#7FB8F5" stroke-width="4" stroke-linecap="round"/>
<path d="M11 21 H53 L56.5 51.5 Q56.8 55 53.2 55 H10.8 Q7.2 55 7.5 51.5 Z" fill="url(#st1)"/>
<path d="M11 21 H53 L54 29.5 H10 Z" fill="url(#st2)" opacity=".8"/>
<path d="M19 35 H45" stroke="#FFFFFF" stroke-width="2.4" stroke-linecap="round" opacity=".9"/>
<path d="M22 42 H42" stroke="#CFE4FF" stroke-width="2" stroke-linecap="round" opacity=".8"/>''')

ICONS["calendar"] = wrap(
    lin("ca1", "#FFFFFF", "#E9EFF6") + lin("ca2", "#EF5858", "#C93434"),
    '''<rect x="10" y="11" width="44" height="45" rx="6" fill="url(#ca1)" stroke="#BFCBD9" stroke-width="1.2"/>
<path d="M10 17 Q10 11 16 11 H48 Q54 11 54 17 V24 H10 Z" fill="url(#ca2)"/>
<rect x="19" y="7" width="4" height="10" rx="2" fill="#D3DEE9" stroke="#9AAABD" stroke-width="1"/>
<rect x="41" y="7" width="4" height="10" rx="2" fill="#D3DEE9" stroke="#9AAABD" stroke-width="1"/>
<g fill="#A9BACB">
<rect x="17" y="31" width="6" height="6" rx="1.5"/>
<rect x="27" y="31" width="6" height="6" rx="1.5"/>
<rect x="37" y="31" width="6" height="6" rx="1.5"/>
<rect x="17" y="41" width="6" height="6" rx="1.5"/>
<rect x="37" y="41" width="6" height="6" rx="1.5"/>
</g>
<rect x="27" y="41" width="6" height="6" rx="1.5" fill="#2F7CD5"/>''')

ICONS["monitor"] = wrap(
    lin("mo1", "#2F3B4B", "#131923") + lin("mo2", "#8E9EB2", "#5D6D82"),
    '''<rect x="6.5" y="10" width="51" height="35" rx="6" fill="url(#mo1)" stroke="#4B5A6E" stroke-width="1.2"/>
<path d="M27 45 H37 V51 H27 Z" fill="#8797AA"/>
<path d="M20 51 H44 Q46 51 46 53.5 Q46 55 44 55 H20 Q18 55 18 53.5 Q18 51 20 51 Z" fill="url(#mo2)"/>
<path d="M13 32 L20 26 L26 33 L33 22 L40 30 L47 24 L51 28" fill="none" stroke="#55C2F7" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"/>''')

ICONS["about"] = wrap(
    lin("ab1", "#3E96F2", "#1B62BD"),
    '''<circle cx="32" cy="32" r="24" fill="url(#ab1)"/>
<circle cx="32" cy="32" r="21.5" fill="none" stroke="#FFFFFF" stroke-width="1.2" opacity=".22"/>
<circle cx="32" cy="20.5" r="3.2" fill="#FFFFFF"/>
<rect x="29.2" y="27" width="5.6" height="19" rx="2.8" fill="#FFFFFF"/>''')

ICONS["sysinfo"] = ICONS["about"]

ICONS["power"] = wrap("",
    '''<path d="M32 10 V29" stroke="#EAF2FA" stroke-width="5.2" stroke-linecap="round"/>
<path d="M21 17.5 A20 20 0 1 0 43 17.5" fill="none" stroke="#EAF2FA" stroke-width="5.2" stroke-linecap="round"/>''')

ICONS["lock"] = wrap(
    lin("lo1", "#E9F0F7", "#C3D0DF"),
    '''<path d="M21 28 V22 A11 11 0 0 1 43 22 V28" fill="none" stroke="#DDE7F2" stroke-width="4.6" stroke-linecap="round"/>
<rect x="15" y="27" width="34" height="26" rx="5" fill="url(#lo1)"/>
<circle cx="32" cy="38" r="3.4" fill="#5A6B80"/>
<rect x="30.4" y="40" width="3.2" height="8" rx="1.6" fill="#5A6B80"/>''')

ICONS["minimize"] = wrap("",
    '<path d="M18 32 H46" stroke="#EAF2FA" stroke-width="4.6" stroke-linecap="round"/>')
ICONS["maximize"] = wrap("",
    '<rect x="17" y="17" width="30" height="30" rx="3" fill="none" stroke="#EAF2FA" stroke-width="4"/>')
ICONS["close"] = wrap("",
    '<path d="M19 19 L45 45 M45 19 L19 45" stroke="#EAF2FA" stroke-width="4.6" stroke-linecap="round"/>')
ICONS["restore"] = wrap("",
    '''<rect x="15" y="22" width="24" height="24" rx="3" fill="none" stroke="#EAF2FA" stroke-width="3.4" opacity=".7"/>
<rect x="24" y="15" width="25" height="25" rx="3" fill="none" stroke="#EAF2FA" stroke-width="3.4"/>''')

ICONS["browser"] = wrap(
    lin("br1", "#3FA0FF", "#1559B4"),
    '''<circle cx="32" cy="32" r="24" fill="url(#br1)"/>
<circle cx="32" cy="32" r="21" fill="none" stroke="#FFFFFF" stroke-width="1.2" opacity=".35"/>
<ellipse cx="32" cy="32" rx="10.5" ry="22" fill="none" stroke="#FFFFFF" stroke-width="2" opacity=".9"/>
<path d="M10 25 H54 M10 39 H54" stroke="#FFFFFF" stroke-width="2" opacity=".9"/>
<path d="M32 8 A24 24 0 0 1 54 35" fill="none" stroke="#BFE3FF" stroke-width="2.4" opacity=".8"/>''')

ICONS["bluetooth"] = wrap("",
    '''<path d="M32 9 V55 L45 44 L22 25 M22 39 L45 20 L32 9" fill="none" stroke="#EAF2FA" stroke-width="4" stroke-linecap="round" stroke-linejoin="round"/>''')

ICONS["media"] = wrap(
    lin("me1", "#4AA3F7", "#1C5EC0"),
    '''<circle cx="32" cy="32" r="24" fill="url(#me1)"/>
<circle cx="32" cy="32" r="21" fill="none" stroke="#FFFFFF" stroke-width="1.2" opacity=".3"/>
<path d="M26.5 20.5 L45 32 L26.5 43.5 Z" fill="#FFFFFF"/>''')

ICONS["brightness"] = wrap("",
    '''<circle cx="32" cy="32" r="9" fill="#EAF2FA"/>
<g stroke="#EAF2FA" stroke-width="3.6" stroke-linecap="round">
<path d="M32 10 V17 M32 47 V54 M10 32 H17 M47 32 H54 M16.5 16.5 L21.5 21.5 M42.5 42.5 L47.5 47.5 M47.5 16.5 L42.5 21.5 M21.5 42.5 L16.5 47.5"/>
</g>''')

ICONS["photos"] = wrap(
    lin("ph1", "#5EB8FF", "#1E6DCE") + lin("ph2", "#FFFFFF", "#E6EEF8"),
    '''<rect x="15" y="9" width="38" height="35" rx="5" fill="url(#ph2)" stroke="#BECBD9" stroke-width="1.2" transform="rotate(7 34 26)"/>
<rect x="11" y="17" width="42" height="36" rx="6" fill="url(#ph1)"/>
<circle cx="42" cy="28" r="4.2" fill="#FFE08A"/>
<path d="M15 49 L27 34 L35 43 L40 38 L50 49 Z" fill="#FFFFFF" opacity=".9"/>
<path d="M15 49 L27 34 L31 39 L24 49 Z" fill="#BFE0FF" opacity=".9"/>''')

# Freax seal from the official brand mark (transparent circular emblem, no square tile).
ICONS["freax"] = wrap("",
    '''<circle cx="32" cy="32" r="29.75" fill="#F3E8D0" stroke="#171A1F" stroke-width="2.25"/>
<circle cx="32" cy="32" r="25.75" fill="#C63C2F"/>
<circle cx="32" cy="32" r="23.75" fill="none" stroke="#F3E8D0" stroke-width="0.7" opacity=".55"/>
<path fill="#F3E8D0" d="M22 18.75 H29.75 V44.75 H22 Z"/>
<path fill="#F3E8D0" d="M29.75 18.75 H44.75 L42 26 H29.75 Z"/>
<path fill="#F3E8D0" d="M29.75 29.75 H40.5 L37.75 37 H29.75 Z"/>''')
ICONS["start"] = ICONS["freax"]

ICONS["user"] = wrap("",
    '''<circle cx="32" cy="23" r="10" fill="#EAF2FA"/>
<path d="M14 54 C14 42.5 22 36.5 32 36.5 C42 36.5 50 42.5 50 54 Z" fill="#EAF2FA"/>''')

ICONS["office"] = wrap(
    lin("of1", "#3C93F0", "#1A60BA") + lin("of2", "#FFFFFF", "#E8EFF7"),
    '''<path d="M21 9 H45 L53 17 V50 Q53 54 49 54 H21 Q17 54 17 50 V13 Q17 9 21 9 Z" fill="url(#of1)"/>
<path d="M13 17 H39 L47 25 V57 H13 Q10 57 10 54 V20 Q10 17 13 17 Z" fill="url(#of2)" stroke="#C1CDDB" stroke-width="1.1"/>
<path d="M39 17 V25 H47" fill="#D4DFEC" stroke="#B8C6D6" stroke-width="1"/>
<path d="M17 31 H39" stroke="#7E96AF" stroke-width="2.2" stroke-linecap="round"/>
<path d="M17 38 H37" stroke="#A3B6C8" stroke-width="2" stroke-linecap="round"/>
<path d="M17 45 H31" stroke="#A3B6C8" stroke-width="2" stroke-linecap="round"/>''')

ICONS["calculator"] = wrap(
    lin("cl1", "#F9FBFD", "#DDE6EF") + lin("cl2", "#C9D5E2", "#AEBECD"),
    '''<rect x="15" y="7" width="34" height="50" rx="6" fill="url(#cl1)" stroke="#B5C3D2" stroke-width="1.3"/>
<rect x="20" y="12" width="24" height="10" rx="2.5" fill="url(#cl2)"/>
<g fill="#A7B8C9">
<rect x="20" y="27" width="6" height="6" rx="1.5"/>
<rect x="29" y="27" width="6" height="6" rx="1.5"/>
<rect x="38" y="27" width="6" height="6" rx="1.5"/>
<rect x="20" y="36" width="6" height="6" rx="1.5"/>
<rect x="29" y="36" width="6" height="6" rx="1.5"/>
<rect x="20" y="45" width="6" height="6" rx="1.5"/>
<rect x="29" y="45" width="6" height="6" rx="1.5"/>
</g>
<rect x="38" y="36" width="6" height="15" rx="1.8" fill="#2C7BD4"/>''')

ICONS["notes"] = wrap(
    lin("no1", "#FFE07A", "#F5B82E"),
    '''<path d="M14 9 H44 L51 16 V52 Q51 55 48 55 H16 Q13 55 13 52 V12 Q13 9 16 9 Z" fill="url(#no1)" stroke="#D99A1C" stroke-width="1"/>
<path d="M44 9 L51 16 H44 Z" fill="#FFF0B8" stroke="#D99A1C" stroke-width=".8"/>
<path d="M19 26 H40" stroke="#B47A0B" stroke-width="2.2" stroke-linecap="round" opacity=".8"/>
<path d="M19 34 H43" stroke="#B47A0B" stroke-width="2.2" stroke-linecap="round" opacity=".6"/>
<path d="M19 42 H35" stroke="#B47A0B" stroke-width="2.2" stroke-linecap="round" opacity=".6"/>''')

ICONS["paint"] = wrap(
    lin("pa1", "#FFFFFF", "#E7EEF6"),
    '''<path d="M32 9 C46 9 56 19 56 31.5 C56 42.5 48 49 39 49 C34.5 49 32 46.5 32 43.5 C32 41 33.6 39 36 38.2 C37.2 37.7 37 36 35.8 35.2 C33.5 33.6 30 36 26.5 36 C17 36 8.5 29.5 8.5 21.5 C8.5 14.2 18.5 9 32 9 Z" fill="url(#pa1)" stroke="#BECBD9" stroke-width="1.2"/>
<circle cx="20" cy="21" r="4.2" fill="#E74C4C"/>
<circle cx="31" cy="17" r="4.2" fill="#F2A31B"/>
<circle cx="42" cy="19.5" r="4.2" fill="#2FB36D"/>
<circle cx="48" cy="29" r="4.2" fill="#2C7BD4"/>
<circle cx="17.5" cy="31" r="4.2" fill="#8A63D8"/>
<circle cx="44.5" cy="41.5" r="6.8" fill="#E6EEF6" stroke="#BECBD9" stroke-width="1.2"/>''')

ICONS["video"] = wrap(
    lin("vi1", "#33435A", "#151C26"),
    '''<rect x="7" y="12" width="50" height="40" rx="7" fill="url(#vi1)" stroke="#4A5C74" stroke-width="1.2"/>
<g fill="#8EA2BA">
<rect x="11" y="16" width="3" height="5" rx="1"/>
<rect x="11" y="24" width="3" height="5" rx="1"/>
<rect x="11" y="32" width="3" height="5" rx="1"/>
<rect x="11" y="40" width="3" height="5" rx="1"/>
<rect x="50" y="16" width="3" height="5" rx="1"/>
<rect x="50" y="24" width="3" height="5" rx="1"/>
<rect x="50" y="32" width="3" height="5" rx="1"/>
<rect x="50" y="40" width="3" height="5" rx="1"/>
</g>
<path d="M27 22 L43 32 L27 42 Z" fill="#FFFFFF"/>''')

ICONS["clock"] = wrap(
    lin("ck1", "#FFFFFF", "#E8EFF7"),
    '''<circle cx="32" cy="32" r="24" fill="url(#ck1)" stroke="#2E7CD5" stroke-width="3"/>
<g stroke="#9FB2C5" stroke-width="2" stroke-linecap="round">
<path d="M32 13 V17 M32 47 V51 M13 32 H17 M47 32 H51"/>
</g>
<path d="M32 32 V20" stroke="#32465E" stroke-width="2.8" stroke-linecap="round"/>
<path d="M32 32 L41 37" stroke="#2E7CD5" stroke-width="2.8" stroke-linecap="round"/>
<circle cx="32" cy="32" r="2.6" fill="#2E7CD5"/>''')

ICONS["pdf"] = wrap(
    lin("pd1", "#FFFFFF", "#E9EFF7"),
    '''<path d="M16 7 H41 L50 16 V55 Q50 57 48 57 H16 Q14 57 14 55 V9 Q14 7 16 7 Z" fill="url(#pd1)" stroke="#BDCAD8" stroke-width="1.2"/>
<path d="M41 7 L50 16 H41 Z" fill="#D6E0EC" stroke="#BDCAD8" stroke-width="1"/>
<rect x="15" y="36" width="34" height="14" rx="3.5" fill="#D93B3B"/>
<text x="32" y="46.2" text-anchor="middle" font-family="DejaVu Sans, Arial, sans-serif" font-size="9.5" font-weight="700" fill="#FFFFFF">PDF</text>
<path d="M20 22 H36" stroke="#9FB2C5" stroke-width="2.2" stroke-linecap="round"/>
<path d="M20 28 H32" stroke="#B5C4D3" stroke-width="2" stroke-linecap="round"/>''')

ICONS["tasks"] = wrap(
    lin("ts1", "#FFFFFF", "#E8EFF7"),
    '''<rect x="10" y="9" width="44" height="46" rx="6" fill="url(#ts1)" stroke="#BFCCDA" stroke-width="1.2"/>
<path d="M10 15 Q10 9 16 9 H48 Q54 9 54 15 V19 H10 Z" fill="#2E7CD5"/>
<circle cx="20" cy="30" r="5" fill="#2FB36D"/>
<path d="M17.5 30 L19.3 32 L22.7 28.2" fill="none" stroke="#FFFFFF" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>
<path d="M29 30 H45" stroke="#8EA3B8" stroke-width="2.4" stroke-linecap="round"/>
<circle cx="20" cy="42" r="5" fill="#2E7CD5"/>
<path d="M17.5 42 L19.3 44 L22.7 40.2" fill="none" stroke="#FFFFFF" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>
<path d="M29 42 H42" stroke="#8EA3B8" stroke-width="2.4" stroke-linecap="round"/>''')

ICONS["taskmgr"] = wrap(
    lin("tm1", "#33445A", "#161D28"),
    '''<rect x="7" y="12" width="50" height="36" rx="6" fill="url(#tm1)" stroke="#4B5D74" stroke-width="1.2"/>
<g fill="#59B8F4">
<rect x="14" y="32" width="6" height="10" rx="1.5"/>
<rect x="23" y="26" width="6" height="16" rx="1.5"/>
<rect x="32" y="29" width="6" height="13" rx="1.5"/>
<rect x="41" y="20" width="6" height="22" rx="1.5" fill="#56C596"/>
</g>
<path d="M27 48 H37 V53 H27 Z" fill="#8194A9"/>
<path d="M20 53 H44" stroke="#93A5B8" stroke-width="3.2" stroke-linecap="round"/>''')

ICONS["devmgr"] = wrap(
    lin("dm1", "#5578A6", "#2A4468"),
    '''<g stroke="#9FB2C7" stroke-width="2.4" stroke-linecap="round">
<path d="M25 11 V16 M32 11 V16 M39 11 V16 M25 48 V53 M32 48 V53 M39 48 V53 M11 25 H16 M11 32 H16 M11 39 H16 M48 25 H53 M48 32 H53 M48 39 H53"/>
</g>
<rect x="14" y="14" width="36" height="36" rx="5" fill="url(#dm1)" stroke="#7092BD" stroke-width="1.2"/>
<rect x="22" y="22" width="20" height="20" rx="3" fill="#E3ECF6"/>
<rect x="27" y="27" width="10" height="10" rx="2" fill="#3B75BD"/>''')

ICONS["eventvwr"] = wrap(
    lin("ev1", "#FFFFFF", "#E8EFF7"),
    '''<rect x="12" y="8" width="40" height="48" rx="5" fill="url(#ev1)" stroke="#BECBD9" stroke-width="1.2"/>
<rect x="17" y="15" width="30" height="3.2" rx="1.6" fill="#2E7CD5"/>
<circle cx="21" cy="26" r="3" fill="#E74C4C"/>
<path d="M27 26 H44" stroke="#94A8BC" stroke-width="2.2" stroke-linecap="round"/>
<circle cx="21" cy="35" r="3" fill="#F2A31B"/>
<path d="M27 35 H41" stroke="#A8BACA" stroke-width="2.2" stroke-linecap="round"/>
<circle cx="21" cy="44" r="3" fill="#2FB36D"/>
<path d="M27 44 H45" stroke="#94A8BC" stroke-width="2.2" stroke-linecap="round"/>''')

ICONS["disk"] = wrap(
    lin("dk1", "#EDF2F7", "#B9C6D5") + lin("dk2", "#7E90A5", "#4C5D72"),
    '''<rect x="8" y="18" width="48" height="28" rx="6" fill="url(#dk1)" stroke="#93A5B8" stroke-width="1.3"/>
<rect x="8" y="33" width="48" height="13" rx="6" fill="url(#dk2)" opacity=".9"/>
<rect x="15" y="27" width="25" height="5" rx="2.5" fill="#8D9FB3"/>
<circle cx="47" cy="29.5" r="3" fill="#3CCB7A"/>
<path d="M14 43 H36" stroke="#DCE6F0" stroke-width="2" stroke-linecap="round" opacity=".55"/>''')

ICONS["services"] = wrap(
    lin("sv1", "#5C9BEA", "#2365B6") + lin("sv2", "#8A9BB0", "#5A6B80"),
    '''<path d="%s" fill="url(#sv1)" fill-rule="evenodd"/>
<path d="%s" fill="url(#sv2)" fill-rule="evenodd"/>''' %
    (gear_path(27, 27, 19, 14.5, 5.5, 8), gear_path(44, 44, 13, 9.8, 3.8, 8)))

ICONS["wifi"] = wrap("",
    '''<circle cx="32" cy="48" r="4.2" fill="#EAF2FA"/>
<path d="M19.5 39 A17.7 17.7 0 0 1 44.5 39" fill="none" stroke="#EAF2FA" stroke-width="4.4" stroke-linecap="round"/>
<path d="M12 31.5 A28.3 28.3 0 0 1 52 31.5" fill="none" stroke="#EAF2FA" stroke-width="4.4" stroke-linecap="round"/>''')

ICONS["people"] = wrap(
    lin("pe1", "#5BA7F5", "#2469BF") + lin("pe2", "#C9D8E9", "#93ADC9"),
    '''<circle cx="43" cy="24" r="8" fill="url(#pe2)"/>
<path d="M31 51 C31 40.5 36.5 35 43 35 C49.5 35 55 40.5 55 51 Z" fill="url(#pe2)"/>
<circle cx="25" cy="24" r="10" fill="url(#pe1)"/>
<path d="M9 54 C9 41.5 16 35 25 35 C34 35 41 41.5 41 54 Z" fill="url(#pe1)"/>''')

ICONS["control"] = wrap(
    lin("cn1", "#4A94E8", "#2365B6"),
    '''<g stroke="#AEBFD1" stroke-width="4" stroke-linecap="round">
<path d="M12 19 H52 M12 32 H52 M12 45 H52"/>
</g>
<circle cx="23" cy="19" r="5.5" fill="url(#cn1)" stroke="#FFFFFF" stroke-width="1.6"/>
<circle cx="42" cy="32" r="5.5" fill="url(#cn1)" stroke="#FFFFFF" stroke-width="1.6"/>
<circle cx="30" cy="45" r="5.5" fill="url(#cn1)" stroke="#FFFFFF" stroke-width="1.6"/>''')

ICONS["resmon"] = wrap(
    lin("rm1", "#2E3E50", "#151C24"),
    '''<rect x="7" y="10" width="50" height="38" rx="6" fill="url(#rm1)" stroke="#4C5E73" stroke-width="1.2"/>
<path d="M11 40 L19 34 L26 36 L33 24 L40 29 L47 20 L53 24 V45 H11 Z" fill="#3BB7A0" opacity=".45"/>
<path d="M11 40 L19 34 L26 36 L33 24 L40 29 L47 20 L53 24" fill="none" stroke="#5EE0C0" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>
<path d="M25 48 H39 V53 H25 Z" fill="#8194A9"/>
<path d="M19 53 H45" stroke="#93A5B8" stroke-width="3.2" stroke-linecap="round"/>''')

ICONS["weather"] = wrap(
    lin("we1", "#FFD35A", "#F2A300") + lin("we2", "#FFFFFF", "#DEE9F5"),
    '''<circle cx="41" cy="23" r="12" fill="url(#we1)"/>
<path d="M18 46 C12.5 46 9 42.3 9 37.5 C9 32.8 12.8 29 17.5 29 C19 23 24 19 30 19 C37 19 42.5 24 43 30.5 C47.5 31.2 51 35 51 39.5 C51 43.3 48 46 44 46 Z" fill="url(#we2)" stroke="#BFD1E4" stroke-width="1.1"/>''')

ICONS["security"] = wrap(
    lin("se1", "#3F95F2", "#1B5FB9"),
    '''<path d="M32 8 L52 15 V30.5 C52 43.5 43 52 32 56 C21 52 12 43.5 12 30.5 V15 Z" fill="url(#se1)"/>
<path d="M32 8 L52 15 V30.5 C52 43.5 43 52 32 56 C21 52 12 43.5 12 30.5 V15 Z" fill="none" stroke="#7DB8F7" stroke-width="1.2" opacity=".6"/>
<path d="M22.5 32 L29.5 39 L42.5 25.5" fill="none" stroke="#FFFFFF" stroke-width="4.2" stroke-linecap="round" stroke-linejoin="round"/>''')

ICONS["archive"] = wrap(
    lin("ar1", "#EADCC3", "#CDB690") + lin("ar2", "#D5C09C", "#B59C73"),
    '''<rect x="10" y="17" width="44" height="36" rx="5" fill="url(#ar1)" stroke="#B49B72" stroke-width="1.2"/>
<rect x="8" y="12" width="48" height="10" rx="4" fill="url(#ar2)" stroke="#B49B72" stroke-width="1.1"/>
<rect x="29" y="12" width="6" height="41" fill="#3B7FCE"/>
<rect x="27.5" y="21" width="9" height="5" rx="1.5" fill="#E8F1FA"/>
<rect x="27.5" y="31" width="9" height="5" rx="1.5" fill="#E8F1FA"/>
<rect x="27.5" y="41" width="9" height="5" rx="1.5" fill="#E8F1FA"/>''')

ICONS["mines"] = wrap(
    lin("mi1", "#6C7F95", "#3D4C5F"),
    '''<path d="M20 13 V55" stroke="#B7C6D6" stroke-width="3.2" stroke-linecap="round"/>
<path d="M21 15 H49 L42.5 24.5 L49 34 H21 Z" fill="#E54848"/>
<path d="M21 15 H49 L45 20 H21 Z" fill="#F26A6A" opacity=".7"/>
<path d="M13 55 H35" stroke="url(#mi1)" stroke-width="4.2" stroke-linecap="round"/>''')

ICONS["2048"] = wrap(
    lin("g1", "#FFF3D8", "#ECD9B4"),
    '''<rect x="10" y="10" width="20" height="20" rx="4.5" fill="url(#g1)" stroke="#D9C39B" stroke-width="1"/>
<rect x="34" y="10" width="20" height="20" rx="4.5" fill="url(#g1)" stroke="#D9C39B" stroke-width="1"/>
<rect x="10" y="34" width="20" height="20" rx="4.5" fill="url(#g1)" stroke="#D9C39B" stroke-width="1"/>
<rect x="34" y="34" width="20" height="20" rx="4.5" fill="#F2AE32" stroke="#D99216" stroke-width="1"/>
<rect x="16" y="16" width="8" height="8" rx="2" fill="#C8AE82"/>
<rect x="40" y="16" width="8" height="8" rx="2" fill="#C8AE82"/>
<rect x="16" y="40" width="8" height="8" rx="2" fill="#C8AE82"/>
<rect x="40" y="40" width="8" height="8" rx="2" fill="#FFF1D2"/>''')

ICONS["timer"] = wrap(
    lin("tr1", "#FFFFFF", "#E8EFF7"),
    '''<rect x="28" y="5" width="8" height="7" rx="2" fill="#2E7CD5"/>
<rect x="16" y="10" width="9" height="5" rx="2" fill="#8699AD" transform="rotate(-38 20 12)"/>
<circle cx="32" cy="35" r="22" fill="url(#tr1)" stroke="#2E7CD5" stroke-width="3"/>
<path d="M32 35 V23" stroke="#32465E" stroke-width="2.8" stroke-linecap="round"/>
<path d="M32 35 L41 40" stroke="#2E7CD5" stroke-width="2.8" stroke-linecap="round"/>
<circle cx="32" cy="35" r="2.6" fill="#2E7CD5"/>''')

ICONS["game"] = wrap(
    lin("ga1", "#4B5F78", "#263447"),
    '''<path d="M16 22 C8 22 6 29 7 37 C8 45 11 50 16.5 50 C20 50 22 46 25 44 H39 C42 46 44 50 47.5 50 C53 50 56 45 57 37 C58 29 56 22 48 22 C42 22 38 27 32 27 C26 27 22 22 16 22 Z" fill="url(#ga1)" stroke="#667C96" stroke-width="1.2"/>
<path d="M19 30 V40 M14 35 H24" stroke="#DCE7F3" stroke-width="3" stroke-linecap="round"/>
<circle cx="44" cy="32" r="3" fill="#E85D5D"/>
<circle cx="49.5" cy="37" r="3" fill="#F0B13B"/>
<circle cx="38.5" cy="37" r="3" fill="#45C3E8"/>
<circle cx="44" cy="42" r="3" fill="#54C98A"/>''')

ICONS["gallery"] = wrap(
    lin("gl1", "#4EC3C9", "#1D879C") + lin("gl2", "#FFFFFF", "#E6EEF8"),
    '''<rect x="14" y="12" width="40" height="34" rx="5" fill="url(#gl2)" stroke="#B9C8D8" stroke-width="1.2" transform="rotate(-6 34 29)"/>
<rect x="11" y="19" width="42" height="34" rx="6" fill="url(#gl1)"/>
<circle cx="42" cy="29" r="4" fill="#FFE08A"/>
<path d="M15 49 L27 35 L35 44 L40 39 L50 49 Z" fill="#FFFFFF" opacity=".9"/>''')

ICONS["generic"] = wrap(
    lin("ge1", "#6286B5", "#2D4E7B"),
    '''<rect x="12" y="10" width="40" height="44" rx="6" fill="url(#ge1)" stroke="#9DB4D1" stroke-width="1.2"/>
<path d="M12 18 Q12 10 20 10 H44 Q52 10 52 18 V21 H12 Z" fill="#E8F0FA" opacity=".86"/>
<rect x="17" y="27" width="30" height="21" rx="3" fill="#EAF1F9" opacity=".92"/>
<rect x="21" y="31" width="10" height="3" rx="1.5" fill="#9EB3C9"/>
<rect x="21" y="37" width="22" height="2.4" rx="1.2" fill="#B7C7D7"/>
<rect x="21" y="42" width="16" height="2.4" rx="1.2" fill="#B7C7D7"/>
<circle cx="18" cy="15.5" r="1.5" fill="#7D93AC"/>
<circle cx="23" cy="15.5" r="1.5" fill="#7D93AC"/>
<circle cx="28" cy="15.5" r="1.5" fill="#7D93AC"/>''')

ICONS["volume"] = wrap("",
    '''<path d="M12 26 H21 L32 17 V47 L21 38 H12 Z" fill="#EAF2FA"/>
<path d="M38 25 A10.5 10.5 0 0 1 38 39" fill="none" stroke="#EAF2FA" stroke-width="3.6" stroke-linecap="round"/>
<path d="M44.5 18.5 A18.5 18.5 0 0 1 44.5 45.5" fill="none" stroke="#EAF2FA" stroke-width="3.6" stroke-linecap="round"/>''')


ICONS["chess"] = wrap(
    lin("ch1", "#F7FAFD", "#C7D5E5") + lin("ch2", "#8FA4BA", "#61758C"),
    '''<path d="M23 45 C17 39 15 31 19 24 C21 20 24 17 27 15 L25 11 H32 L35 15 C39 15 41 18 40 22 L44 23 L40 29 C39 34 36 37 35 42 L38 48 H26 Z" fill="url(#ch1)" stroke="#A7BACD" stroke-width="1.2" stroke-linejoin="round"/>
<ellipse cx="28.5" cy="23" rx="2.6" ry="2" fill="#4B5E74"/>
<rect x="18" y="48" width="28" height="4.5" rx="2.2" fill="url(#ch2)"/>
<rect x="15" y="52.5" width="34" height="5" rx="2.5" fill="url(#ch2)"/>''')
ICONS["minecraft"] = wrap(
    lin("mcTop", "#8FDB6D", "#57AE42") + lin("mcLeft", "#9B6539", "#6E4525") +
    lin("mcRight", "#BD7F4C", "#885830"),
    '''<path d="M32 8 L54 19 L32 30 L10 19 Z" fill="url(#mcTop)"/>
<path d="M10 19 L32 30 L32 55 L10 44 Z" fill="url(#mcLeft)"/>
<path d="M54 19 L32 30 L32 55 L54 44 Z" fill="url(#mcRight)"/>
<path d="M25 13 L29 11 L33 13 L29 15 Z" fill="#A6E783" opacity=".75"/>
<path d="M37 16 L41 14 L45 16 L41 18 Z" fill="#73C255" opacity=".8"/>
<path d="M20 20 L24 18 L28 20 L24 22 Z" fill="#6BBB4C" opacity=".55"/>
<path d="M31 22 L35 20 L39 22 L35 24 Z" fill="#4E9F35" opacity=".55"/>
<path d="M43 22 L46 20.5 L49 22 L46 23.5 Z" fill="#9BE07A" opacity=".55"/>
<path d="M10 19 L32 30 L32 37 L10 26 Z" fill="#60AF42"/>
<path d="M54 19 L32 30 L32 37 L54 26 Z" fill="#6DBE4B"/>
<path d="M12 27 L16 29 L16 35 L12 33 Z" fill="#4F9A35"/>
<path d="M22 32 L26 34 L26 39 L22 37 Z" fill="#4F9A35"/>
<path d="M48 33 L52 31 L52 36 L48 38 Z" fill="#5DAF41"/>
<path d="M38 34 L42 32 L42 37 L38 39 Z" fill="#63B446"/>
<path d="M13 34 L18 36.5 L18 41 L13 38.5 Z" fill="#7E502C" opacity=".7"/>
<path d="M20 42 L25 44.5 L25 49 L20 46.5 Z" fill="#A36C40" opacity=".55"/>
<path d="M11 41 L14 42.5 L14 46 L11 44.5 Z" fill="#9C6539" opacity=".5"/>
<path d="M25 48 L29 50 L29 54 L25 52 Z" fill="#754927" opacity=".65"/>
<path d="M49 36 L54 33.5 L54 38 L49 40.5 Z" fill="#946038" opacity=".65"/>
<path d="M43 43 L48 40.5 L48 45 L43 47.5 Z" fill="#A56D40" opacity=".5"/>
<path d="M50 46 L54 44 L54 48 L50 50 Z" fill="#734825" opacity=".65"/>
<path d="M36 47 L40 45 L40 49.5 L36 51.5 Z" fill="#A46C3F" opacity=".5"/>
<path d="M32 8 L54 19 L32 30 L10 19 Z" fill="none" stroke="#B4EC98" stroke-width=".8" opacity=".55"/>
<path d="M32 30 V55" stroke="#D7A26B" stroke-width=".8" opacity=".4"/>''')

# aliases for desktop file icons
ICONS["wallpaper"] = ICONS["photos"]
ICONS["network"] = ICONS["wifi"]
ICONS["locale"] = ICONS["charmap"]

for name, text in ICONS.items():
    (OUT / (name + ".svg")).write_text(text)
print("wrote", len(ICONS), "svg icons to", OUT)
