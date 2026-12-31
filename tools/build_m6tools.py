#!/usr/bin/env python3
import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CROSS = os.environ.get("CROSS", os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-"))
CC = CROSS + "gcc"
BUILD = ROOT / "build" / "m6tools"
TOOLS = ("as", "ld", "ar", "nm", "objdump", "strip", "fxfsck")
FLAGS = [
    "-std=gnu11", "-ffreestanding", "-fno-stack-protector", "-fno-pic",
    "-fno-pie", "-mno-red-zone", "-O2", "-w", "-I" + str(ROOT / "usr" / "lib"),
    "-I" + str(ROOT / "include"), "-I" + str(ROOT / "include" / "uapi"),
]


def run(cmd):
    subprocess.run(cmd, check=True, cwd=ROOT)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--outdir", default=str(BUILD))
    args = parser.parse_args()
    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    libc = outdir / "fxlibc.o"
    start = outdir / "start.o"
    run([CC] + FLAGS + ["-c", str(ROOT / "usr" / "lib" / "fxlibc.c"),
                        "-o", str(libc)])
    run([CC] + FLAGS + ["-c", str(ROOT / "usr" / "start.S"), "-o", str(start)])
    for tool in TOOLS:
        obj = outdir / (tool + ".o")
        elf = outdir / ("fx" + tool + ".elf")
        run([CC] + FLAGS + ["-c", str(ROOT / "usr" / "m6tools" / ("fx_" + tool + ".c")),
                            "-o", str(obj)])
        run([CC, "-nostdlib", "-no-pie", "-Wl,--build-id=none", "-T",
             str(ROOT / "usr" / "user.ld"), str(start), str(obj), str(libc),
             "-o", str(elf)])
        print("m6tool: %s" % elf)
    return 0


if __name__ == "__main__":
    sys.exit(main())
