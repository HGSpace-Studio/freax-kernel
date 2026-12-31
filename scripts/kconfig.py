#!/usr/bin/env python3
import os
import sys

CONFIG_MARK = "# CONFIG_"


def parse_kconfig(path):
    entries = []
    cur = None
    with open(path) as f:
        for raw in f:
            line = raw.split("#", 1)[0].rstrip()
            if not line.strip():
                continue
            stripped = line.strip()
            if stripped.startswith("config "):
                cur = {"name": stripped.split()[1], "type": "bool", "default": None}
                entries.append(cur)
            elif stripped.startswith("menuconfig "):
                cur = {"name": stripped.split()[1], "type": "bool", "default": None}
                entries.append(cur)
            elif cur is None:
                continue
            elif stripped.startswith("bool"):
                cur["type"] = "bool"
            elif stripped.startswith("int"):
                cur["type"] = "int"
            elif stripped.startswith("string"):
                cur["type"] = "string"
            elif stripped.startswith("default "):
                cur["default"] = stripped.split(None, 1)[1].strip().strip('"')
    return entries


def parse_config(path):
    values = {}
    if not os.path.exists(path):
        return values
    with open(path) as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if "=" not in line:
                continue
            key, val = line.split("=", 1)
            key = key.strip()
            if key.startswith("CONFIG_"):
                key = key[len("CONFIG_"):]
            values[key] = val.strip().strip('"')
    return values


def write_autoconf(path, values):
    with open(path, "w") as f:
        f.write("#ifndef FREAX_AUTOCONF_H\n#define FREAX_AUTOCONF_H\n\n")
        for key in sorted(values):
            val = values[key]
            if val in ("y", "n"):
                if val == "y":
                    f.write("#define CONFIG_%s 1\n" % key)
            elif val.lstrip("-").isdigit():
                f.write("#define CONFIG_%s %s\n" % (key, val))
            else:
                f.write('#define CONFIG_%s "%s"\n' % (key, val))
        f.write("\n#endif\n")


def write_dotconfig(path, entries, values):
    with open(path, "w") as f:
        f.write("# Freax kernel configuration\n")
        for e in entries:
            name = e["name"]
            val = values.get(name)
            if val is None:
                val = e["default"]
            if e["type"] == "bool":
                if val in ("y", "Y", "1", "true", None) and e["default"] is not None:
                    f.write("CONFIG_%s=y\n" % name)
                elif val in ("y", "Y", "1", "true"):
                    f.write("CONFIG_%s=y\n" % name)
                else:
                    f.write("# CONFIG_%s is not set\n" % name)
            else:
                f.write("CONFIG_%s=%s\n" % (name, val))


def main():
    root = sys.argv[1]
    target = sys.argv[2] if len(sys.argv) > 2 else "defconfig"
    kconfig = os.path.join(root, "Kconfig")
    dotconfig = os.path.join(root, ".config")
    entries = parse_kconfig(kconfig)

    if target == "defconfig":
        values = {}
        write_dotconfig(dotconfig, entries, values)
        values = parse_config(dotconfig)
    elif target == "oldconfig":
        if not os.path.exists(dotconfig):
            write_dotconfig(dotconfig, entries, {})
        values = parse_config(dotconfig)
    else:
        print("usage: kconfig.py <root> [defconfig|oldconfig]", file=sys.stderr)
        return 1

    include_dir = os.path.join(root, "include", "generated")
    os.makedirs(include_dir, exist_ok=True)
    write_autoconf(os.path.join(include_dir, "autoconf.h"), values)
    return 0


if __name__ == "__main__":
    sys.exit(main())
