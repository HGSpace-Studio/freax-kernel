#!/usr/bin/env python3
import gzip
import io
import struct
import shutil
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "artifacts" / "fxlow" / "fixtures"
WORK = ROOT / "build" / "fxlow-fixtures"


def run(cmd, **kw):
    subprocess.run(cmd, check=True, **kw)


def fat_image():
    img = OUT / "fat32.img"
    if img.exists():
        img.unlink()
    with open(img, "wb") as f:
        f.truncate(64 * 1024 * 1024)
    run(["mkfs.fat", "-F", "32", "-n", "FXFAT", str(img)])
    run(["mmd", "-i", str(img), "::/DIR", "::/DIR/SUB", "::/EMPTY"])
    text = WORK / "hello.txt"
    text.write_text("hello fat32\n", encoding="ascii")
    run(["mcopy", "-i", str(img), str(text), "::/HELLO.TXT"])
    run(["mcopy", "-i", str(img), str(text),
         "::/a very long filename with spaces.txt"])
    run(["mcopy", "-i", str(img), str(text), "::/DIR/nested.txt"])
    run(["mcopy", "-i", str(img), str(text), "::/DIR/SUB/deep.bin"])
    big = WORK / "big.bin"
    with open(big, "wb") as f:
        for i in range(300 * 1024):
            f.write(bytes([(i * 37 + 11) & 0xFF]))
    run(["mcopy", "-i", str(img), str(big), "::/BIG.BIN"])
    run(["mcopy", "-i", str(img), str(big), "::/DIR/SUB/BIG2.BIN"])
    return img


def iso_image():
    src = WORK / "isoroot"
    if src.exists():
        shutil.rmtree(src)
    (src / "DOCS" / "NEST").mkdir(parents=True)
    (src / "EMPTYDIR").mkdir()
    (src / "hello.txt").write_text("hello iso9660\n", encoding="ascii")
    (src / "DOCS" / "readme.txt").write_text("rock ridge name\n", encoding="ascii")
    (src / "DOCS" / "NEST" / "deep file.txt").write_text("nested iso file\n",
                                                        encoding="ascii")
    with open(src / "payload.bin", "wb") as f:
        for i in range(200 * 1024):
            f.write(bytes([(i * 17 + 3) & 0xFF]))
    img = OUT / "iso9660.img"
    if img.exists():
        img.unlink()
    run(["xorriso", "-as", "mkisofs", "-R", "-J", "-V", "FXISO",
         "-o", str(img), str(src)], stdout=subprocess.DEVNULL)
    return img


def ext4_image():
    src = WORK / "ext4root"
    if src.exists():
        shutil.rmtree(src)
    (src / "dir").mkdir(parents=True)
    (src / "file.txt").write_text("hello ext4\n", encoding="ascii")
    (src / "dir" / "nested.txt").write_text("nested ext4\n", encoding="ascii")
    img = OUT / "ext4.img"
    if img.exists():
        img.unlink()
    with open(img, "wb") as f:
        f.truncate(64 * 1024 * 1024)
    run(["mkfs.ext4", "-q", "-b", "1024", "-O", "^64bit,^metadata_csum,^has_journal",
         "-d", str(src), str(img)])
    return img


def fat_geometry(data):
    bps = struct.unpack_from("<H", data, 11)[0]
    spc = data[13]
    rsv = struct.unpack_from("<H", data, 14)[0]
    nf = data[16]
    fsz = struct.unpack_from("<H", data, 22)[0]
    if fsz == 0:
        fsz = struct.unpack_from("<I", data, 36)[0]
    root = struct.unpack_from("<I", data, 44)[0]
    data_start = rsv + nf * fsz
    return bps, spc, rsv, nf, fsz, root, data_start


def fat_find(data, short):
    bps, spc, rsv, nf, fsz, root, data_start = fat_geometry(data)
    off = (data_start + (root - 2) * spc) * bps
    for i in range(64):
        ent = off + i * 32
        if ent + 32 > len(data):
            break
        if data[ent] == 0:
            break
        if data[ent] == 0xE5 or data[ent + 11] == 0x0F:
            continue
        name = bytes(data[ent:ent + 11]).decode("ascii", "replace")
        if name == short:
            cluster = (struct.unpack_from("<H", data, ent + 20)[0] << 16) | \
                      struct.unpack_from("<H", data, ent + 26)[0]
            return ent, cluster, rsv, nf, fsz, bps
    raise RuntimeError("entry not found: " + short)


def corrupt_images(fat):
    data = bytearray(fat.read_bytes())
    ent, cluster, rsv, nf, fsz, bps = fat_find(data, "HELLO   TXT")
    bad = bytearray(data)
    struct.pack_into("<H", bad, ent + 20, 0x0FFF)
    struct.pack_into("<H", bad, ent + 26, 0xFFF0)
    (OUT / "badcluster.img").write_bytes(bad)
    ent, cluster, rsv, nf, fsz, bps = fat_find(data, "BIG     BIN")
    loop = bytearray(data)
    for i in range(nf):
        off = (rsv + i * fsz) * bps + cluster * 4
        struct.pack_into("<I", loop, off, cluster)
    (OUT / "loop.img").write_bytes(loop)
    (OUT / "badbpb.img").write_bytes(b"\x00" * (1024 * 1024))
    badiso = bytearray((OUT / "iso9660.img").read_bytes())
    badiso[16 * 2048 + 1] = ord("X")
    (OUT / "badiso.img").write_bytes(badiso)


def format_fixtures():
    ar = bytearray(b"!<arch>\n")
    for name, payload in (("a.txt", b"hello ar\n"), ("b.bin", b"\x01\x02\x03\x04")):
        header = ("%-16s%-12s%-6s%-6s%-8s%-10s`\n" % (
            name, "0", "0", "0", "100644", str(len(payload)))).encode("ascii")
        ar += header + payload
        if len(payload) & 1:
            ar += b"\n"
    (OUT / "test.ar").write_bytes(ar)
    gz = io.BytesIO()
    with gzip.GzipFile(filename="fxlow.txt", mode="wb", fileobj=gz, mtime=0) as g:
        g.write(b"hello gzip\n" * 100)
    (OUT / "test.gz").write_bytes(gz.getvalue())
    payload = b"hello gzip\n" * 100
    stored = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=stored, mtime=0,
                       compresslevel=0) as g:
        g.write(payload)
    (OUT / "test_stored.gz").write_bytes(stored.getvalue())
    co = zlib.compressobj(6, zlib.DEFLATED, -15, 8, zlib.Z_FIXED)
    raw = co.compress(payload) + co.flush()
    fixed = b"\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\xff" + raw
    fixed += struct.pack("<II", zlib.crc32(payload) & 0xFFFFFFFF,
                         len(payload) & 0xFFFFFFFF)
    (OUT / "test_fixed.gz").write_bytes(fixed)
    dyn_payload = b"the quick brown fox jumps over the lazy dog. " * 600
    dyn = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=dyn, mtime=0,
                       compresslevel=9) as g:
        g.write(dyn_payload)
    (OUT / "test_dynamic.gz").write_bytes(dyn.getvalue())
    width, height = 4, 3
    row = (width * 3 + 3) & ~3
    pixels = bytes([(x * 40) & 0xFF for x in range(row * height)])
    bmp = struct.pack("<2sIHHI", b"BM", 14 + 40 + len(pixels), 0, 0, 54)
    bmp += struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24, 0,
                       len(pixels), 2835, 2835, 0, 0)
    bmp += pixels
    (OUT / "test.bmp").write_bytes(bmp)

    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + \
            struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", 8, 8, 8, 2, 0, 0, 0)
    raw = b"".join(b"\x00" + bytes([i * 3 & 0xFF]) * 24 for i in range(8))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + \
        chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
    (OUT / "test.png").write_bytes(png)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    WORK.mkdir(parents=True, exist_ok=True)
    fat = fat_image()
    iso = iso_image()
    ext4 = ext4_image()
    corrupt_images(fat)
    format_fixtures()
    print(fat)
    print(iso)
    print(ext4)
    return 0


if __name__ == "__main__":
    sys.exit(main())