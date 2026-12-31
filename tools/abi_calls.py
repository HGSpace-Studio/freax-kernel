#!/usr/bin/env python3
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "include" / "uapi" / "freax" / "syscall.h"
DISPATCH = ROOT / "arch" / "x86_64" / "kernel" / "syscall.c"


def parse_calls():
    text = HEADER.read_text()
    classes = {}
    for name, value in re.findall(r"#define\s+FX_CLASS_(\w+)\s+(0x[0-9a-fA-F]+|\d+)", text):
        classes[name] = int(value, 0)
    calls = []
    pattern = re.compile(
        r"#define\s+(FX_[a-z]\w*)\s+\(FX_CLASS_(\w+)\s*\+\s*"
        r"(0x[0-9a-fA-F]+|\d+)\)")
    for name, cls, off in pattern.findall(text):
        if cls not in classes:
            raise SystemExit("unknown class %s for %s" % (cls, name))
        number = classes[cls] + int(off, 0)
        calls.append({"name": name, "number": number, "class": cls,
                      "offset": int(off, 0)})
    return calls


def parse_dispatch(numbers, aliases):
    text = DISPATCH.read_text()
    used = set()
    for token in re.findall(r"case\s+(FX_[a-z]\w*|FREAX_SYS_\w+)\s*:", text):
        if token in aliases:
            token = aliases[token]
        if token in numbers:
            used.add(numbers[token])
    return used


def build():
    calls = parse_calls()
    number_by_name = {c["name"]: c["number"] for c in calls}
    text = HEADER.read_text()
    aliases = {"FREAX_SYS_" + key: "FX_" + key.lower()
               for key in re.findall(r"#define\s+FREAX_SYS_\w+\s+(FX_\w+)", text)}
    aliases = {}
    for key, target in re.findall(r"#define\s+(FREAX_SYS_\w+)\s+(FX_\w+)", text):
        aliases[key] = target
    dispatch = parse_dispatch(number_by_name, aliases)
    numbers = {}
    for call in calls:
        if call["number"] in numbers:
            raise SystemExit("duplicate FX number 0x%x: %s and %s" %
                             (call["number"], numbers[call["number"]], call["name"]))
        numbers[call["number"]] = call["name"]
    for call in calls:
        call["dispatch"] = call["number"] in dispatch
    calls.sort(key=lambda c: c["number"])
    head = HEADER.read_text()
    major = re.search(r"#define\s+FREAX_ABI_MAJOR\s+(\d+)", head)
    minor = re.search(r"#define\s+FREAX_ABI_MINOR\s+(\d+)", head)
    return {
        "abi": {"major": int(major.group(1)) if major else 1,
                "minor": int(minor.group(1)) if minor else 1},
        "count": len(calls),
        "dispatched": sum(1 for c in calls if c["dispatch"]),
        "calls": calls,
    }


def write_markdown(data, path):
    lines = ["# FX ABI v%d call table" % data["abi"]["minor"], "",
             "Generated from `include/uapi/freax/syscall.h`.", "",
             "Calls: %d, dispatched: %d." % (data["count"], data["dispatched"]), "",
             "| Number | Call | Class | Offset | Dispatch |", "|---:|---|---|---:|---|"]
    for call in data["calls"]:
        lines.append("| 0x%03x | `%s` | %s | 0x%x | %s |" % (
            call["number"], call["name"], call["class"], call["offset"],
            "yes" if call["dispatch"] else "no"))
    path.write_text("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", default="Documentation/abi/fx-abi-calls-v16.json")
    ap.add_argument("--markdown", default="Documentation/abi/fx-abi-calls-v16.md")
    ap.add_argument("--check")
    args = ap.parse_args()
    data = build()
    if args.check:
        frozen = json.loads(Path(args.check).read_text())
        old = {c["name"]: c for c in frozen.get("calls", [])}
        new = {c["name"]: c for c in data["calls"]}
        bad = [name for name, call in old.items()
               if name not in new or new[name]["number"] != call["number"]]
        if bad:
            print("abi_calls: renumbered or removed: %s" % ", ".join(sorted(bad)))
            return 1
        print("abi_calls: frozen OK (%d calls, %d new)" %
              (len(old), len(new) - len(old)))
        return 0
    out = Path(args.json)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    write_markdown(data, Path(args.markdown))
    print("abi_calls: %d calls, %d dispatched" % (data["count"], data["dispatched"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
