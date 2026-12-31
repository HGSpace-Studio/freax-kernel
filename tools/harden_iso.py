#!/usr/bin/env python3
"""Strip debug info from the UEFI kernel while preserving both El Torito paths.

The source ISO carries a BIOS El Torito image (/boot.img) whose stage1
descriptor stores absolute CD-sector LBAs for stage2, the kernel and the
initramfs.  Extracting and re-inserting the image changes its LBA, so the
descriptor is re-patched with tools/mkiso.py helpers after the hardened ISO is
written.  This keeps the BIOS and UEFI paths byte-for-byte functional.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STRIP = Path(os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-strip"))
sys.path.insert(0, str(ROOT / "tools"))
import mkiso  # noqa: E402


def run(cmd, cwd=None, env=None):
    subprocess.run(cmd, cwd=cwd, check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.PIPE, env=env)


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def extract(src, name, dest):
    run(["xorriso", "-osirrox", "on", "-indev", str(src),
         "-extract", "/" + name, str(dest)])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in", dest="src", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--sbom", required=True)
    args = ap.parse_args()
    src = Path(args.src)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix="freax-harden-"))
    try:
        esp = stage / mkiso.UEFI_BOOT_NAME
        extract(src, mkiso.UEFI_BOOT_NAME, esp)
        kern = stage / "freax.elf"
        run(["mcopy", "-o", "-i", str(esp), "::/freax/freax.elf", str(kern)])
        strip = str(STRIP) if STRIP.exists() else "strip"
        run([strip, "--strip-debug", str(kern)])
        run(["mcopy", "-o", "-i", str(esp), str(kern), "::/freax/freax.elf"])

        bios = stage / mkiso.BIOS_BOOT_NAME
        bios_present = False
        geometry = None
        try:
            extract(src, mkiso.BIOS_BOOT_NAME, bios)
            bios_present = True
            geometry = mkiso.read_bios_geometry(bios.read_bytes())
        except subprocess.CalledProcessError:
            print("harden_iso: source has no /boot.img, preserving UEFI only",
                  file=sys.stderr)
            if bios.exists():
                bios.unlink()

        stamp = int(mkiso.SOURCE_EPOCH)
        os.utime(stage, (stamp, stamp))
        for path in stage.iterdir():
            if path.is_file():
                os.utime(path, (stamp, stamp))

        if bios_present:
            mkiso.build_iso(stage, out)
            mkiso.patch_bios_boot(out, geometry)
            report = mkiso.check_entries(out)
        else:
            env = dict(os.environ)
            env["SOURCE_DATE_EPOCH"] = mkiso.SOURCE_EPOCH
            run(["xorriso", "-as", "mkisofs", "-o", str(out), "-V", "FREAX",
                 "-volset", "FREAX", "-publisher", "Freax", "-preparer", "Freax",
                 "-eltorito-platform", "efi", "-b", mkiso.UEFI_BOOT_NAME,
                 "-no-emul-boot", "-isohybrid-gpt-basdat", str(stage)], env=env)
            report = mkiso.eltorito_report(out)
    finally:
        shutil.rmtree(stage, ignore_errors=True)
    digest = sha(out)
    data = {
        "format": "FREAX-ISO-HARDENED-1",
        "source_iso": str(src),
        "source_sha256": sha(src),
        "output_iso": str(out),
        "output_sha256": digest,
        "output_size": out.stat().st_size,
        "boot": ("hybrid El Torito: BIOS (x86 no-emulation) + UEFI (EFI)"
                 if bios_present else "UEFI El Torito"),
        "bios_preserved": bios_present,
        "eltorito": report.splitlines()[:20],
        "hardening": ["kernel-strip-debug"],
        "not_claimed": "kernel/user debug symbols may remain; not tamper-proof",
    }
    Path(args.sbom).write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    print("hardened:", out, digest)
    return 0


if __name__ == "__main__":
    sys.exit(main())
