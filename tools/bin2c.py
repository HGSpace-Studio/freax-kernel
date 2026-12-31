#!/usr/bin/env python3
import re
import subprocess
import sys

src, obj, name, out, nm = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5]
data = open(src, "rb").read()
syms = {}
out_nm = subprocess.run([nm, obj], capture_output=True, text=True, check=True).stdout
for line in out_nm.splitlines():
    parts = line.split()
    if len(parts) == 3 and parts[1] in ("T", "t", "D", "d", "B", "b", "R", "r"):
        syms[parts[2]] = int(parts[0], 16)
base = syms.get("tramp_start", 0)
with open(out, "w") as f:
    f.write("#ifndef GENERATED_TRAMPOLINE_BLOB_H\n#define GENERATED_TRAMPOLINE_BLOB_H\n\n")
    f.write("static const unsigned char %s[] = {\n" % name)
    for i in range(0, len(data), 12):
        f.write("    " + ",".join("0x%02x" % b for b in data[i:i + 12]) + ",\n")
    f.write("};\n\n")
    f.write("#define %s_len %du\n\n" % (name.upper(), len(data)))
    for sym in sorted(syms):
        if sym.startswith("tramp_"):
            f.write("#define TRAMP_OFF_%s %du\n" % (sym.upper(), syms[sym] - base))
    f.write("\n#endif\n")
