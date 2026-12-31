#!/usr/bin/env python3
import gzip
import os
import struct
import sys

OUT = os.path.join("include", "freax", "generated", "font8x16.h")
WIDTH = 8
HEIGHT = 16
FIRST = 0x20
LAST = 0x7E

CANDIDATES = (
    "/usr/share/kbd/consolefonts/ter-v16b.psf.gz",
    "/usr/share/kbd/consolefonts/ter-u16b.psf.gz",
    "/usr/share/kbd/consolefonts/ter-v16n.psf.gz",
    "/usr/share/kbd/consolefonts/ter-u16n.psf.gz",
    "/usr/share/kbd/consolefonts/latarcyrheb-sun16.psfu.gz",
    "/usr/share/kbd/consolefonts/LatGrkCyr-8x16.psfu.gz",
    "/usr/share/kbd/consolefonts/eurlatgr.psfu.gz",
    "/usr/share/consolefonts/ter-v16n.psf.gz",
    "/usr/share/consolefonts/latarcyrheb-sun16.psfu.gz",
    "/usr/lib/kbd/consolefonts/latarcyrheb-sun16.psfu.gz",
)


def read_font(path):
    with open(path, "rb") as handle:
        raw = handle.read()
    if raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    return raw


def parse_psf1(raw):
    count = 512 if (raw[2] & 0x01) else 256
    height = raw[3]
    glyphs = []
    off = 4
    for _ in range(count):
        glyphs.append(raw[off:off + height])
        off += height
    table = {}
    if raw[2] & 0x02:
        index = 0
        while index < len(glyphs) and off + 1 < len(raw):
            seq = []
            while off + 1 < len(raw):
                cp = raw[off] | (raw[off + 1] << 8)
                off += 2
                if cp == 0xFFFF:
                    break
                seq.append(cp)
            for cp in seq:
                table.setdefault(cp, index)
            index += 1
    return glyphs, height, table


def parse_psf2(raw):
    _, magic, hdr, flags, length, charsize, height, width = struct.unpack(
        "<IIIIIIHH", raw[4:32])
    if hdr < 32 or magic != 0x864AB572:
        raise ValueError("bad psf2 header")
    glyphs = []
    off = hdr
    for _ in range(length):
        glyphs.append(raw[off:off + charsize])
        off += charsize
    table = {}
    if flags & 0x01:
        index = 0
        while index < length and off < len(raw):
            seq = []
            while off < len(raw) and raw[off] != 0xFF:
                byte = raw[off]
                off += 1
                if byte < 0x80:
                    cp = byte
                elif byte < 0xE0:
                    cp = ((byte & 0x1F) << 6) | (raw[off] & 0x3F)
                    off += 1
                elif byte < 0xF0:
                    cp = ((byte & 0x0F) << 12) | ((raw[off] & 0x3F) << 6)
                    off += 1
                    cp |= raw[off] & 0x3F
                    off += 1
                else:
                    cp = ((byte & 0x07) << 18) | ((raw[off] & 0x3F) << 12)
                    off += 1
                    cp |= (raw[off] & 0x3F) << 6
                    off += 1
                    cp |= raw[off] & 0x3F
                    off += 1
                seq.append(cp)
            off += 1
            for cp in seq:
                table.setdefault(cp, index)
            index += 1
    return glyphs, height, width, table


def load(path):
    raw = read_font(path)
    if raw[:2] == b"\x36\x04":
        glyphs, height, table = parse_psf1(raw)
        return glyphs, height, WIDTH, table, "psf1"
    if raw[:4] == b"\x72\xb5\x4a\x86":
        glyphs, height, width, table = parse_psf2(raw)
        return glyphs, height, width, table, "psf2"
    raise ValueError("unsupported font format: %s" % path)


def pick():
    env = os.environ.get("FREAX_FONT")
    if env:
        return env
    fallback = None
    for path in CANDIDATES:
        if os.path.exists(path):
            try:
                _, height, width, _, _ = load(path)
            except Exception:
                continue
            if width == WIDTH and height == HEIGHT:
                return path
            fallback = path
    if fallback:
        return fallback
    raise SystemExit("no host console font found")


def render(path):
    glyphs, height, width, table, kind = load(path)
    if width != WIDTH or height != HEIGHT:
        raise SystemExit("font %s is %dx%d, need %dx%d" %
                         (path, width, height, WIDTH, HEIGHT))
    rows = []
    missing = []
    for code in range(FIRST, LAST + 1):
        index = table.get(code)
        if index is None:
            index = code - FIRST
            if index >= len(glyphs):
                missing.append(code)
                rows.append([0x00] * HEIGHT)
                continue
            missing.append(code)
        data = glyphs[index]
        rows.append(list(data[:HEIGHT]))
    return rows, missing, kind


def emit(rows, source, kind):
    lines = []
    lines.append("#ifndef FREAX_FONT8X16_H")
    lines.append("#define FREAX_FONT8X16_H")
    lines.append("")
    lines.append("#include <freax/types.h>")
    lines.append("")
    lines.append("#define FONT8X16_FIRST %d" % FIRST)
    lines.append("#define FONT8X16_LAST %d" % LAST)
    lines.append("#define FONT8X16_WIDTH %d" % WIDTH)
    lines.append("#define FONT8X16_HEIGHT %d" % HEIGHT)
    lines.append("")
    lines.append("static const u8 font8x16[%d][%d] = {" % (LAST - FIRST + 1, HEIGHT))
    for code, row in zip(range(FIRST, LAST + 1), rows):
        body = ", ".join("0x%02x" % value for value in row)
        lines.append("    {%s}," % body)
    lines.append("};")
    lines.append("")
    lines.append("#endif")
    lines.append("")
    text = "\n".join(lines)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w") as handle:
        handle.write(text)
    print("font8x16: %s (%s, %d glyphs)" % (OUT, kind, LAST - FIRST + 1))


def main():
    path = pick()
    rows, missing, kind = render(path)
    if missing:
        print("warning: %d unmapped codes: %s" %
              (len(missing), " ".join("0x%02x" % c for c in missing[:16])))
    emit(rows, path, kind)


if __name__ == "__main__":
    main()
