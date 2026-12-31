#!/usr/bin/env python3
import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ZLIB = ROOT / "third_party" / "zlib-1.3.1"
BUILD = ROOT / "build"
CC = os.environ.get("CROSS_CC", str(Path.home() / ".local/x86_64-elf/bin/x86_64-elf-gcc"))
AR = str(Path(CC).with_name("x86_64-elf-ar"))
CFLAGS = [
    "-std=gnu11", "-ffreestanding", "-fno-stack-protector", "-fno-pic",
    "-fno-pie", "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2",
    "-O2", "-I" + str(ROOT / "include"), "-I" + str(ROOT / "include/uapi"),
    "-I" + str(ROOT / "include/generated"), "-I" + str(ROOT / "usr"), "-I" + str(ROOT / "usr/lib"),
    "-I" + str(ZLIB), "-I" + str(ZLIB / "freax-shim"),
]
SOURCES = [
    "adler32.c", "compress.c", "crc32.c", "deflate.c", "gzclose.c",
    "gzlib.c", "gzread.c", "gzwrite.c", "infback.c", "inffast.c",
    "inflate.c", "inftrees.c", "trees.c", "uncompr.c", "zutil.c",
]


def run(cmd):
    subprocess.check_call(cmd, cwd=ROOT)


def main():
    out = BUILD / "bin-minigzip.elf"
    with tempfile.TemporaryDirectory(prefix="freax-zlib-") as tmp:
        objs = []
        for name in SOURCES:
            obj = Path(tmp) / (name + ".o")
            run([CC] + CFLAGS + ["-c", str(ZLIB / name), "-o", str(obj)])
            objs.append(str(obj))
        mg = Path(tmp) / "minigzip.o"
        run([CC] + CFLAGS + ["-Dmain=minigzip_main", "-c",
                             str(ZLIB / "test/minigzip.c"), "-o", str(mg)])
        objs.append(str(mg))
        wrap = Path(tmp) / "wrap.c"
        wrap.write_text(
            '#include "fxlibc.h"\n'
            'int minigzip_main(int argc, char **argv);\n'
            'void user_main(int argc, char **argv)\n'
            '{\n'
            '    exit(minigzip_main(argc, argv));\n'
            '}\n')
        wo = Path(tmp) / "wrap.o"
        run([CC] + CFLAGS + ["-c", str(wrap), "-o", str(wo)])
        objs.append(str(wo))
        for src in ("usr/start.S", "usr/lib/fxlibc.c"):
            obj = Path(tmp) / (Path(src).name + ".o")
            run([CC] + CFLAGS + ["-c", str(ROOT / src), "-o", str(obj)])
            objs.append(str(obj))
        run([CC, "-nostdlib", "-no-pie", "-Wl,--build-id=none",
             "-T", str(ROOT / "usr/user.ld")] + objs + ["-o", str(out)])
        libr = BUILD / "libz.a"
        run([AR, "rcs", str(libr)] + objs[:len(SOURCES)])
        print("minigzip", out)
        print("libz", libr)


if __name__ == "__main__":
    main()
