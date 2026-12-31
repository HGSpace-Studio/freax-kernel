#!/usr/bin/env python3
import argparse
import json
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
UAPI = ROOT / "include" / "uapi" / "freax"

DEFINE_RE = re.compile(r"^\s*#define\s+((?:FX|FREAX)_[A-Za-z0-9_]+)\s+(.+?)\s*$", re.M)
STRUCT_RE = re.compile(
    r"^\s*struct\s+([A-Za-z_][A-Za-z0-9_]*)\s*\{(.*?)\}\s*"
    r"(?:__attribute__\s*\(\(.*?\)\)\s*)?;",
    re.M | re.S,
)
FIELD_RE = re.compile(
    r"^\s*(?:struct\s+\S+\s+|(?:unsigned\s+|signed\s+)?"
    r"[A-Za-z_][A-Za-z0-9_]*\s+)+"
    r"([A-Za-z_][A-Za-z0-9_]*)(?:\s*\[[^\]]*\])?\s*;",
    re.M,
)


def clean_expr(expr):
    expr = re.sub(r"/\*.*?\*/", "", expr)
    expr = re.sub(r"//.*", "", expr)
    expr = re.sub(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", expr)
    return expr.strip()


def evaluate(defines):
    values = {}
    pending = dict(defines)
    for _ in range(12):
        progress = False
        for name in list(pending):
            expr = clean_expr(pending[name])
            replaced = expr
            for other, value in sorted(values.items(), key=lambda item: -len(item[0])):
                replaced = re.sub(r"\b%s\b" % re.escape(other), str(value), replaced)
            try:
                value = int(eval(replaced, {"__builtins__": {}}, {}))
            except Exception:
                continue
            values[name] = value
            del pending[name]
            progress = True
        if not progress:
            break
    return values


def collect_defines():
    defines = {}
    for path in sorted(UAPI.glob("*.h")):
        text = path.read_text(errors="replace")
        for name, expr in DEFINE_RE.findall(text):
            if name.endswith("_H"):
                continue
            defines[name] = expr
    return defines


def collect_structs():
    chunks = []
    for path in sorted(UAPI.glob("*.h")):
        chunks.append(path.read_text(errors="replace"))
    text = "\n".join(chunks)
    structs = {}
    for match in STRUCT_RE.finditer(text):
        name, body = match.group(1), match.group(2)
        fields = [field for field in FIELD_RE.findall(body) if field not in ("__attribute__",)]
        structs[name] = fields
    return structs


def probe_structs(structs):
    lines = [
        "#include <stdio.h>",
        "#include <stddef.h>",
        '#include "freax/syscall.h"',
        '#include "freax/filter.h"',
        '#include "freax/module_signature.h"',
        "int main(void) {",
    ]
    for name, fields in sorted(structs.items()):
        lines.append('printf("S\\t%s\\t%%zu\\n", sizeof(struct %s));' % (name, name))
        for field in fields:
            lines.append('printf("F\\t%s\\t%s\\t%%zu\\n", offsetof(struct %s, %s));' %
                         (name, field, name, field))
    lines.append("return 0;")
    lines.append("}")
    source = "\n".join(lines) + "\n"
    with tempfile.TemporaryDirectory(prefix="freax-abi-") as temp:
        c_path = Path(temp) / "probe.c"
        binary = Path(temp) / "probe"
        c_path.write_text(source)
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                        "-I", str(ROOT / "include" / "uapi"),
                        str(c_path), "-o", str(binary)], check=True)
        result = subprocess.check_output([str(binary)], text=True)
    layouts = {}
    for line in result.splitlines():
        parts = line.split("\t")
        if parts[0] == "S":
            layouts.setdefault(parts[1], {"size": int(parts[2]), "fields": []})
        elif parts[0] == "F":
            layouts.setdefault(parts[1], {"size": 0, "fields": []})
            layouts[parts[1]]["fields"].append({"name": parts[2], "offset": int(parts[3])})
    return layouts


def markdown(document):
    lines = [
        "# FX ABI v%d reference" % document["abi"]["minor"],
        "",
        "Generated from `include/uapi/freax/*.h` by `tools/abi_snapshot.py`.",
        "",
        "ABI major %d, minor %d." % (document["abi"]["major"], document["abi"]["minor"]),
        "",
        "## Constants",
        "",
        "| Name | Value |",
        "|---|---:|",
    ]
    for name, value in sorted(document["constants"].items()):
        lines.append("| `%s` | `0x%x` (%d) |" % (name, value, value))
    lines.extend(["", "## Structures", ""])
    for name, layout in sorted(document["structs"].items()):
        lines.append("### `struct %s`" % name)
        lines.append("")
        lines.append("Size: %d bytes." % layout["size"])
        lines.append("")
        lines.append("| Offset | Field |")
        lines.append("|---:|---|")
        for field in layout["fields"]:
            lines.append("| %d | `%s` |" % (field["offset"], field["name"]))
        lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out")
    parser.add_argument("--markdown")
    parser.add_argument("--check")
    args = parser.parse_args()
    constants = evaluate(collect_defines())
    document = {
        "abi": {"major": constants.get("FREAX_ABI_MAJOR", 1),
                "minor": constants.get("FREAX_ABI_MINOR", 1)},
        "constants": constants,
        "structs": probe_structs(collect_structs()),
        "sources": [str(path.relative_to(ROOT)) for path in sorted(UAPI.glob("*.h"))],
    }
    text = json.dumps(document, indent=2, sort_keys=True) + "\n"
    if args.check:
        frozen = Path(args.check).read_text()
        if json.loads(frozen) != document:
            raise SystemExit("ABI mismatch against " + args.check)
        print("abi: PASS " + args.check)
        return
    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(text)
    if args.markdown:
        Path(args.markdown).parent.mkdir(parents=True, exist_ok=True)
        Path(args.markdown).write_text(markdown(document))
    if not args.out and not args.markdown:
        print(text, end="")


if __name__ == "__main__":
    main()
