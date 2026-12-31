#!/usr/bin/env python3
import hashlib
import json
import os
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
REPO = BUILD / "repo-0.1.7-200"
KEY = BUILD / "fxpkg_signing_key.pem"
LICENSE = BUILD / "freax-package-license.txt"
TCC_LICENSE = ROOT / "third_party" / "tcc-0.9.27" / "COPYING"

APPS = ["cat", "chmod", "cp", "echo", "fastfetch", "fxbench", "fxedit",
        "fxgrep", "fxhex", "fxlogo", "fxmon", "fxpkg", "fxtar", "fxtree",
        "greet", "head", "hello", "ls", "mkdir", "mv", "rm", "sdkhello",
        "stat", "tcc", "wc"]
UTILS = ["true", "false", "pwd", "id", "basename", "dirname", "seq",
         "printf", "sleep", "expr", "test", "env", "xargs", "diff",
         "sha256sum", "strings", "hexdump", "expand", "unexpand", "join",
        "shuf", "fmt", "file", "printenv", "ps", "kill", "pgrep",
        "dd", "ping", "cksum", "wget", "dmesg", "install", "groups",
                 "arch", "pathchk", "tsort", "od", "xxd", "link", "unlink",
                 "factor", "sum", "base32", "timeout", "time", "column",
                 "md5sum", "sha1sum", "kilo", "snake", "game2048",
                 "tictactoe", "frdemo", "fx11demo", "aldemo", "overlay"]
TOOLS = ["as", "ld", "ar", "nm", "objdump", "strip", "fxfsck"]
LIBS = ["libbase", "libfxmath", "libgreet", "libtls", "libver", "libver_a",
        "libverreq", "libpie_a", "librelro", "libnested", "libcyc1", "libcyc2"]
HEADERS = sorted(p.name for p in (ROOT / "include" / "freax").glob("*.h"))


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def ensure_license():
    if not LICENSE.is_file():
        LICENSE.write_text(
            "Freax Package License\n"
            "Copyright (c) 2026 Freax Team / HGSpace Studio\n"
            "This package is part of the Freax self-developed system. "
            "Redistribution is permitted only with the Freax distribution.\n")


def source_for(name, kind):
    if name == "tcc":
        return ROOT / "third_party" / "tcc-0.9.27" / "tcc.c"
    if name == "sdkhello":
        return ROOT / "sdk" / "examples" / "hello.c"
    if kind == "tool":
        return ROOT / "tools" / "build_m6tools.py"
    if kind == "lib":
        return ROOT / "usr" / "dlib" / (name[3:] + ".c")
    if kind == "module":
        return ROOT / "usr" / "mods" / (name + ".c")
    p = ROOT / "usr" / (name + ".c")
    return p if p.is_file() else None


def manifest(name, version, kind, files, source, license_path):
    data = {
        "format": "FREAX-PKG-MANIFEST-1",
        "name": name,
        "version": version,
        "kind": kind,
        "source": [str(source.relative_to(ROOT))] if source else [],
        "license": str(license_path.relative_to(ROOT)) if license_path else "",
        "files": [{"path": path, "sha256": sha(src)} for path, src in files],
    }
    path = BUILD / ("manifest-" + name + ".json")
    path.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    return path


def add(packages, name, kind, files, source, license_path, version="1.0.0"):
    man = manifest(name, version, kind, files, source, license_path)
    files = files + [("share/PACKAGE.json", man),
                     ("share/LICENSE", license_path)]
    if source and source.is_file() and source.suffix in (".c", ".S", ".h", ".py"):
        files.append(("share/src/" + source.name, source))
    packages.append({"name": name, "version": version, "files": [
        {"path": p, "source": str(s), "mode": "0755" if p.startswith("bin/") or
         p.startswith("lib/") and p.endswith(".so") else "0644"}
        for p, s in files]})


def main():
    ensure_license()
    packages = []
    for name in sorted(p.name[4:-4] for p in BUILD.glob("bin-*.elf")):
        binary = BUILD / ("bin-" + name + ".elf")
        if not binary.is_file():
            continue
        src = source_for(name, "app")
        lic = TCC_LICENSE if name == "tcc" else LICENSE
        add(packages, "bin-" + name, "app", [("bin/" + name, binary)], src, lic)
    for tool in TOOLS:
        binary = BUILD / "m6tools" / ("fx" + tool + ".elf")
        if binary.is_file():
            add(packages, "tool-" + tool, "tool", [("bin/" + tool, binary)],
                source_for(tool, "tool"), LICENSE)
    source_names = APPS + UTILS + TOOLS + ["hellomod"]
    for name in dict.fromkeys(source_names):
        src = source_for(name, "module" if name == "hellomod" else "app")
        if src and src.is_file():
            add(packages, "src-" + name, "source", [], src,
                TCC_LICENSE if name == "tcc" else LICENSE)
    for header in HEADERS:
        src = ROOT / "include" / "freax" / header
        stem = header[:-2].replace("_", "-")
        add(packages, "hdr-" + stem[:24], "header",
            [("include/freax/" + header, src)], src, LICENSE)
    for lib in LIBS:
        so = BUILD / "dyn" / (lib + ".so")
        src = ROOT / "usr" / "dlib" / (lib[3:] + ".c")
        if not so.is_file():
            continue
        add(packages, "lib-" + lib[3:], "library", [("lib/" + lib + ".so", so)],
            src if src.is_file() else None, LICENSE)
        if src.is_file():
            add(packages, "libsrc-" + lib[3:], "library-source",
                [("share/src/" + src.name, src)], src, LICENSE)
    for mod in ("hellomod", "holdmod"):
        ko = BUILD / "modules" / (mod + ".ko")
        src = ROOT / "usr" / "mods" / (mod + ".c")
        if ko.is_file():
            add(packages, "mod-" + mod, "module",
                [("lib/modules/" + mod + ".ko", ko)], src if src.is_file() else None,
                LICENSE)
    extras = ("usr/lib/fxlibc.c", "usr/lib/fxthread.c", "usr/brktest.c",
              "usr/aslrtest.c", "usr/captest.c", "usr/dyntest3.c",
              "usr/filtertest.c", "usr/fputest.c", "usr/fxhw.c",
              "usr/iotest.c", "usr/jobtest.c", "usr/ldsoaddr.c")
    names = {pkg["name"] for pkg in packages}
    for extra in extras:
        src = ROOT / extra
        if src.is_file() and "src-extra-" + src.stem not in names:
            add(packages, "src-extra-" + src.stem, "source",
                [("share/src/" + src.name, src)], src, LICENSE)
            names.add("src-extra-" + src.stem)
    for src in sorted((ROOT / "usr").glob("*.c")):
        if len(packages) >= 200:
            break
        name = "src-more-" + src.stem
        if name in names:
            continue
        add(packages, name, "source", [("share/src/" + src.name, src)],
            src, LICENSE)
        names.add(name)
    assert len(packages) == 200, len(packages)
    spec = {"channel": "stable", "generated_at": "2026-11-25T00:00:00Z",
            "sequence": 1, "packages": packages}
    (ROOT / "artifacts" / "0.1.7").mkdir(parents=True, exist_ok=True)
    spec_path = BUILD / "fxpkg-0.1.7-200.json"
    spec_path.write_text(json.dumps(spec, indent=2, sort_keys=True) + "\n")
    if REPO.is_dir():
        shutil.rmtree(REPO)
    subprocess = __import__("subprocess")
    subprocess.run(["python3", str(ROOT / "tools" / "fxrepo.py"), "build",
                    "--repo", str(REPO), "--spec", str(spec_path),
                    "--key", str(KEY)], check=True,
                   stdout=subprocess.DEVNULL)
    subprocess.run(["python3", str(ROOT / "tools" / "fxrepo.py"), "manifest",
                    "--repo", str(REPO), "--out", str(REPO / "packages.tsv"),
                    "--format", "tsv"], check=True)
    subprocess.run(["python3", str(ROOT / "tools" / "fxrepo.py"), "sbom",
                    "--repo", str(REPO) + "=0.1.7-200", "--out",
                    str(ROOT / "artifacts" / "0.1.7" / "ecosystem-200.sbom.json"),
                    "--release", "0.1.7-rc", "--key", str(KEY)], check=True)
    print("repo", REPO, "packages", len(packages))


if __name__ == "__main__":
    main()
