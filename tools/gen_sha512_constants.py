#!/usr/bin/env python3
"""Generate FIPS 180-4 SHA-512 cube-root constants without floating point."""
import sys


def cuberoot(n):
    lo, hi = 0, 1 << ((n.bit_length() + 2) // 3)
    while lo + 1 < hi:
        mid = (lo + hi) // 2
        if mid ** 3 <= n:
            lo = mid
        else:
            hi = mid
    return lo


def primes(count):
    values = []
    candidate = 2
    while len(values) < count:
        if all(candidate % p for p in values if p * p <= candidate):
            values.append(candidate)
        candidate += 1
    return values


values = [cuberoot(p << 192) - cuberoot(p) * (1 << 64)
          for p in primes(80)]
with open(sys.argv[1], "w", encoding="ascii") as out:
    out.write("/* Generated from the first 80 primes (FIPS 180-4). */\n")
    out.write("static const u64 sha512_k[80] = {\n")
    for i in range(0, 80, 4):
        out.write("    " + ", ".join("0x%016xULL" % x for x in values[i:i + 4]) + ",\n")
    out.write("};\n")
