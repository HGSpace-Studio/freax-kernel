#!/usr/bin/env python3
import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def load(path):
    return json.loads(Path(path).read_text())


def const_map(doc):
    return dict(doc.get("constants", {}))


def struct_map(doc):
    out = {}
    for name, item in doc.get("structs", {}).items():
        out[name] = {f["name"]: f.get("offset", 0) for f in item.get("fields", [])}
    return out


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--old", default=str(ROOT / "Documentation/abi/fx-abi-v1.json"))
    parser.add_argument("--new", default=str(ROOT / "Documentation/abi/fx-abi-v2.json"))
    parser.add_argument("--out", default=str(ROOT / "Documentation/abi/fx-abi-v2-diff.md"))
    args = parser.parse_args()
    old = load(args.old)
    new = load(args.new)
    oc, nc = const_map(old), const_map(new)
    os_, ns = struct_map(old), struct_map(new)
    added = sorted(set(nc) - set(oc))
    removed = sorted(set(oc) - set(nc))
    changed = sorted(name for name in set(oc) & set(nc) if oc[name] != nc[name])
    s_added = sorted(set(ns) - set(os_))
    s_removed = sorted(set(os_) - set(ns))
    s_changed = sorted(name for name in set(os_) & set(ns) if os_[name] != ns[name])
    lines = ["# FX ABI v%d -> v%d diff" %
             (old["abi"]["minor"], new["abi"]["minor"]), "",
             "old major.minor: %s.%s" % (old["abi"]["major"], old["abi"]["minor"]),
             "new major.minor: %s.%s" % (new["abi"]["major"], new["abi"]["minor"]), "",
             "## Constants", "",
             "added: %d, removed: %d, changed: %d" %
             (len(added), len(removed), len(changed)), ""]
    for name in added:
        lines.append("- add `%s` = %s" % (name, nc[name]))
    for name in removed:
        lines.append("- remove `%s` (was %s)" % (name, oc[name]))
    for name in changed:
        lines.append("- change `%s`: %s -> %s" % (name, oc[name], nc[name]))
    lines += ["", "## Structs", "",
              "added: %d, removed: %d, changed: %d" %
              (len(s_added), len(s_removed), len(s_changed)), ""]
    for name in s_added:
        lines.append("- add `%s` (%d fields)" % (name, len(ns[name])))
    for name in s_removed:
        lines.append("- remove `%s`" % name)
    for name in s_changed:
        oldf = os_[name]
        newf = ns[name]
        fields = sorted(set(newf) - set(oldf))
        gone = sorted(set(oldf) - set(newf))
        moved = sorted(f for f in set(oldf) & set(newf) if oldf[f] != newf[f])
        lines.append("- change `%s`: +%d -%d ~%d" %
                     (name, len(fields), len(gone), len(moved)))
        for field in fields:
            lines.append("  - add field `%s` offset %s" % (field, newf[field]))
        for field in gone:
            lines.append("  - remove field `%s`" % field)
        for field in moved:
            lines.append("  - move field `%s`: %s -> %s" %
                         (field, oldf[field], newf[field]))
    Path(args.out).write_text("\n".join(lines) + "\n")
    print("abi_diff: constants +%d -%d ~%d, structs +%d -%d ~%d" %
          (len(added), len(removed), len(changed),
           len(s_added), len(s_removed), len(s_changed)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
