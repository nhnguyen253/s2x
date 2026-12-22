#!/usr/bin/env python3
# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
"""Compare two ids files written by `ref_ids encode` on different platforms.

usage: compare_ids.py <points.bin> <ids_a.bin> <ids_b.bin> [label_a label_b]

For each point family it prints how many reference cell IDs differ, and for
those that do, the level at which the two cells diverge (30 = only the leaf
cell differs; "face" = different cube face). Standard library only.
"""
import struct
import sys
from collections import Counter


def read_name(f):
    (n,) = struct.unpack("<I", f.read(4))
    return f.read(n).decode()


def read_points(path):
    fams = {}
    with open(path, "rb") as f:
        assert f.read(8) == b"S2XPTS1\0", "not a points file"
        (nf,) = struct.unpack("<I", f.read(4))
        for _ in range(nf):
            name = read_name(f)
            (n,) = struct.unpack("<Q", f.read(8))
            lat = f.read(8 * n)
            lng = f.read(8 * n)
            fams[name] = (n, lat, lng)
    return fams


def read_ids(path):
    fams = {}
    with open(path, "rb") as f:
        assert f.read(8) == b"S2XIDS1\0", f"not an ids file: {path}"
        (nf,) = struct.unpack("<I", f.read(4))
        for _ in range(nf):
            name = read_name(f)
            (n,) = struct.unpack("<Q", f.read(8))
            fams[name] = f.read(8 * n)
    return fams


def diverge_level(a, b):
    """Deepest level at which the cells of ids a and b are still the same."""
    if (a >> 61) != (b >> 61):
        return "face"
    level = 0
    for lv in range(1, 31):
        shift = 61 - 2 * lv
        if ((a >> shift) & 3) != ((b >> shift) & 3):
            break
        level = lv
    return level  # same cell down to this level; differs at level + 1


def main():
    if len(sys.argv) not in (4, 6):
        sys.exit(__doc__)
    pts = read_points(sys.argv[1])
    ida, idb = read_ids(sys.argv[2]), read_ids(sys.argv[3])
    la, lb = (sys.argv[4], sys.argv[5]) if len(sys.argv) == 6 else ("A", "B")

    total = total_diff = 0
    print(f"| family | points | differ ({la} vs {lb}) | rate | same cell down to level |")
    print("|---|---|---|---|---|")
    examples = []
    for name, (n, lat_b, lng_b) in pts.items():
        a = struct.unpack(f"<{n}Q", ida[name])
        b = struct.unpack(f"<{n}Q", idb[name])
        diff = [i for i in range(n) if a[i] != b[i]]
        levels = Counter(diverge_level(a[i], b[i]) for i in diff)
        total += n
        total_diff += len(diff)
        lv = ", ".join(f"{k}: {v}" for k, v in sorted(levels.items(), key=lambda kv: str(kv[0]).zfill(4)))
        print(f"| {name} | {n} | {len(diff)} | {len(diff) / n:.2e} | {lv or '-'} |")
        for i in diff[:3]:
            (lat,) = struct.unpack_from("<d", lat_b, 8 * i)
            (lng,) = struct.unpack_from("<d", lng_b, 8 * i)
            examples.append((name, lat, lng, a[i], b[i]))
    print(f"\nTotal: {total_diff} of {total} points differ ({total_diff / total:.2e}).")
    if examples:
        print("\nExamples (lat, lng as hex floats):")
        for name, lat, lng, x, y in examples[:12]:
            print(f"- {name}: {lat.hex()}, {lng.hex()}  {la} {x:016x}  {lb} {y:016x}")


if __name__ == "__main__":
    main()
