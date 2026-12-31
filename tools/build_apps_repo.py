#!/usr/bin/env python3
import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
REPO = BUILD / "repo-0.3.5-apps"
KEY = BUILD / "fxpkg_signing_key.pem"
LICENSE = BUILD / "freax-package-license.txt"
ZLIB = ROOT / "third_party" / "zlib-1.3.1"
LUA = ROOT / "third_party" / "lua-5.4.7"
FXPORT = ROOT / "compat" / "fxport" / "include"
CROSS = os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-gcc")
CROSS_AR = os.path.expanduser("~/.local/x86_64-elf/bin/x86_64-elf-ar")

APPS = ["cat", "chmod", "cp", "echo", "fastfetch", "fxbench", "fxedit",
        "fxgrep", "fxhex", "fxlogo", "fxmon", "fxpkg", "fxsum", "fxtar",
        "fxtree", "greet", "head", "hello", "ls", "mkdir", "mv", "rm",
        "stat", "tcc", "wc", "netup", "lan", "tlsget", "base64", "tee",
        "tr", "cut", "sort", "uniq", "rev", "nl", "mktemp", "which",
        "date", "uname", "uptime", "free", "yes", "tac", "df", "du",
        "tail", "touch", "ln", "readlink", "realpath", "hostname",
        "whoami", "nproc", "sync", "truncate", "cmp", "paste", "fold",
        "split", "comm", "logname", "tty", "clear", "find", "sed",
        "printf", "sleep", "expr", "test", "env", "xargs", "diff",
        "sha256sum", "strings", "hexdump", "expand", "unexpand", "join",
        "shuf", "fmt", "file", "printenv", "ps", "kill", "pgrep",
        "dd", "ping", "cksum", "wget", "dmesg", "install", "groups",
                 "arch", "pathchk", "tsort", "od", "xxd", "link", "unlink",
                 "factor", "sum", "base32", "timeout", "time", "column",
                 "md5sum", "sha1sum", "kilo", "snake", "game2048",
                 "tictactoe", "frdemo", "fx11demo", "fx11d", "fx11client", "x11d",
                 "aldemo", "overlay", "fdpdemo", "desktop", "nftest",
                 "rlimittest", "cgrouptest", "posixabi19",
                 "fxcalc", "fxnotes", "fxgallery", "fxsettings", "fxstore",
                 "fxstore_ui", "fxinstaller", "fxtheme", "fxview", "fxplayer",
                 "fxglcube", "fxpaint", "fxclock", "fxcharmap", "fxpdf",
                 "fxvk", "fxcalendar", "fxtodo", "fxtaskmgr", "fxoffice",
                 "fxbrowser", "fxmake", "oaldemo", "glfwdemo", "fxdevmgr",
        "fxsysinfo", "fxeventvwr", "fxdiskmgr", "fxservices", "fxbluetooth",
        "fxwifi", "wifitest", "fxpeople", "fxcontrol", "fxresmon",
        "fxweather", "fxsecurity"]
UTILS = ["true", "false", "pwd", "id", "basename", "dirname", "seq"]
LIBS = ["base", "fxmath", "greet", "tls", "ver", "verreq", "relro"]


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def ensure_license():
    if not LICENSE.is_file():
        LICENSE.write_text(
            "Freax Package License\n"
            "Copyright (c) 2026 Freax Team / HGSpace Studio\n"
            "This package is part of the Freax self-developed system. "
            "Redistribution is permitted only with the Freax distribution.\n")


def source_for(name):
    if name == "tcc":
        return ROOT / "third_party" / "tcc-0.9.27" / "tcc.c"
    if name == "kilo":
        return ROOT / "third_party" / "kilo" / "kilo.c"
    if name == "netup" or name == "lan":
        return ROOT / "usr" / "lib" / "netup_common.c"
    if name == "tlsget":
        return ROOT / "usr" / "tlsget.c"
    path = ROOT / "usr" / (name + ".c")
    return path if path.is_file() else None


def add(packages, name, kind, files, source, license_path, version="1.0.0"):
    data = {
        "format": "FREAX-PKG-MANIFEST-1",
        "name": name,
        "version": version,
        "kind": kind,
        "source": [str(source.relative_to(ROOT))] if source else [],
        "license": str(license_path.relative_to(ROOT)) if license_path else "",
        "files": [{"path": path, "sha256": sha(src)} for path, src in files],
    }
    man = BUILD / ("manifest-apps-" + name + ".json")
    man.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    all_files = files + [("share/PACKAGE.json", man),
                         ("share/LICENSE", license_path)]
    packages.append({"name": name, "version": version, "files": [
        {"path": path, "source": str(src),
         "mode": "0755" if path.startswith(("bin/", "lib/")) else "0644"}
        for path, src in all_files]})


def third_party_packages(packages):
    lua_lic = LUA / "doc" / "readme.html"
    flags = ["-std=gnu11", "-ffreestanding", "-fno-stack-protector",
             "-fno-pic", "-fno-pie", "-mno-red-zone", "-O2",
             "-I" + str(FXPORT), "-I" + str(ROOT / "usr" / "lib"),
             "-I" + str(ROOT / "include"), "-I" + str(ROOT / "usr"),
             "-I" + str(ROOT / "include" / "uapi"),
             "-I" + str(ROOT / "compat" / "pyport" / "include")]
    tp = ROOT / "third_party"
    groups = [
        ("lua", LUA / "src", lua_lic, ["-msse2", "-mno-mmx", "-DLUA_USE_C89"], False),
        ("zlib", ZLIB, ZLIB / "LICENSE", [], False),
        ("minizip", ZLIB / "contrib" / "minizip", ZLIB / "LICENSE", [], False),
        ("lz4", tp / "lz4", tp / "lz4" / "LICENSE", ["-I" + str(tp / "lz4")], True),
        ("zstd", tp / "zstd", tp / "zstd" / "LICENSE", ["-I" + str(tp / "zstd")], True),
        ("quickjs", tp / "quickjs", tp / "quickjs" / "LICENSE",
         ["-I" + str(tp / "quickjs"), "-DQUICKJS_LIBC"], True),
        ("brotli-common", tp / "brotli" / "common", tp / "brotli" / "LICENSE",
         ["-I" + str(tp / "brotli" / "include")], True),
        ("brotli-dec", tp / "brotli" / "dec", tp / "brotli" / "LICENSE",
         ["-I" + str(tp / "brotli" / "include")], True),
        ("brotli-enc", tp / "brotli" / "enc", tp / "brotli" / "LICENSE",
         ["-I" + str(tp / "brotli" / "include")], True),
        ("zopfli", tp / "zopfli", tp / "zopfli" / "COPYING",
         ["-I" + str(tp / "zopfli")], True),
        ("pycryptodome", tp / "pycryptodome",
         tp / "pycryptodome" / "LICENSE.rst",
         ["-DHAVE_STDINT_H", "-DHAVE_POSIX_MEMALIGN",
          "-I" + str(tp / "pycryptodome")], True),
    ]
    short = {"brotli-common": "br-common", "brotli-dec": "br-dec",
             "brotli-enc": "br-enc", "pycryptodome": "pyc", "quickjs": "qjs",
             "zopfli": "zop"}
    used = set()
    lua_objects = []
    for project, directory, license_path, extra, recursive in groups:
        outdir = BUILD / "tp" / project
        outdir.mkdir(parents=True, exist_ok=True)
        sources = directory.rglob("*.c") if recursive else directory.glob("*.c")
        for src in sorted(sources):
            if "/test/" in str(src) or src.stem.startswith("test_"):
                continue
            obj = outdir / (src.stem + ".o")
            result = subprocess.run([CROSS] + flags + extra +
                                    ["-c", str(src), "-o", str(obj)],
                                    stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL)
            files = [("share/third_party/" + project + "/" + src.name, src)]
            kind = "third-party-source"
            if result.returncode == 0:
                files.insert(0, ("lib/third_party/" + project + "/" +
                                 src.stem + ".o", obj))
                kind = "third-party-port"
                if project == "lua":
                    lua_objects.append(obj)
            stem = "".join(ch if ch.isalnum() or ch in ".-" else "-"
                           for ch in src.stem.lower())
            name = "tp-" + short.get(project, project) + "-" + stem
            if len(name) > 32:
                name = name[:27] + "-" + hashlib.sha1(
                    str(src).encode()).hexdigest()[:4]
            while name in used:
                name = name[:27] + "-" + hashlib.sha1(
                    (str(src) + name).encode()).hexdigest()[:4]
            used.add(name)
            add(packages, name, kind, files, src, license_path)
    if lua_objects:
        archive = BUILD / "liblua.a"
        subprocess.run([CROSS_AR, "rcs", str(archive)] +
                       [str(o) for o in lua_objects], check=True,
                       stdout=subprocess.DEVNULL)
        headers = []
        for name in ("lua.h", "luaconf.h", "lauxlib.h", "lualib.h"):
            headers.append(("include/" + name, LUA / "src" / name))
        add(packages, "lib-lua", "library",
            [("lib/liblua.a", archive)] + headers, LUA / "src" / "lapi.c",
            lua_lic)

def main():
    ensure_license()
    packages = []
    third_party_packages(packages)
    for name in APPS + UTILS:
        binary = BUILD / ("bin-" + name + ".elf")
        if not binary.is_file():
            continue
        if name == "fxbrowser":
            add(packages, "bin-wonder", "app", [("bin/wonder", binary)],
                ROOT / "usr" / "fxbrowser.c", LICENSE)
            continue
        add(packages, "bin-" + name, "app", [("bin/" + name, binary)],
            source_for(name),
            ROOT / "third_party" / "kilo" / "LICENSE" if name == "kilo" else
            ROOT / "third_party" / "tcc-0.9.27" / "COPYING"
            if name == "tcc" else LICENSE)
    minigzip = BUILD / "bin-minigzip.elf"
    if minigzip.is_file():
        add(packages, "bin-gzip", "app", [("bin/gzip", minigzip)],
            ZLIB / "test" / "minigzip.c", ZLIB / "LICENSE")
        add(packages, "lib-zlib", "library",
            [("lib/libz.a", BUILD / "libz.a"), ("include/zlib.h", ZLIB / "zlib.h"),
             ("include/zconf.h", ZLIB / "zconf.h")], ZLIB / "zlib.h",
            ZLIB / "LICENSE")
        add(packages, "src-zlib", "source",
            [("share/src/deflate.c", ZLIB / "deflate.c"),
             ("share/src/inflate.c", ZLIB / "inflate.c")], ZLIB / "zlib.h",
            ZLIB / "LICENSE")
    for lib in LIBS:
        so = BUILD / "dyn" / ("lib" + lib + ".so")
        src = ROOT / "usr" / "dlib" / (lib + ".c")
        if not so.is_file():
            continue
        add(packages, "lib-" + lib, "library", [("lib/lib" + lib + ".so", so)],
            src, LICENSE)
        if src.is_file():
            add(packages, "libsrc-" + lib, "library-source",
                [("share/src/" + src.name, src)], src, LICENSE)
    for mod in ("hellomod", "holdmod"):
        ko = BUILD / "modules" / (mod + ".ko")
        src = ROOT / "usr" / "mods" / (mod + ".c")
        if ko.is_file():
            add(packages, "mod-" + mod, "module",
                [("lib/modules/" + mod + ".ko", ko)], src, LICENSE)
    for name in APPS + UTILS:
        src = source_for(name)
        if src and src.is_file():
            add(packages, "src-" + name, "source",
                [("share/src/" + src.name, src)], src, LICENSE)
    for extra in ("usr/lib/fxlibc.c", "usr/lib/fxthread.c"):
        src = ROOT / extra
        if src.is_file():
            add(packages, "src-extra-" + src.stem, "source",
                [("share/src/" + src.name, src)], src, LICENSE)
    for header in sorted((ROOT / "include" / "freax").glob("*.h")):
        stem = header.name[:-2].replace("_", "-")[:24]
        add(packages, "hdr-" + stem, "header",
            [("include/freax/" + header.name, header)], header, LICENSE)
    for tool in ("as", "ld", "ar", "nm", "objdump", "strip", "fxfsck"):
        binary = BUILD / "m6tools" / ("fx" + tool + ".elf")
        if binary.is_file():
            add(packages, "tool-" + tool, "tool", [("bin/" + tool, binary)],
                ROOT / "tools" / "build_m6tools.py", LICENSE)
    spec = {"channel": "stable", "generated_at": "2026-12-15T11:30:00Z",
            "sequence": 21, "packages": packages}
    spec_path = BUILD / "fxpkg-apps.json"
    spec_path.write_text(json.dumps(spec, indent=2, sort_keys=True) + "\n")
    if REPO.is_dir():
        shutil.rmtree(REPO)
    subprocess.run(["python3", str(ROOT / "tools" / "fxrepo.py"), "build",
                    "--repo", str(REPO), "--spec", str(spec_path),
                    "--key", str(KEY)], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["python3", str(ROOT / "tools" / "fxrepo.py"), "manifest",
                    "--repo", str(REPO), "--out", str(REPO / "packages.tsv"),
                    "--format", "tsv"], check=True)
    subprocess.run(["python3", str(ROOT / "tools" / "fxrepo.py"), "sbom",
                    "--repo", str(REPO) + "=0.3.32-apps", "--out",
                    str(REPO / "sbom.json"), "--release", "0.3.32",
                    "--key", str(KEY)], check=True)
    print("repo", REPO, "packages", len(packages))


if __name__ == "__main__":
    main()

