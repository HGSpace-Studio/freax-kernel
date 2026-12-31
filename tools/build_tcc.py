#!/usr/bin/env python3
import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CROSS = os.environ.get("CROSS", os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-"))
CC = CROSS + "gcc"
TCC = ROOT / "third_party" / "tcc-0.9.27"
PORT = ROOT / "compat" / "tcc-port"
BUILD = ROOT / "build" / "tcc"

FLAGS = [
    "-std=gnu11", "-ffreestanding", "-fno-stack-protector", "-fno-pic",
    "-fno-pie", "-mno-red-zone", "-O2", "-w", "-DONE_SOURCE=1",
    "-DTCC_TARGET_X86_64", "-DCONFIG_TCC_STATIC", "-DCONFIG_TCCBOOT",
    "-DFXLIB_NO_DL", "-I" + str(PORT / "include"), "-I" + str(PORT),
    "-I" + str(ROOT / "usr" / "lib"), "-I" + str(TCC),
    "-I" + str(ROOT / "include"), "-I" + str(ROOT / "include" / "uapi"),
]

PLAIN = [
    "-std=gnu11", "-ffreestanding", "-fno-stack-protector", "-fno-pic",
    "-fno-pie", "-mno-red-zone", "-O2", "-w",
    "-I" + str(ROOT / "usr" / "lib"), "-I" + str(ROOT / "include"),
    "-I" + str(ROOT / "include" / "uapi"),
]


def run(cmd):
    subprocess.run(cmd, check=True, cwd=ROOT)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default=str(ROOT / "build" / "bin-tcc.elf"))
    parser.add_argument("--start-out", default=str(ROOT / "build" / "tcc-start.o"))
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    tcc_o = BUILD / "tcc.o"
    runtime_o = BUILD / "runtime.o"
    user_o = BUILD / "tcc_user.o"
    libc_o = BUILD / "fxlibc.o"
    start_o = BUILD / "start.o"
    setjmp_o = BUILD / "setjmp.o"
    run([CC] + FLAGS + ["-Dmain=tcc_main", "-c", str(TCC / "tcc.c"),
                        "-o", str(tcc_o)])
    run([CC] + PLAIN + ["-I" + str(PORT / "include"), "-I" + str(PORT),
                        "-c", str(PORT / "runtime.c"), "-o", str(runtime_o)])
    run([CC] + PLAIN + ["-c", str(PORT / "tcc_user.c"), "-o", str(user_o)])
    run([CC] + PLAIN + ["-c", str(ROOT / "usr" / "lib" / "fxlibc.c"),
                        "-o", str(libc_o)])
    run([CC] + PLAIN + ["-c", str(ROOT / "usr" / "start.S"), "-o", str(start_o)])
    run([CC] + PLAIN + ["-c", str(PORT / "setjmp.S"), "-o", str(setjmp_o)])
    run([CC, "-nostdlib", "-no-pie", "-Wl,--build-id=none", "-T",
         str(ROOT / "usr" / "user.ld"), str(start_o), str(setjmp_o), str(user_o),
         str(tcc_o), str(runtime_o), str(libc_o), "-o", args.out])
    run([CC] + PLAIN + ["-c", str(ROOT / "usr" / "tcc_start.S"),
                        "-o", args.start_out])
    print("tcc: %s (%d bytes)" % (args.out, os.path.getsize(args.out)))
    print("tcc-start: %s" % args.start_out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
