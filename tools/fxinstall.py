#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
BASE = ROOT / "freax.img"
BASE_SIZE = 256 * 1024 * 1024
ROOT_START = 524288
ROOT_SECTORS = 262144
SECTOR = 512
FAT_OFFSET = 2048 * SECTOR
IMAGE_SIZE = (ROOT_START + ROOT_SECTORS) * SECTOR
KEY = BUILD / "fxpkg_signing_key.pem"


def digest(path):
    value = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            value.update(chunk)
    return value.hexdigest()


def run(cmd):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def write_file(root, name, data, mode=0o644):
    path = Path(root, name)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data if isinstance(data, bytes) else data.encode())
    os.chmod(path, mode)


def stage_root(root=None):
    root = Path(root or tempfile.mkdtemp(prefix="freax-install-root-"))
    write_file(root, "etc/freax-release",
               "Freax 0.3.32\nFX ABI 1\ninstalled-root=ext4\n")
    write_file(root, "etc/hostname", "freax\n")
    write_file(root, "etc/passwd",
               "root:x:0:0:root:/root:/bin/sh\n"
               "freax:x:1000:1000:Freax User:/home/freax:/bin/sh\n")
    write_file(root, "etc/group", "root:x:0:\nfreax:x:1000:\n")
    write_file(root, "etc/network.conf",
               "interface=eth0\naddress=dhcp\nipv6=off\n")
    write_file(root, "etc/fxpkg/repo.conf",
               "repo=/repo\nchannel=stable\narch=x86_64-fx\nabi=1\n")
    write_file(root, "etc/motd", "Welcome to Freax installed root\n")
    write_file(root, "var/lib/fxpkg/installed", "")
    for directory in ("bin", "sbin", "lib", "share", "home/freax", "root", "tmp",
                      "var/tmp", "proc", "sys", "dev", "mnt", "opt", "srv", "run"):
        Path(root, directory).mkdir(parents=True, exist_ok=True)
    for source, target in (("bin-hello.elf", "bin/fxinit"),
                           ("bin-fsh.elf", "bin/sh"),
                           ("bin-fxpkg.elf", "bin/fxpkg2"),
                           ("bin-ls.elf", "bin/ls"),
                           ("bin-cat.elf", "bin/cat")):
        src = BUILD / source
        if src.is_file():
            shutil.copy2(src, Path(root, target))
    repo = BUILD / "repo"
    if repo.is_dir():
        for entry in sorted(repo.iterdir()):
            if entry.is_file():
                write_file(root, "repo/" + entry.name, entry.read_bytes())
    return root


def build_rootfs(root, out):
    image = BUILD / "root.ext4"
    if image.exists():
        image.unlink()
    run(["mke2fs", "-q", "-F", "-t", "ext4", "-b", "1024", "-I", "256",
         "-O", "^64bit,^metadata_csum,^extent", "-L", "FREAX-ROOT", "-d", str(root),
         str(image), str(ROOT_SECTORS // 2)])
    with open(out, "r+b") as handle:
        handle.seek(ROOT_START * SECTOR)
        handle.write(image.read_bytes())
    return image



def patch_boot_config(image):
    cfg = BUILD / "freax-install.cfg"
    target = str(image) + "@@" + str(FAT_OFFSET)
    subprocess.run(["mcopy", "-o", "-i", target, "::/freax/freax.cfg", str(cfg)],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    text = cfg.read_text()
    text = text.replace("kernel /freax/freax.elf ",
                        "kernel /freax/freax.elf init=/mnt/bin/sh ", 1)
    cfg.write_text(text)
    subprocess.run(["mcopy", "-o", "-i", target, str(cfg), "::/freax/freax.cfg"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)


def write_mbr(out):
    with open(out, "r+b") as handle:
        handle.seek(0)
        mbr = bytearray(handle.read(512))
        if mbr[510:512] != b"\x55\xaa":
            raise RuntimeError("base image has no MBR signature")
        entry = struct.pack("<B3sB3sII", 0, b"\x00\x02\x00", 0x83, b"\x00\x00\x00",
                            ROOT_START, ROOT_SECTORS)
        mbr[446 + 16:446 + 32] = entry
        handle.seek(0)
        handle.write(mbr)


def manifest(root, image, out):
    files = []
    for path in sorted(Path(root).rglob("*")):
        if path.is_file():
            files.append({"path": "/" + str(path.relative_to(root)),
                          "mode": stat.S_IMODE(path.stat().st_mode),
                          "size": path.stat().st_size,
                          "sha256": digest(path)})
    packages = []
    for path in sorted((BUILD / "repo").glob("*.fxpkg")):
        packages.append({"name": path.name, "size": path.stat().st_size,
                         "sha256": digest(path)})
    data = {
        "format": "FREAX-SBOM-1",
        "created": datetime.now(timezone.utc).isoformat(),
        "release": "0.3.32",
        "abi": 1,
        "image": str(image),
        "image_sha256": digest(image),
        "image_size": image.stat().st_size,
        "partition": {"table": "MBR", "root_lba": ROOT_START,
                      "root_sectors": ROOT_SECTORS, "fs": "ext4"},
        "files": files,
        "packages": packages,
    }
    text = json.dumps(data, indent=2, sort_keys=True) + "\n"
    out.write_text(text)
    if KEY.is_file():
        run(["openssl", "dgst", "-sha256", "-sign", str(KEY),
             "-out", str(out) + ".sig", str(out)])
    return data


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default=str(BUILD / "freax-install.img"))
    parser.add_argument("--sbom", default=str(BUILD / "freax-install.sbom.json"))
    parser.add_argument("--root", default=None)
    args = parser.parse_args()
    if not BASE.is_file():
        raise SystemExit("missing base image: " + str(BASE))
    root = Path(args.root) if args.root else stage_root()
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    if out.exists():
        out.unlink()
    with open(out, "wb") as handle:
        handle.truncate(IMAGE_SIZE)
    with open(out, "r+b") as dst, open(BASE, "rb") as src:
        remaining = BASE_SIZE
        while remaining:
            chunk = src.read(min(1 << 20, remaining))
            if not chunk:
                break
            dst.write(chunk)
            remaining -= len(chunk)
    write_mbr(out)
    patch_boot_config(out)
    root_image = build_rootfs(root, out)
    info = manifest(root, out, Path(args.sbom))
    print("installer: %s (%d MiB)" % (out, out.stat().st_size >> 20))
    print("  root: %s at LBA %d sectors=%d ext4" %
          (root_image, ROOT_START, ROOT_SECTORS))
    print("  sbom: %s files=%d packages=%d" %
          (args.sbom, len(info["files"]), len(info["packages"])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
