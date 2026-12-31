#!/usr/bin/env python3
import argparse
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ("usr", "tests")


def dispatch_names():
    text = (ROOT / "arch/x86_64/kernel/syscall.c").read_text()
    names = set(re.findall(r"case\s+([A-Z][A-Za-z0-9_]+)\s*:", text))
    header = (ROOT / "include/uapi/freax/syscall.h").read_text()
    for alias, target in re.findall(r"#define\s+(FREAX_SYS_[A-Za-z0-9_]+)\s+(FX_[A-Za-z0-9_]+)",
                                    header):
        if alias in names:
            names.add(target)
    return {name for name in names if name.startswith("FX_")}


def collect():
    texts = []
    for base in SRC:
        for path in (ROOT / base).rglob("*"):
            if path.suffix not in (".c", ".h", ".py", ".S"):
                continue
            try:
                texts.append((path.relative_to(ROOT).as_posix(),
                              path.read_text(errors="ignore")))
            except OSError:
                continue
    return texts


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--frozen",
                        default=str(ROOT / "Documentation/abi/fx-abi-calls-v2.json"))
    parser.add_argument("--out", default=str(ROOT / "Documentation/abi/fx-abi-v2-matrix.md"))
    args = parser.parse_args()
    data = json.loads(Path(args.frozen).read_text())
    texts = collect()
    dispatched = dispatch_names()
    rows = []
    zero = []
    mismatch = []
    for call in sorted(data["calls"], key=lambda c: c["number"]):
        pattern = re.compile(r"\b" + re.escape(call["name"]) + r"\b")
        refs = [path for path, text in texts if pattern.search(text)]
        evidence = ", ".join(refs[:3]) if refs else "NONE"
        if len(refs) > 3:
            evidence += " +%d" % (len(refs) - 3)
        if not refs:
            zero.append(call["name"])
        kernel = call["name"] in dispatched
        if kernel != bool(call.get("dispatch")):
            mismatch.append(call["name"])
        rows.append((call["number"], call["class"], call["name"],
                     "yes" if kernel else "NO", evidence))
    lines = ["# FX ABI v%d call matrix" % data["abi"]["minor"], "",
             "calls: %d, dispatch: %d, no-test-reference: %d, dispatch-mismatch: %d" %
             (len(rows), sum(1 for r in rows if r[3] == "yes"), len(zero),
              len(mismatch)), "",
             "| # | class | call | dispatch | test/source reference |",
             "|---|---|---|---|---|"]
    for row in rows:
        lines.append("| %d | %s | `%s` | %s | %s |" % row)
    if zero:
        lines += ["", "## Calls without direct test reference", "",
                  ", ".join("`%s`" % name for name in zero)]
    Path(args.out).write_text("\n".join(lines) + "\n")
    print("abi_matrix: %d calls, %d dispatch, %d no-test-reference, %d mismatch" %
          (len(rows), sum(1 for r in rows if r[3] == "yes"), len(zero), len(mismatch)))
    if mismatch:
        print("mismatch: " + ", ".join(mismatch))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
