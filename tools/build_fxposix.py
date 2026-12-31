#!/usr/bin/env python3
"""Build the FX POSIX runtime adapter object used by portable C ports."""
import argparse
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CROSS = os.environ.get("CROSS", os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-"))
CC = CROSS + "gcc"
LD = CROSS + "ld"
BUILD = ROOT / "build" / "fxposix"
MUSL_MATH = ROOT / "third_party" / "musl_math"

BASE_CFLAGS = [
    "-std=gnu11", "-ffreestanding", "-fno-stack-protector", "-fno-pic",
    "-fno-pie", "-mno-red-zone", "-O2",
    "-I" + str(ROOT / "compat" / "fxposix" / "include"),
    "-I" + str(ROOT / "usr" / "lib"),
    "-I" + str(ROOT / "usr"),
    "-I" + str(ROOT / "include"),
    "-I" + str(ROOT / "include" / "uapi"),
    "-I" + str(ROOT / "include" / "generated"),
]

CFLAGS = BASE_CFLAGS + ["-Wall", "-Wextra", "-Werror"]

# musl math sources (double precision plus internal helpers).  They are
# compiled as separate objects with -fno-builtin/-ffp-contract=off so the
# libm code is not rewritten into calls back into itself, then combined
# with the POSIX adapter and the fxthread (pthread) implementation into the
# single /data/fxposix.o object.
MATH_SOURCES = [
    "__cos.c", "__expo2.c", "__math_divzero.c", "__math_invalid.c",
    "__math_oflow.c", "__math_uflow.c", "__math_xflow.c", "__rem_pio2.c",
    "__rem_pio2_large.c", "__sin.c", "__tan.c", "acos.c", "acosh.c",
    "asin.c", "asinh.c", "atan.c", "atan2.c", "atanh.c", "cbrt.c",
    "ceil.c", "cos.c", "cosh.c", "exp.c", "exp_data.c", "expm1.c",
    "floor.c", "fmod.c", "hypot.c", "log.c", "log10.c", "log_data.c",
    "log1p.c", "log2.c", "log2_data.c", "pow.c", "pow_data.c", "round.c",
    "scalbn.c", "sin.c", "sinh.c", "tan.c", "tanh.c", "trunc.c",
]

# Upstream musl sources are not warning-clean under -Wall -Wextra -Werror.
MATH_CFLAGS = BASE_CFLAGS + [
    "-fno-builtin", "-ffp-contract=off", "-fno-math-errno",
    "-Dhidden=__attribute__((__visibility__(\"hidden\")))",
    "-I" + str(MUSL_MATH / "compat"),
]


def compile_math(objdir):
    objs = []
    for name in MATH_SOURCES:
        src = MUSL_MATH / name
        if not src.is_file():
            raise SystemExit("fxposix: missing musl math source %s" % src)
        obj = objdir / ("math_" + name[:-2] + ".o")
        subprocess.run([CC] + MATH_CFLAGS + ["-c", str(src), "-o", str(obj)],
                       check=True, cwd=ROOT)
        objs.append(str(obj))
    return objs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(BUILD / "fxposix.o"))
    args = ap.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    objdir = BUILD / "obj"
    objdir.mkdir(parents=True, exist_ok=True)
    core = objdir / "fxposix_core.o"
    mathc = objdir / "fxposix_math.o"
    threadc = objdir / "fxthread.o"
    subprocess.run([CC] + CFLAGS + ["-c", str(ROOT / "usr" / "lib" / "fxposix.c"),
                                    "-o", str(core)], check=True, cwd=ROOT)
    subprocess.run([CC] + CFLAGS + ["-c", str(ROOT / "usr" / "lib" / "fxposix_math.c"),
                                    "-o", str(mathc)], check=True, cwd=ROOT)
    subprocess.run([CC] + CFLAGS + ["-c", str(ROOT / "usr" / "lib" / "fxthread.c"),
                                    "-o", str(threadc)], check=True, cwd=ROOT)
    objs = compile_math(objdir)
    subprocess.run([LD, "-r", "-o", args.out, str(core), str(mathc), str(threadc)] + objs,
                   check=True, cwd=ROOT)
    print("fxposix: %s (%d bytes, %d math objects, fxthread)" %
          (args.out, os.path.getsize(args.out), len(objs)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
