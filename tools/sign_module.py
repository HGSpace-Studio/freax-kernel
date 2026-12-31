#!/usr/bin/env python3
"""Development key management and ECDSA-P384/SHA-384 module signing.

The private key stays outside the kernel; never distribute the build/ key.
"""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


MAGIC = b"FXMODSG2"
FORMAT_VERSION = 2
ROOT = Path(__file__).resolve().parents[1]


def kernel_abi():
    version = (ROOT / "include/freax/version.h").read_text()
    match = re.search(r"^#define FREAX_ABI_VERSION\s+(\d+)\s*$", version, re.M)
    if not match:
        raise ValueError("FREAX_ABI_VERSION not found in include/freax/version.h")
    return int(match.group(1))


def signature_header(name, abi, format_version):
    if not re.fullmatch(r"[a-zA-Z0-9_-]{1,31}", name, flags=re.ASCII):
        raise ValueError("module name must be 1-31 ASCII letters, digits, - or _")
    if not 0 <= abi <= 0xffffffff or not 0 <= format_version <= 0xffffffff:
        raise ValueError("ABI and format versions must fit uint32")
    return (MAGIC + struct.pack("<II", format_version, abi) +
            name.encode("ascii").ljust(32, b"\0"))


def openssl(*args, data=None):
    return subprocess.run(["openssl", *map(str, args)], input=data,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          check=True).stdout


def public_point(key):
    der = openssl("pkey", "-in", key, "-pubout", "-outform", "DER")
    # DER SubjectPublicKeyInfo: ECDSA + secp384r1 and uncompressed point.
    if (b"\x06\x05\x2b\x81\x04\x00\x22" not in der or
            not der.endswith(b"\x03\x62\x00\x04" + der[-96:])):
        raise ValueError("key must be a P-384 ECDSA key")
    return der[-96:]


def parse_signature(der):
    def length(pos):
        n = der[pos]
        if n < 128:
            return n, pos + 1
        count = n & 127
        if not 1 <= count <= 2:
            raise ValueError("invalid DER signature length")
        return int.from_bytes(der[pos + 1:pos + 1 + count], "big"), pos + 1 + count

    if not der or der[0] != 0x30:
        raise ValueError("expected DER ECDSA signature")
    total, pos = length(1)
    if pos + total != len(der):
        raise ValueError("invalid ECDSA signature size")
    numbers = []
    for _ in range(2):
        if der[pos] != 2:
            raise ValueError("expected ECDSA integer")
        size, pos = length(pos + 1)
        part = der[pos:pos + size]
        if not part or size > 49 or int.from_bytes(part, "big") <= 0:
            raise ValueError("invalid ECDSA integer")
        numbers.append(int.from_bytes(part, "big").to_bytes(48, "big"))
        pos += size
    if pos != len(der):
        raise ValueError("trailing DER bytes")
    return b"".join(numbers)


def create_key(key):
    key.parent.mkdir(parents=True, exist_ok=True)
    if key.exists():
        return
    fd, temporary = tempfile.mkstemp(prefix=".module-key-", dir=key.parent)
    try:
        with os.fdopen(fd, "wb") as output:
            subprocess.run(["openssl", "ecparam", "-name", "secp384r1",
                            "-genkey", "-noout"], stdout=output, check=True)
            output.flush()
            os.fsync(output.fileno())
        try:
            os.link(temporary, key)
        except FileExistsError:
            # Another build published a fully written key first.
            pass
        else:
            print("WARNING: generated a development-only module signing key: %s" % key,
                  file=sys.stderr)
    finally:
        os.unlink(temporary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    cmds = parser.add_subparsers(dest="command", required=True)
    keygen = cmds.add_parser("keygen", help="create a local development key if missing")
    keygen.add_argument("--key", required=True)
    init = cmds.add_parser("init", help="write the public header from an existing key")
    init.add_argument("--key", required=True)
    init.add_argument("--header", required=True)
    sign = cmds.add_parser("sign", help="sign an ELF module with the development key")
    sign.add_argument("--key", required=True)
    sign.add_argument("--input", required=True)
    sign.add_argument("--output", required=True)
    sign.add_argument("--name", required=True)
    sign.add_argument("--abi", type=int, default=None, help="override ABI for negative tests")
    sign.add_argument("--format-version", type=int, default=FORMAT_VERSION,
                      help="override format for negative tests")
    args = parser.parse_args()
    if args.command == "keygen":
        create_key(Path(args.key))
        return
    if args.command == "init":
        key = Path(args.key)
        point = public_point(key)
        header = Path(args.header)
        header.parent.mkdir(parents=True, exist_ok=True)
        content = ("/* Generated public key; private key must remain private. */\n"
                   "static const u8 module_public_key[96] = {\n" +
                   "".join("    " + ", ".join("0x%02x" % b for b in point[i:i + 12]) +
                           ",\n" for i in range(0, 96, 12)) + "};\n")
        if not header.exists() or header.read_text() != content:
            fd, temporary = tempfile.mkstemp(prefix=".module_pubkey-", dir=header.parent)
            try:
                with os.fdopen(fd, "w", encoding="ascii") as output:
                    output.write(content)
                os.replace(temporary, header)
            finally:
                if os.path.exists(temporary):
                    os.unlink(temporary)
        return
    public_point(args.key)
    image = Path(args.input).read_bytes()
    if not image.startswith(b"\x7fELF") or (len(image) >= 144 and
            image[-144:-136] == MAGIC):
        raise ValueError("input must be an unsigned ELF module")
    header = signature_header(args.name, kernel_abi() if args.abi is None else args.abi,
                              args.format_version)
    der = openssl("dgst", "-sha384", "-sign", args.key, data=image + header)
    Path(args.output).write_bytes(image + header + parse_signature(der))


if __name__ == "__main__":
    main()
