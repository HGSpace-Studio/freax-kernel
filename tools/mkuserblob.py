#!/usr/bin/env python3
"""Build the embedded user program and print it as a C array."""
import argparse
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_BIN = os.path.join(os.path.expanduser("~"), ".local", "x86_64-elf", "bin")
DEFAULT_CC = os.path.join(DEFAULT_BIN, "x86_64-elf-gcc")
DEFAULT_OBJCOPY = os.path.join(DEFAULT_BIN, "x86_64-elf-objcopy")

CFLAGS = [
    "-std=gnu11",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-pic",
    "-fno-pie",
    "-mno-red-zone",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-O2",
    "-I" + os.path.join(ROOT, "include"),
    "-I" + os.path.join(ROOT, "usr"),
    "-I" + os.path.join(ROOT, "usr", "lib"),
    "-I" + os.path.join(ROOT, "include", "uapi"),
    "-I" + os.path.join(ROOT, "compat", "tcc-port", "include"),
    "-I" + os.path.join(ROOT, "third_party", "zlib-1.3.1"),
    "-I" + os.path.join(ROOT, "include", "generated"),
    "-I" + os.path.join(ROOT, "third_party", "wonder", "libwapcaplet", "include"),
    "-I" + os.path.join(ROOT, "third_party", "wonder", "libparserutils", "include"),
    "-I" + os.path.join(ROOT, "third_party", "wonder", "libhubbub", "include"),
]


def run(cmd):
    subprocess.check_call(cmd, cwd=ROOT)


def build(cc, objcopy, ldscript, sources, workdir, fmt, use_float=False,
          use_posix=False):
    objects = []
    flags = list(CFLAGS)
    if use_posix:
        flags.insert(flags.index("-I" + os.path.join(ROOT, "compat",
                                                      "tcc-port", "include")),
                     "-I" + os.path.join(ROOT, "compat", "fxposix",
                                        "include"))
    if use_float:
        for bad in ("-mno-sse", "-mno-sse2", "-mno-mmx"):
            if bad in flags:
                flags.remove(bad)
        flags += ["-msse2", "-mfpmath=sse"]
    for source in sources:
        sflags = list(flags)
        if "stb_image" in source or "audio_mp3" in source or "audio_flac" in source or "audio_ogg" in source or "audio_wav" in source or "pl_mpeg" in source:
            for bad in ("-mno-sse", "-mno-sse2", "-mno-mmx"):
                if bad in sflags:
                    sflags.remove(bad)
            sflags += ["-msse2", "-mfpmath=sse", "-Wno-error", "-Wno-unused-function",
                       "-Wno-sign-compare", "-Wno-unused-but-set-variable"]
        if "third_party/wonder/" in source:
            sflags += [
                "-DWITHOUT_ICONV_FILTER",
                "-Wno-error",
                "-I" + os.path.join(ROOT, "third_party", "wonder",
                                    "libparserutils", "src"),
                "-I" + os.path.join(ROOT, "third_party", "wonder",
                                    "libhubbub", "src"),
            ]
        obj = os.path.join(workdir, "%04d_%s.o" %
                           (len(objects), os.path.basename(source)))
        run([cc] + sflags + ["-c", os.path.join(ROOT, source), "-o", obj])
        objects.append(obj)
    elf = os.path.join(workdir, "user.elf")
    run([cc, "-nostdlib", "-no-pie", "-Wl,--build-id=none", "-T", os.path.join(ROOT, ldscript)]
        + objects + ["-o", elf])
    if fmt == "elf":
        with open(elf, "rb") as handle:
            return handle.read()
    binary = os.path.join(workdir, "user.bin")
    run([objcopy, "-O", "binary", elf, binary])
    with open(binary, "rb") as handle:
        return handle.read()


def emit(name, data, out):
    out.write("static const unsigned char %s[] = {\n" % name)
    for start in range(0, len(data), 8):
        chunk = data[start:start + 8]
        body = "".join("0x%02x, " % byte for byte in chunk).rstrip()
        out.write("    %s\n" % body)
    out.write("};\n")


def main(argv):
    parser = argparse.ArgumentParser(prog="mkuserblob.py")
    parser.add_argument("--cc", default=os.environ.get("CROSS_CC", DEFAULT_CC))
    parser.add_argument("--objcopy", default=os.environ.get("CROSS_OBJCOPY", DEFAULT_OBJCOPY))
    parser.add_argument("--ldscript", default="usr/user.ld")
    parser.add_argument("--name", default="freax_user_hello")
    parser.add_argument("--out", default="-")
    parser.add_argument("--format", default="elf", choices=("bin", "elf"))
    parser.add_argument("--carray", action="store_true")
    parser.add_argument("--float", action="store_true")
    parser.add_argument("--posix", action="store_true")
    parser.add_argument("sources", nargs="*", default=["usr/start.S", "usr/hello.c"])
    args = parser.parse_args(argv)

    with tempfile.TemporaryDirectory() as workdir:
        data = build(args.cc, args.objcopy, args.ldscript, args.sources, workdir,
                     args.format, args.float, args.posix)
    if args.format == "bin" and len(data) > 4096:
        print("mkuserblob: image is %d bytes, exceeds one page" % len(data), file=sys.stderr)
        return 1
    if args.format == "elf" and not args.carray and args.out != "-":
        with open(args.out, "wb") as handle:
            handle.write(data)
        return 0
    if args.out == "-":
        emit(args.name, data, sys.stdout)
    else:
        with open(args.out, "w", encoding="ascii") as handle:
            emit(args.name, data, handle)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
