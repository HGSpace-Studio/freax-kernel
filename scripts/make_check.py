#!/usr/bin/env python3
import argparse
import os
import re
import sys

SOURCE_EXTS = (".c", ".h", ".S")
WIDTH_EXTS = (".c", ".h", ".S", ".py", ".sh")
KERNEL_ROOTS = (
    "arch/",
    "init/",
    "kernel/",
    "mm/",
    "fs/",
    "lib/",
    "include/freax/",
    "include/uapi/",
)
SKIP_DIRS = frozenset((".git", "build", "artifacts", "__pycache__", "node_modules",
                        "third_party", "workdirs"))
GENERATED_DIRS = frozenset(("generated",))
LIB_DIRS = frozenset(("lib", "tools"))
MAX_WIDTH = 100
PRINTK = "kernel/printk/printk.c"
BOOT_ABI = "include/boot.h"

CONTRACT_FILES = (
    "include/boot.h",
    "arch/x86_64/boot/head.S",
    "arch/x86_64/kernel/isr.S",
    "arch/x86_64/include/asm/idt.h",
    "include/freax/spinlock.h",
    "kernel/printk/printk.c",
    "mm/page_alloc.c",
    "mm/slab.c",
    "arch/x86_64/mm/paging.c",
    "arch/x86_64/kernel/serial.c",
    "kernel/timer/time.c",
    "arch/x86_64/kernel/idt.c",
    "bootloader/arch/x86_64/bios/stage2_64.c",
)

RULES = (
    ("CONTRACT", "error", "required core files must carry a contract comment block"),
    ("MARKER", "error", "source must not contain TODO/FIXME/XXX/HACK markers"),
    ("STDMARK", "error", "source must not contain narrative pointer comments"),
    ("WIDTH", "error", "lines must not exceed 100 columns (tabs expand to 8)"),
    ("WS", "error", "source must use 4 spaces, no tabs, no trailing whitespace"),
    ("LIBC", "error", "kernel sources must not include host libc headers"),
    ("NORET", "error", "unbounded loops must contain a halt or reschedule point"),
    ("RING", "error", "printk ring size must come from CONFIG_PRINTK_RING_SIZE"),
    ("SIZEOF", "warn", "boot ABI must state _Static_assert or fixed field sizes"),
)

MARKER_RE = re.compile(r"\b(TODO|FIXME|XXX|HACK)\b")
STD_MARKERS = ("// 这里是", "此处")
LIBC_RE = re.compile(
    r"^\s*#\s*include\s*<(?:stdio|stdlib|string|unistd|malloc|pthread)\.h>"
)
LOOP_RE = re.compile(
    r"\bfor\s*\(\s*;\s*;\s*\)|\bwhile\s*\(\s*(?:1|true)\s*\)"
)
GUARD_RE = re.compile(r"\b(?:arch_halt|halt|schedule|panic|sched_sleep_ms|"
                      r"sched_block|sched_prepare_block|sched_yield|sched_wait|"
                      r"sched_wait_nowait|wait_sleep_locked|"
                      r"wait_sleep_locked_timeout|wait_prepare_block)\s*\("
                      r"|\bfx_syscall[0-9]*\s*\(|\bhlt\b")
FUNC_KEYWORDS = frozenset(
    ("if", "for", "while", "switch", "do", "else", "return", "sizeof",
     "struct", "union", "enum", "typedef")
)
COMMENT_LINE_RE = re.compile(r"\s*(?:/\*|\*|//|#)")
FIXED_SIZE_RE = re.compile(r"固定.{0,8}字节|固定大小|fixed[\s_-]*size", re.IGNORECASE)


def iter_files(exts):
    for root, dirs, files in os.walk("."):
        dirs[:] = sorted(
            d for d in dirs if d not in SKIP_DIRS and d not in GENERATED_DIRS and
            not (root == "." and d == "other")
        )
        for name in sorted(files):
            if not name.endswith(exts):
                continue
            yield os.path.relpath(os.path.join(root, name))


def read_text(path):
    try:
        with open(path, "rb") as handle:
            data = handle.read()
    except OSError:
        return None
    if b"\x00" in data:
        return None
    return data.decode("utf-8", "replace")


def split_lines(text):
    return text.split("\n")


def clean_line(raw):
    if raw.endswith("\r"):
        return raw[:-1]
    return raw


def has_component(path, names):
    parts = path.split(os.sep)
    return any(part in names for part in parts[:-1])


def add(out, path, line, rule, level, message):
    out.append((path, line, rule, level, message))


def check_contract(out):
    for path in CONTRACT_FILES:
        text = read_text(path)
        if text is None:
            add(out, path, 1, "CONTRACT", "error", "required file is missing")
            continue
        found = False
        for raw in split_lines(text):
            line = clean_line(raw)
            if "契约" in line and COMMENT_LINE_RE.match(line):
                found = True
                break
        if not found:
            add(out, path, 1, "CONTRACT", "error", "missing 契约 comment block")


def check_marker(out):
    for path in iter_files(SOURCE_EXTS):
        text = read_text(path)
        if text is None:
            continue
        for number, raw in enumerate(split_lines(text), 1):
            match = MARKER_RE.search(clean_line(raw))
            if match:
                add(out, path, number, "MARKER", "error",
                    "forbidden marker %s" % match.group(1))


def check_stdmark(out):
    for path in iter_files(SOURCE_EXTS):
        text = read_text(path)
        if text is None:
            continue
        for number, raw in enumerate(split_lines(text), 1):
            line = clean_line(raw)
            for marker in STD_MARKERS:
                if marker in line:
                    add(out, path, number, "STDMARK", "error",
                        "narrative comment marker %s" % marker)
                    break


def check_width(out):
    for path in iter_files(WIDTH_EXTS):
        text = read_text(path)
        if text is None:
            continue
        for number, raw in enumerate(split_lines(text), 1):
            line = clean_line(raw)
            if len(line.expandtabs(8)) > MAX_WIDTH:
                add(out, path, number, "WIDTH", "error",
                    "line exceeds %d columns" % MAX_WIDTH)


def check_ws(out):
    for path in iter_files(SOURCE_EXTS):
        text = read_text(path)
        if text is None:
            continue
        for number, raw in enumerate(split_lines(text), 1):
            line = clean_line(raw)
            if line.endswith(" ") or line.endswith("\t"):
                add(out, path, number, "WS", "error", "trailing whitespace")
            if "\t" in line:
                add(out, path, number, "WS", "error",
                    "tab character, use 4 spaces")


def check_libc(out):
    for path in iter_files((".c", ".h")):
        if not path.startswith(KERNEL_ROOTS):
            continue
        text = read_text(path)
        if text is None:
            continue
        for number, raw in enumerate(split_lines(text), 1):
            line = clean_line(raw)
            if LIBC_RE.match(line):
                add(out, path, number, "LIBC", "error",
                    "host libc header in kernel source")


def strip_literals(text):
    result = []
    index = 0
    size = len(text)
    state = None
    while index < size:
        char = text[index]
        if state is None:
            if char == "/" and index + 1 < size and text[index + 1] == "*":
                result.append("  ")
                index += 2
                state = "block"
                continue
            if char == "/" and index + 1 < size and text[index + 1] == "/":
                result.append("  ")
                index += 2
                state = "line"
                continue
            if char == '"':
                result.append(" ")
                index += 1
                state = "string"
                continue
            if char == "'":
                result.append(" ")
                index += 1
                state = "char"
                continue
            result.append(char)
            index += 1
            continue
        if state == "block":
            if char == "*" and index + 1 < size and text[index + 1] == "/":
                result.append("  ")
                index += 2
                state = None
                continue
            result.append("\n" if char == "\n" else " ")
            index += 1
            continue
        if state == "line":
            result.append("\n" if char == "\n" else " ")
            if char == "\n":
                state = None
            index += 1
            continue
        if char == "\\" and index + 1 < size:
            result.append(" ")
            result.append("\n" if text[index + 1] == "\n" else " ")
            index += 2
            continue
        if (state == "string" and char == '"') or (state == "char" and char == "'"):
            result.append(" ")
            index += 1
            state = None
            continue
        result.append("\n" if char == "\n" else " ")
        index += 1
    return "".join(result)


def match_brace(code, open_pos):
    depth = 0
    for pos in range(open_pos, len(code)):
        char = code[pos]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return pos
    return len(code) - 1


def function_name(header):
    lines = [line for line in header.split("\n")
             if not line.lstrip().startswith("#")]
    text = "\n".join(lines).rstrip()
    if not text.endswith(")"):
        return None
    depth = 0
    open_pos = -1
    for pos in range(len(text) - 1, -1, -1):
        if text[pos] == ")":
            depth += 1
        elif text[pos] == "(":
            depth -= 1
            if depth == 0:
                open_pos = pos
                break
    if open_pos < 0:
        return None
    match = re.search(r"([A-Za-z_]\w*)\s*$", text[:open_pos])
    if match is None or match.group(1) in FUNC_KEYWORDS:
        return None
    return match.group(1)


def function_spans(code):
    spans = []
    depth = 0
    start = 0
    for pos, char in enumerate(code):
        if char == "{":
            if depth == 0:
                name = function_name(code[start:pos])
                if name is not None:
                    spans.append((name, pos, match_brace(code, pos)))
                start = pos
            depth += 1
        elif char == "}":
            depth -= 1
            if depth < 0:
                depth = 0
            if depth == 0:
                start = pos + 1
        elif char == ";" and depth == 0:
            start = pos + 1
    return spans


def check_noret(out):
    allow = {"kernel/locking/spinlock.c"}
    for path in iter_files((".c",)):
        if has_component(path, LIB_DIRS) or path in allow:
            continue
        text = read_text(path)
        if text is None:
            continue
        code = strip_literals(text)
        for name, begin, end in function_spans(code):
            body = code[begin:end + 1]
            raw_body = text[begin:end + 1]
            if GUARD_RE.search(body) or '"hlt"' in raw_body:
                continue
            match = LOOP_RE.search(body)
            if match is None:
                continue
            number = code.count("\n", 0, begin + match.start()) + 1
            add(out, path, number, "NORET", "error",
                "unbounded loop in %s lacks halt/schedule/syscall/panic" % name)


def check_ring(out):
    text = read_text(PRINTK)
    if text is None:
        add(out, PRINTK, 1, "RING", "error", "required file is missing")
        return
    if "CONFIG_PRINTK_RING_SIZE" not in text:
        add(out, PRINTK, 1, "RING", "error",
            "must use CONFIG_PRINTK_RING_SIZE")
    for match in re.finditer(r"\b16384\b", text):
        number = text.count("\n", 0, match.start()) + 1
        add(out, PRINTK, number, "RING", "error",
            "hardcoded ring size 16384, use CONFIG_PRINTK_RING_SIZE")


def check_sizeof(out):
    text = read_text(BOOT_ABI)
    if text is None:
        add(out, BOOT_ABI, 1, "SIZEOF", "warn", "required file is missing")
        return
    if "_Static_assert" in text:
        return
    for raw in split_lines(text):
        line = clean_line(raw)
        if COMMENT_LINE_RE.match(line) and FIXED_SIZE_RE.search(line):
            return
    add(out, BOOT_ABI, 1, "SIZEOF", "warn",
        "state fixed field sizes or add _Static_assert")


def summarize(findings, quiet):
    errors = sum(1 for item in findings if item[3] == "error")
    warns = sum(1 for item in findings if item[3] == "warn")
    if quiet:
        counts = {}
        for item in findings:
            counts[item[2]] = counts.get(item[2], 0) + 1
        for rule in sorted(counts):
            print("%s: %d" % (rule, counts[rule]))
    print("make_check: %d error(s), %d warning(s)" % (errors, warns),
          file=sys.stderr)
    return 1 if errors else 0


def main(argv):
    parser = argparse.ArgumentParser(
        prog="make_check.py",
        description="static gate for make check",
    )
    parser.add_argument("--quiet", action="store_true",
                        help="print only the summary")
    parser.add_argument("--list-rules", action="store_true",
                        help="list rule identifiers and exit")
    args = parser.parse_args(argv)
    if args.list_rules:
        for rule, level, description in RULES:
            print("%-9s %-5s %s" % (rule, level, description))
        return 0
    findings = []
    check_contract(findings)
    check_marker(findings)
    check_stdmark(findings)
    check_width(findings)
    check_ws(findings)
    check_libc(findings)
    check_noret(findings)
    check_ring(findings)
    check_sizeof(findings)
    findings.sort(key=lambda item: (item[0], item[1], item[2]))
    if not args.quiet:
        for path, line, rule, level, message in findings:
            suffix = ""
            if level == "warn":
                suffix = " (warning)"
            print("%s:%d: %s: %s%s" % (path, line, rule, message, suffix))
    return summarize(findings, args.quiet)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
