#!/usr/bin/env python3
"""Build the hybrid Freax installation ISO (UEFI + BIOS El Torito).

Layout of the media:

  /efiboot.img   ESP image (UEFI El Torito entry, platform 0xEF)
  /boot.img      BIOS El Torito no-emulation boot image (platform 0x00):
                   sector 0        stage1_iso (<= 1024 bytes)
                   sectors 1..N    stage2 (padded to 2048-byte sectors)
                   sectors N+1..M  kernel (padded to 2048-byte sectors)
                   sectors M+1..   initramfs (padded to 2048-byte sectors)

CD-ROM INT 13h transfers whole 2048-byte sectors and cannot address memory
above 1 MiB, so the boot image carries everything the BIOS path needs at fixed
2048-byte offsets.  stage2 relocates kernel and initramfs above 1 MiB through a
64 KiB bounce buffer and a 32-bit protected-mode copy.  The stage1_iso
descriptor is patched after xorriso knows where boot.img landed; the patch is
deterministic, so the ISO stays reproducible.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
ESP = BUILD / "esp.img"
KERNEL_BIN = BUILD / "freax.bin"
INITRD = BUILD / "initramfs.cpio"
KEY = BUILD / "fxpkg_signing_key.pem"
BLBUILD = ROOT / "bootloader" / "build"
STAGE1_ISO_SRC = ROOT / "bootloader" / "arch" / "x86_64" / "bios" / "stage1_iso.S"
STAGE1_ISO_BIN = BLBUILD / "stage1_iso.bin"
SOURCE_EPOCH = "1767225600"

CD_SECTOR = 2048
# stage1_iso is loaded at 0x7C00 and stage2 is copied to 0x8000, so the stage1
# code+data must stay below that address.
STAGE1_ISO_MAX = 1024
BIOS_BOOT_NAME = "boot.img"
UEFI_BOOT_NAME = "efiboot.img"

BIOS_DESC_FIELDS = ("stage2_lba", "stage2_cd_sectors", "kernel_lba",
                    "kernel_cd_sectors", "kernel_512_sectors",
                    "initrd_lba", "initrd_cd_sectors")


def digest(path):
    value = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            value.update(chunk)
    return value.hexdigest()


def run(cmd, env=None):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                   env=env)


def sectors(count, unit):
    return (count + unit - 1) // unit


def build_stage1_iso():
    """Assemble stage1_iso.bin (the bootloader build also produces it)."""
    if STAGE1_ISO_BIN.is_file() and STAGE1_ISO_BIN.stat().st_mtime >= \
            STAGE1_ISO_SRC.stat().st_mtime:
        return STAGE1_ISO_BIN.read_bytes()
    run(["nasm", "-f", "bin", "-o", str(STAGE1_ISO_BIN), str(STAGE1_ISO_SRC)])
    return STAGE1_ISO_BIN.read_bytes()


def build_boot_image(stage):
    """Assemble stage1_iso + stage2 + kernel + initramfs into boot.img."""
    for path in (KERNEL_BIN, INITRD, BLBUILD / "stage2.bin"):
        if not path.is_file():
            raise SystemExit("missing " + str(path) + " (build the kernel image first)")
    stage1 = build_stage1_iso()
    stage2 = (BLBUILD / "stage2.bin").read_bytes()
    kernel = KERNEL_BIN.read_bytes()
    initramfs = INITRD.read_bytes()
    if len(stage1) > STAGE1_ISO_MAX:
        raise SystemExit("stage1_iso.bin too large: %d > %d (it would overlap the "
                         "stage2 load address 0x8000)" % (len(stage1), STAGE1_ISO_MAX))
    stage2_sectors = sectors(len(stage2), CD_SECTOR)
    kernel_sectors = sectors(len(kernel), CD_SECTOR)
    initrd_sectors = sectors(len(initramfs), CD_SECTOR)
    blob = bytearray(CD_SECTOR * (1 + stage2_sectors + kernel_sectors +
                                  initrd_sectors))
    blob[0:len(stage1)] = stage1
    stage2_off = CD_SECTOR
    blob[stage2_off:stage2_off + len(stage2)] = stage2
    kernel_off = stage2_off + stage2_sectors * CD_SECTOR
    blob[kernel_off:kernel_off + len(kernel)] = kernel
    initrd_off = kernel_off + kernel_sectors * CD_SECTOR
    blob[initrd_off:initrd_off + len(initramfs)] = initramfs
    (stage / BIOS_BOOT_NAME).write_bytes(bytes(blob))
    return {
        "stage1_iso_bytes": len(stage1),
        "stage2_bytes": len(stage2),
        "stage2_cd_sectors": stage2_sectors,
        "kernel_bytes": len(kernel),
        "kernel_cd_sectors": kernel_sectors,
        "kernel_512_sectors": sectors(len(kernel), 512),
        "initramfs_bytes": len(initramfs),
        "initrd_cd_sectors": initrd_sectors,
        "boot_image_cd_sectors": len(blob) // CD_SECTOR,
        "kernel_offset": kernel_off,
        "initrd_offset": initrd_off,
    }


def build_iso(stage, out):
    """Write the ISO with one BIOS and one UEFI El Torito entry."""
    env = dict(os.environ)
    env["SOURCE_DATE_EPOCH"] = SOURCE_EPOCH
    run(["xorriso", "-as", "mkisofs", "-o", str(out),
         "-V", "FREAX", "-volset", "FREAX", "-publisher", "Freax",
         "-preparer", "Freax",
         "-eltorito-platform", "x86",
         "-b", BIOS_BOOT_NAME, "-no-emul-boot", "-boot-load-size", "4",
         "-eltorito-alt-boot",
         "-eltorito-platform", "efi",
         "-b", UEFI_BOOT_NAME, "-no-emul-boot",
         "-isohybrid-gpt-basdat",
         str(stage)], env=env)


def iso_file_lba(iso, name):
    """Return the first data LBA of a file inside the written ISO image."""
    result = subprocess.run(["xorriso", "-indev", str(iso), "-find", "/" + name,
                             "-exec", "report_lba", "--"],
                            text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    pattern = re.compile(r"File data lba:.*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*'/(\S+)'")
    for line in result.stdout.splitlines():
        match = pattern.match(line.strip())
        if match and match.group(4) == name:
            return int(match.group(1))
    raise SystemExit("cannot locate /%s inside %s" % (name, iso))


def patch_bios_boot(iso, geometry):
    """Fill in the stage1_iso descriptor with the final on-disc geometry."""
    lba = iso_file_lba(iso, BIOS_BOOT_NAME)
    base = lba * CD_SECTOR
    stage2_lba = lba + 1
    kernel_lba = stage2_lba + geometry["stage2_cd_sectors"]
    initrd_lba = kernel_lba + geometry["kernel_cd_sectors"]
    with open(iso, "r+b") as handle:
        handle.seek(base)
        head = bytearray(handle.read(4096))
        magic = head.find(b"FREX")
        if magic < 0:
            raise SystemExit("stage1_iso: FREX descriptor not found")
        struct.pack_into("<IIIIIII", head, magic + 4,
                         stage2_lba, geometry["stage2_cd_sectors"],
                         kernel_lba, geometry["kernel_cd_sectors"],
                         geometry["kernel_512_sectors"],
                         initrd_lba, geometry["initrd_cd_sectors"])
        handle.seek(base)
        handle.write(head)
    return {"boot_image_lba": lba, "stage2_lba": stage2_lba,
            "kernel_lba": kernel_lba, "initrd_lba": initrd_lba}


def read_bios_geometry(boot_img):
    """Read the sector counts a boot.img descriptor already carries."""
    magic = boot_img.find(b"FREX")
    if magic < 0:
        raise SystemExit("boot.img: FREX descriptor not found")
    values = struct.unpack_from("<IIIIIII", boot_img, magic + 4)
    keys = ("stage2_lba", "stage2_cd_sectors", "kernel_lba", "kernel_cd_sectors",
            "kernel_512_sectors", "initrd_lba", "initrd_cd_sectors")
    return dict(zip(keys, values))


def stage_media(stage):
    if not ESP.is_file():
        raise SystemExit("missing " + str(ESP) + " (run tools/mkimage.py)")
    shutil.copy2(ESP, stage / UEFI_BOOT_NAME)
    geometry = build_boot_image(stage)
    stamp = int(SOURCE_EPOCH)
    for name in (UEFI_BOOT_NAME, BIOS_BOOT_NAME):
        os.utime(stage / name, (stamp, stamp))
    os.utime(stage, (stamp, stamp))
    return geometry


def assemble(out):
    """Build the complete hybrid ISO in one shot and return layout details."""
    if Path(out).exists():
        Path(out).unlink()
    stage = Path(tempfile.mkdtemp(prefix="freax-iso-"))
    try:
        geometry = stage_media(stage)
        build_iso(stage, out)
    finally:
        shutil.rmtree(stage, ignore_errors=True)
    layout = patch_bios_boot(out, geometry)
    geometry.update(layout)
    return geometry


def eltorito_report(iso):
    result = subprocess.run(["xorriso", "-indev", str(iso), "-report_el_torito", "plain"],
                            text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    return result.stdout


def check_entries(iso):
    report = eltorito_report(iso)
    entries = [line.strip() for line in report.splitlines()
               if line.startswith("El Torito boot img")]
    platforms = set()
    for line in entries:
        parts = line.split()
        if len(parts) > 6:
            platforms.add(parts[6])
    if {"BIOS", "UEFI"} - platforms:
        raise SystemExit("ISO is missing an El Torito boot entry: " + repr(entries))
    return report


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default=str(BUILD / "freax.iso"))
    parser.add_argument("--sbom", default=str(BUILD / "freax.iso.sbom.json"))
    args = parser.parse_args()
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    geometry = assemble(out)
    report = check_entries(out)
    packages = []
    for path in sorted((BUILD / "repo").glob("*.fxpkg")):
        packages.append({"name": path.name, "size": path.stat().st_size,
                         "sha256": digest(path)})
    data = {
        "format": "FREAX-ISO-SBOM-1",
        "created": datetime.now(timezone.utc).isoformat(),
        "release": "0.3.32",
        "abi": 1,
        "iso": str(out),
        "iso_sha256": digest(out),
        "iso_size": out.stat().st_size,
        "source_date_epoch": int(SOURCE_EPOCH),
        "esp_sha256": digest(ESP),
        "kernel_sha256": digest(KERNEL_BIN),
        "initramfs": {"path": str(INITRD), "size": INITRD.stat().st_size,
                      "sha256": digest(INITRD)},
        "boot": "hybrid El Torito: BIOS (x86 no-emulation) + UEFI (EFI)",
        "eltorito": report.splitlines()[:20],
        "bios_media": dict(geometry, image="/" + BIOS_BOOT_NAME),
        "packages": packages,
    }
    sbom = Path(args.sbom)
    sbom.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    if KEY.is_file():
        run(["openssl", "dgst", "-sha256", "-sign", str(KEY), "-out",
             str(sbom) + ".sig", str(sbom)])
    print("iso: %s (%d MiB sha256=%s)" % (out, out.stat().st_size >> 20,
                                          data["iso_sha256"]))
    print("  boot: BIOS El Torito /boot.img lba=%d (+%d stage2, +%d kernel, "
          "+%d initramfs of %d bytes) and UEFI /%s esp=%s" %
          (geometry["boot_image_lba"], geometry["stage2_lba"],
           geometry["kernel_lba"], geometry["initrd_lba"],
           geometry["initramfs_bytes"], UEFI_BOOT_NAME, digest(ESP)))
    print("  sbom: %s packages=%d" % (args.sbom, len(packages)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
