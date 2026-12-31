#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXCLUDE_DIRS = {
    ".git", "build", "artifacts", "other", "__pycache__", ".cache", "workdirs",
    "include/generated", "bootloader/build", "node_modules",
}
EXCLUDE_FILES = {"freax.img", "README.md", "build.ninja", ".ninja_deps", ".ninja_log"}
DOC_PREFIXES = ("Documentation/", "tasks/", "assets/")


def excluded(rel):
    posix = rel.as_posix()
    if posix in EXCLUDE_FILES or posix.startswith(DOC_PREFIXES):
        return True
    parts = rel.parts
    for index in range(1, len(parts) + 1):
        if "/".join(parts[:index]) in EXCLUDE_DIRS:
            return True
    return False


def walk(root):
    for current, dirs, files in os.walk(root):
        base = Path(current)
        keep = []
        for name in sorted(dirs):
            rel = (base / name).relative_to(root)
            if not excluded(rel):
                keep.append(name)
        dirs[:] = keep
        for name in sorted(files):
            path = base / name
            rel = path.relative_to(root)
            if not excluded(rel):
                yield rel, path


def digest(root):
    total = hashlib.sha256()
    count = 0
    for rel, path in walk(root):
        total.update(rel.as_posix().encode("utf-8", "surrogateescape"))
        total.update(b"\0")
        if path.is_symlink():
            total.update(b"L")
            total.update(os.readlink(path).encode("utf-8", "surrogateescape"))
        else:
            total.update(b"F")
            with open(path, "rb") as handle:
                while True:
                    chunk = handle.read(1 << 20)
                    if not chunk:
                        break
                    total.update(chunk)
        total.update(b"\0")
        count += 1
    return total.hexdigest(), count


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(ROOT))
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--snapshot", default=os.environ.get("FREAX_SNAPSHOT_ID", ""))
    args = parser.parse_args()
    root = Path(args.root).resolve()
    value, count = digest(root)
    if args.json:
        print(json.dumps({
            "tree_sha256": value,
            "files": count,
            "snapshot": args.snapshot,
            "root": str(root),
        }, sort_keys=True))
    else:
        print(value)


if __name__ == "__main__":
    main()
