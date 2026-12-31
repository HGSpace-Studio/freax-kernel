#!/usr/bin/env python3
import hashlib
from pathlib import Path
import sys


hello, hold, destination = map(Path, sys.argv[1:])
content = ""
for name, source in (("hello", hello), ("hold", hold)):
    digest = hashlib.sha384(source.read_bytes()).digest()
    content += ("static const u8 module_%s_unload_digest[48] = {\n" % name +
                "".join("    " + ", ".join("0x%02x" % x for x in digest[i:i + 12]) +
                        ",\n" for i in range(0, len(digest), 12)) + "};\n")
destination.parent.mkdir(parents=True, exist_ok=True)
if not destination.exists() or destination.read_text() != content:
    destination.write_text(content)
