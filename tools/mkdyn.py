#!/usr/bin/env python3
"""Build the Freax dynamic-linking test set: ld.so, test DSOs and dyntest3."""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(os.path.expanduser("~"), ".local", "x86_64-elf", "bin")
CC = os.path.join(BIN, "x86_64-elf-gcc")
LD = os.path.join(BIN, "x86_64-elf-ld")

CFLAGS = [
    "-std=gnu11", "-ffreestanding", "-fno-stack-protector", "-mno-red-zone",
    "-mno-mmx", "-mno-sse", "-mno-sse2", "-O2",
    "-I" + os.path.join(ROOT, "include"),
    "-I" + os.path.join(ROOT, "include", "uapi"),
    "-I" + os.path.join(ROOT, "usr"),
]

LDFLAGS_DSO = ["-shared", "-z", "max-page-size=0x1000", "-z", "relro",
               "--hash-style=sysv"]

VERSION_MAPS = {
    "ver1": "VER_1 {\n    global: ver_api;\n    local: *;\n};\n",
    "ver2": "VER_2 {\n    global: ver_api;\n    local: *;\n};\n",
}


def run(cmd):
    subprocess.run(cmd, cwd=ROOT, check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)


def main(argv):
    out = argv[0] if argv else os.path.join(ROOT, "build", "dyn")
    os.makedirs(out, exist_ok=True)
    tmp = os.path.join(out, "obj")
    os.makedirs(tmp, exist_ok=True)

    def build(src, obj, extra):
        run([CC] + CFLAGS + extra + ["-c", os.path.join(ROOT, src),
                                     "-o", os.path.join(tmp, obj)])

    def dso(name, objs, extra=()):
        path = os.path.join(out, name)
        run([LD] + LDFLAGS_DSO + ["-soname", name, "-o", path] +
            [os.path.join(tmp, o) for o in objs] + list(extra))
        return path

    build("usr/lib/fxlibc.c", "fxlibc.o", ["-fno-pic"])
    build("usr/lib/fxlibc.c", "fxlibc_pic.o", ["-fPIC"])
    build("usr/ldso/ldstart.S", "ldstart.o", [])
    build("usr/ldso/ldso.c", "ldso.o", ["-fPIC"])
    build("usr/ldso/dynstart.S", "dynstart.o", [])
    build("usr/dyntest3.c", "dyntest3.o", ["-fno-pic"])
    build("usr/pietest.c", "pietest.o", ["-fPIC"])
    build("usr/ldsoaddr.c", "ldsoaddr.o", ["-fPIC"])

    lds = os.path.join(out, "ld.so")
    run([LD, "-pie", "-E", "-soname", "ld.so", "-Ttext-segment=0x8000000",
         "--hash-style=sysv", "--dynamic-linker=/lib/ld.so",
         "-e", "_user_start", "-o", lds,
         os.path.join(tmp, "ldstart.o"), os.path.join(tmp, "ldso.o"),
         os.path.join(tmp, "fxlibc_pic.o")])

    build("usr/dlib/base.c", "base.o", ["-fPIC", "-ftls-model=initial-exec"])
    dso("libbase.so", ["base.o"])

    build("usr/dlib/greet.c", "greet.o", ["-fPIC"])
    dso("libgreet.so", ["greet.o"], [os.path.join(out, "libbase.so")])

    build("usr/dlib/pie.c", "pie.o", ["-fPIC"])
    dso("libpie_a.so", ["pie.o"])
    dso("libpie_b.so", ["pie.o"])

    build("usr/dlib/relro.c", "relro.o", ["-fPIC"])
    dso("librelro.so", ["relro.o"])

    build("usr/dlib/tls.c", "tls.o", ["-fPIC", "-ftls-model=initial-exec"])
    dso("libtls.so", ["tls.o"])

    build("usr/dlib/badundef.c", "badundef.o", ["-fPIC"])
    dso("libbadundef.so", ["badundef.o"])

    build("usr/dlib/ver.c", "ver.o", ["-fPIC"])
    for tag in ("ver1", "ver2"):
        mp = os.path.join(tmp, tag + ".map")
        with open(mp, "w", encoding="ascii") as handle:
            handle.write(VERSION_MAPS[tag])
    run([LD] + LDFLAGS_DSO + ["-soname", "libver.so", "-o",
                              os.path.join(out, "libver_a.so"),
                              os.path.join(tmp, "ver.o"),
                              "--version-script=" + os.path.join(tmp, "ver1.map")])
    run([LD] + LDFLAGS_DSO + ["-soname", "libver.so", "-o",
                              os.path.join(out, "libver.so"),
                              os.path.join(tmp, "ver.o"),
                              "--version-script=" + os.path.join(tmp, "ver2.map")])
    build("usr/dlib/verreq.c", "verreq.o", ["-fPIC"])
    dso("libverreq.so", ["verreq.o"], [os.path.join(out, "libver_a.so")])

    build("usr/dlib/cyc1.c", "cyc1.o", ["-fPIC"])
    build("usr/dlib/cyc2.c", "cyc2.o", ["-fPIC"])
    dso("libcyc2.so", ["cyc2.o"])
    dso("libcyc1.so", ["cyc1.o"], [os.path.join(out, "libcyc2.so")])
    dso("libcyc2.so", ["cyc2.o"], [os.path.join(out, "libcyc1.so")])
    dso("libcyc1.so", ["cyc1.o"], [os.path.join(out, "libcyc2.so")])

    build("usr/dlib/fail.c", "fail.o", ["-fPIC"])
    dso("libfail.so", ["fail.o"], [os.path.join(out, "libcyc1.so")])

    build("usr/dlib/nested.c", "nested.o", ["-fPIC"])
    dso("libnested.so", ["nested.o"])

    pie_exe = os.path.join(out, "pietest")
    run([LD, "-pie", "-E", "--dynamic-linker=/lib/ld.so", "--hash-style=sysv",
         "-z", "max-page-size=0x1000", "-e", "_user_start", "-o", pie_exe,
         os.path.join(tmp, "dynstart.o"), os.path.join(tmp, "pietest.o"),
         os.path.join(tmp, "fxlibc_pic.o")])
    addr_exe = os.path.join(out, "ldsoaddr")
    run([LD, "-E", "--dynamic-linker=/lib/ld.so", "--hash-style=sysv",
         "-z", "max-page-size=0x1000", "-e", "_user_start", "-o", addr_exe,
         os.path.join(tmp, "dynstart.o"), os.path.join(tmp, "ldsoaddr.o"),
         os.path.join(tmp, "fxlibc.o"), "-L" + out, "-lbase"])
    exe = os.path.join(out, "dyntest3")
    run([LD, "-E", "--dynamic-linker=/lib/ld.so", "--hash-style=sysv",
         "-z", "max-page-size=0x1000", "-e", "_user_start", "-o", exe,
         os.path.join(tmp, "dynstart.o"), os.path.join(tmp, "dyntest3.o"),
         os.path.join(tmp, "fxlibc.o"), "-L" + out, "-lgreet", "-lbase"])

    build("usr/ldso-wip/dyntest.c", "dyntest.o", ["-fno-pic"])
    build("usr/ldso-wip/libmath.c", "libmath.o", ["-fPIC"])
    run([LD, "-shared", "-z", "max-page-size=0x1000", "-o",
         os.path.join(out, "libfxmath.so"), os.path.join(tmp, "libmath.o")])
    build("usr/start.S", "start.o", [])
    run([LD, "-e", "_user_start", "--dynamic-linker", "/lib/ld.so", "-o",
         os.path.join(out, "dyntest"), os.path.join(tmp, "start.o"),
         os.path.join(tmp, "dyntest.o"), os.path.join(tmp, "fxlibc.o"),
         "-L" + out, "-lfxmath"])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
