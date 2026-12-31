#!/usr/bin/env python3
import argparse
import os
import sys

MAGIC = b"070701"
HEADER_SIZE = 110
TRAILER = "TRAILER!!!"

DEFAULT_MOTD = (
    "Welcome to Freax.\n"
    "This root filesystem was unpacked from a newc cpio initrd.\n"
    "Try: ls /etc, cat /etc/motd, echo hello > /tmp/note\n"
)
DEFAULT_VERSION = "0.3.5\n"


def pad4(blob):
    return blob + b"\0" * ((4 - len(blob) % 4) % 4)


def make_entry(name, mode, data, ino, nlink):
    name_bytes = name.encode("utf-8") + b"\0"
    fields = (
        ino,
        mode,
        0,
        0,
        nlink,
        0,
        len(data),
        0,
        0,
        0,
        0,
        len(name_bytes),
        0,
    )
    header = MAGIC + b"".join(b"%08X" % field for field in fields)
    if len(header) != HEADER_SIZE:
        raise RuntimeError("bad newc header size")
    return pad4(header + name_bytes) + pad4(data)


def build_archive(motd, version, extra, links=()):
    entries = []
    entries.append(("etc", 0o040755, b"", 1, 2))
    entries.append(("etc/motd", 0o100644, motd.encode("utf-8"), 2, 1))
    entries.append(("etc/version", 0o100644, version.encode("utf-8"), 3, 1))
    entries.append(("etc/timezone", 0o100644, b"8\n", 10, 1))
    entries.append(("etc/locale.conf", 0o100644, b"zh-CN\n", 12, 1))
    entries.append(("tmp", 0o040777, b"", 4, 2))
    entries.append(("bin", 0o040755, b"", 5, 2))
    entries.append(("app", 0o040755, b"", 14, 2))
    entries.append(("pkg", 0o040755, b"", 6, 2))
    entries.append(("mnt", 0o040755, b"", 7, 2))
    entries.append(("repo", 0o040755, b"", 8, 2))
    entries.append(("share", 0o040755, b"", 9, 2))
    entries.append(("share/fonts", 0o040755, b"", 11, 2))
    entries.append(("share/office", 0o040755, b"", 13, 2))
    ino = 6
    for name, path in extra:
        with open(path, "rb") as handle:
            payload = handle.read()
        entries.append((name, 0o100755, payload, ino, 1))
        ino += 1
    for name, target in links:
        entries.append((name, 0o120777, target.encode("utf-8"), ino, 1))
        ino += 1
    blob = b"".join(make_entry(*entry) for entry in entries)
    blob += make_entry(TRAILER, 0, b"", 0, 1)
    return blob


def type_char(mode):
    kind = mode & 0o170000
    if kind == 0o040000:
        return "d"
    if kind == 0o100000:
        return "-"
    return "?"


def list_archive(path, stream=sys.stdout):
    with open(path, "rb") as handle:
        data = handle.read()
    pos = 0
    count = 0
    while pos + HEADER_SIZE <= len(data):
        header = data[pos:pos + HEADER_SIZE]
        if header[:6] != MAGIC:
            raise SystemExit("bad newc magic at offset %d" % pos)
        mode = int(header[14:22], 16)
        size = int(header[54:62], 16)
        namesize = int(header[94:102], 16)
        name_start = pos + HEADER_SIZE
        name_end = name_start + namesize
        if namesize == 0 or name_end > len(data):
            raise SystemExit("bad newc name at offset %d" % pos)
        name = data[name_start:name_end - 1].decode("utf-8", "replace")
        data_start = (name_end + 3) & ~3
        next_pos = (data_start + size + 3) & ~3
        if next_pos > len(data):
            raise SystemExit("truncated newc entry %s" % name)
        if name == TRAILER:
            break
        print("%s %8d %s" % (type_char(mode), size, name), file=stream)
        count += 1
        pos = next_pos
    print("%d entries" % count, file=stream)


def main(argv):
    parser = argparse.ArgumentParser(description="build or list a newc cpio archive")
    parser.add_argument("-o", "--output", default="build/initramfs.cpio")
    parser.add_argument("--motd", default=DEFAULT_MOTD)
    parser.add_argument("--version-text", default=DEFAULT_VERSION)
    parser.add_argument("--bin", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("--link", action="append", default=[], metavar="NAME=TARGET")
    parser.add_argument("--list", nargs="?", const="", default=None, metavar="ARCHIVE")
    args = parser.parse_args(argv)

    if args.list:
        list_archive(args.list)
        return 0

    extra = []
    for spec in args.bin:
        name, _, path = spec.partition("=")
        if not path:
            raise SystemExit("--bin expects NAME=PATH")
        extra.append((name, path))
    links = []
    for spec in args.link:
        name, _, target = spec.partition("=")
        if not name or not target:
            raise SystemExit("--link expects NAME=TARGET")
        links.append((name, target))
    blob = build_archive(args.motd, args.version_text, extra, links)
    parent = os.path.dirname(os.path.abspath(args.output))
    os.makedirs(parent, exist_ok=True)
    with open(args.output, "wb") as handle:
        handle.write(blob)
    print("initramfs: %s (%d bytes)" % (args.output, len(blob)))
    if args.list is not None:
        list_archive(args.output)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))