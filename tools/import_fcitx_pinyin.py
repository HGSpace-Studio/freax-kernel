#!/usr/bin/env python3
"""Import the user's Fcitx5 Pinyin user dictionary into Freax's IME table.

Usage: import_fcitx_pinyin.py [user.dict] [out.inc]
Runs libime_pinyindict -d to decode the binary dictionary, strips syllable
apostrophes, keeps up to six candidates per normalized key and emits a C
fragment consumed by usr/lib/pinyin.c.
"""
import os
import subprocess
import sys
import tempfile
from collections import OrderedDict

src = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser(
    "~/.local/share/fcitx5/pinyin/user.dict")
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "usr/share/pinyin/user.dict")

with tempfile.NamedTemporaryFile(suffix=".txt", delete=False) as tmp:
    text_path = tmp.name
try:
    subprocess.run(["libime_pinyindict", "-d", src, text_path], check=True)
    groups = OrderedDict()
    with open(text_path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            parts = line.rstrip("\n").split(" ")
            if len(parts) < 2 or not parts[1]:
                continue
            word = parts[0]
            key = parts[1].replace("'", "").lower()
            if not word or not key:
                continue
            groups.setdefault(key, [])
            if word not in groups[key] and len(groups[key]) < 6:
                groups[key].append(word)
finally:
    os.unlink(text_path)


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


os.makedirs(os.path.dirname(out), exist_ok=True)
with open(out, "w", encoding="utf-8") as handle:
    for key, words in groups.items():
        handle.write("%s\t%s\n" % (key, "|".join(words)))
print("imported %d keys from %s -> %s" % (len(groups), src, out))
