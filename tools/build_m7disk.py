#!/usr/bin/env python3
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default=str(BUILD / "m7disk.ext2"))
    args = parser.parse_args()
    fs = BUILD / "m7fs.ext4"
    stage = BUILD / "m7fs-stage"
    disk = BUILD / "m7disk-stage"
    shutil.rmtree(stage, ignore_errors=True)
    shutil.rmtree(disk, ignore_errors=True)
    (stage / "etc").mkdir(parents=True)
    (stage / "share").mkdir()
    (stage / "etc" / "freax-release").write_text("M7 fsck fixture\n")
    (stage / "share" / "hello.txt").write_text("hello fsck\n")
    subprocess.run(["mke2fs", "-q", "-F", "-t", "ext4", "-b", "1024",
                    "-d", str(stage), str(fs), "8192"], check=True)
    disk.mkdir()
    shutil.copy2(fs, disk / "m7fs.ext4")
    subprocess.run(["mke2fs", "-q", "-F", "-t", "ext2", "-b", "1024",
                    "-d", str(disk), args.out, "16384"], check=True)
    print("m7disk: %s" % args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
