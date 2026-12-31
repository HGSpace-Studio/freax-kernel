#!/usr/bin/env python3
"""Build a raw USB image that boots both BIOS (INT 13h) and UEFI.

The BIOS path needs the kernel and initramfs at known LBAs above 1 MiB, while
the UEFI path wants the FAT32 ESP that tools/mkimage.py already put into
freax.img.  This tool copies freax.img, appends the newc initramfs directly
after it (LBA 524288, just past the end of the FAT partition) and re-patches
stage1's descriptor with that geometry.  stage1 still boots through INT 13h,
so BIOS USB mass storage works without ATA PIO; stage2.S moves both payloads
above 1 MiB with its protected-mode bounce copy.

The resulting image is a superset of freax.img: MBR + stage1/stage2 + kernel +
raw initramfs + the original FAT32 partition (BOOTX64.EFI, freax.elf and
freax.cfg).  Write it to a USB stick with dd; no ISO/hybrid tricks involved.
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
BASE = ROOT / "freax.img"
INITRD = BUILD / "initramfs.cpio"
SECTOR = 512
STAGE1_LBA = 1
STAGE1_SCAN = 3 * SECTOR
ALIGN = 1024 * 1024


def digest(path):
    value = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            value.update(chunk)
    return value.hexdigest()


def pad_up(value, unit):
    return (value + unit - 1) // unit * unit


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", default=str(BASE))
    ap.add_argument("--initrd", default=str(INITRD))
    ap.add_argument("--out", default=str(BUILD / "freax-usb.img"))
    ap.add_argument("--sbom", default=str(BUILD / "freax-usb.img.sbom.json"))
    args = ap.parse_args()
    base_path = Path(args.base)
    initrd_path = Path(args.initrd)
    if not base_path.is_file():
        raise SystemExit("missing base image: " + str(base_path))
    if not initrd_path.is_file():
        raise SystemExit("missing initramfs: " + str(initrd_path))

    base = base_path.read_bytes()
    if len(base) % SECTOR:
        raise SystemExit("base image is not sector aligned")
    initrd = initrd_path.read_bytes()

    # stage1 lives at LBA 1 and carries the FREX geometry descriptor; mkimage
    # already patched stage2/kernel geometry, we only add the raw initramfs.
    stage1_off = STAGE1_LBA * SECTOR
    stage1 = base[stage1_off:stage1_off + STAGE1_SCAN]
    magic = stage1.find(b"FREX")
    if magic < 0:
        raise SystemExit("stage1 descriptor not found at LBA %d" % STAGE1_LBA)
    fields = struct.unpack_from("<IIIIIII", stage1, magic + 4)
    (s1_lba, s2_lba, s2_sec, k_lba, k_sec, i_lba, i_sec) = fields
    if s1_lba != STAGE1_LBA or not s2_sec or not k_sec:
        raise SystemExit("stage1 descriptor is not complete: %r" % (fields,))

    initrd_lba = len(base) // SECTOR
    initrd_sec = pad_up(len(initrd), SECTOR) // SECTOR
    image_size = len(base) + pad_up(len(initrd), ALIGN)

    image = bytearray(image_size)
    image[:len(base)] = base
    image[len(base):len(base) + len(initrd)] = initrd

    struct.pack_into("<IIIIIII", image, stage1_off + magic + 4,
                     s1_lba, s2_lba, s2_sec, k_lba, k_sec,
                     initrd_lba, initrd_sec)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(bytes(image))

    data = {
        "format": "FREAX-USB-IMAGE-1",
        "image": str(out),
        "image_sha256": digest(out),
        "image_size": len(image),
        "source_image": str(base_path),
        "source_sha256": digest(base_path),
        "initramfs_sha256": digest(initrd_path),
        "boot": ("BIOS INT 13h (MBR + stage1/stage2, raw initramfs) + "
                 "UEFI (FAT32 ESP from freax.img)"),
        "layout": {
            "sector_size": SECTOR,
            "stage1_lba": s1_lba,
            "stage2_lba": s2_lba,
            "stage2_sectors": s2_sec,
            "kernel_lba": k_lba,
            "kernel_sectors": k_sec,
            "initrd_lba": initrd_lba,
            "initrd_sectors": initrd_sec,
            "initrd_bytes": len(initrd),
            "fat_partition_lba": struct.unpack_from("<I", base, 446 + 8)[0],
        },
        "not_claimed": ["physical USB write", "real-hardware BIOS USB boot"],
    }
    Path(args.sbom).write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    print("usb: %s (%d MiB sha256=%s)" % (out, len(image) >> 20, data["image_sha256"]))
    print("  bios: stage2 lba=%d/%d kernel lba=%d/%d initramfs lba=%d/%d (%d bytes)" %
          (s2_lba, s2_sec, k_lba, k_sec, initrd_lba, initrd_sec, len(initrd)))
    print("  uefi: FAT32 partition at lba %d from freax.img" %
          data["layout"]["fat_partition_lba"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
