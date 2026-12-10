#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""fat_compare.py -- 比对两份 FAT12/16 镜像，按文件找出差异。"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

SS = 512


class Fat:
    def __init__(self, data: bytes):
        self.d = data
        b = data[:512]
        self.bps = struct.unpack_from("<H", b, 11)[0]
        self.spc = b[13]
        self.reserved = struct.unpack_from("<H", b, 14)[0]
        self.nfats = b[16]
        self.root_entries = struct.unpack_from("<H", b, 17)[0]
        self.tot16 = struct.unpack_from("<H", b, 19)[0]
        self.fatsz = struct.unpack_from("<H", b, 22)[0]
        self.tot = self.tot16 or struct.unpack_from("<I", b, 32)[0]
        self.root_sec = self.reserved + self.nfats * self.fatsz
        self.root_dir_sec = (self.root_entries * 32 + SS - 1) // SS
        self.data_sec = self.root_sec + self.root_dir_sec
        self.cluster_bytes = self.spc * SS
        self.fat = data[self.reserved * SS:(self.reserved + self.fatsz) * SS]
        self.kind = "FAT12" if self.tot * SS // self.cluster_bytes < 4085 else "FAT16"

    def next_cluster(self, c: int) -> int:
        if self.kind == "FAT12":
            off = c + c // 2
            v = struct.unpack_from("<H", self.fat, off)[0]
            return (v >> 4) if (c & 1) else (v & 0xFFF)
        return struct.unpack_from("<H", self.fat, c * 2)[0]

    def cluster_data(self, c: int) -> bytes:
        off = (self.data_sec + (c - 2) * self.spc) * SS
        return self.d[off:off + self.cluster_bytes]

    def chain(self, start: int, limit: int = 100000) -> list[int]:
        out, c, seen = [], start, set()
        while 2 <= c < 0xFF8 and c not in seen and len(out) < limit:
            seen.add(c)
            out.append(c)
            c = self.next_cluster(c)
            if self.kind == "FAT12" and c >= 0xFF8:
                break
            if self.kind == "FAT16" and c >= 0xFFF8:
                break
        return out

    def read_file(self, start: int, size: int) -> bytes:
        buf = bytearray()
        for c in self.chain(start):
            buf += self.cluster_data(c)
            if len(buf) >= size:
                break
        return bytes(buf[:size])


def parse_dir(fat: Fat, raw: bytes, prefix: str = ""):
    """返回 [(路径, 属性, 起始簇, 大小)]"""
    out = []
    for i in range(0, len(raw), 32):
        e = raw[i:i + 32]
        if len(e) < 32 or e[0] == 0:
            break
        if e[0] == 0xE5:
            continue
        attr = e[11]
        if attr == 0x0F:          # LFN
            continue
        name = e[:8].decode("latin1").rstrip()
        ext = e[8:11].decode("latin1").rstrip()
        if name in (".", ".."):
            continue
        if attr & 0x08:           # volume label
            continue
        full = prefix + (name + ("." + ext if ext else ""))
        if attr & 0x10:           # directory
            out.append((full + "/", "DIR", struct.unpack_from("<H", e, 26)[0], 0))
        else:
            out.append((full, "FILE", struct.unpack_from("<H", e, 26)[0], struct.unpack_from("<I", e, 28)[0]))
    return out


def walk(fat: Fat, raw_dir: bytes, prefix: str = "", depth: int = 0):
    entries = []
    for path, kind, cluster, size in parse_dir(fat, raw_dir, prefix):
        if kind == "DIR":
            sub = fat.read_file(cluster, fat.cluster_bytes * 512)
            entries.append((path, "DIR", cluster, 0))
            if depth < 3:
                entries += walk(fat, sub, path, depth + 1)
        else:
            entries.append((path, "FILE", cluster, size))
    return entries


def main() -> int:
    a = Path(sys.argv[1])
    b = Path(sys.argv[2])
    fa, fb = Fat(a.read_bytes()), Fat(b.read_bytes())
    root_a = fa.d[fa.root_sec * SS:(fa.root_sec + fa.root_dir_sec) * SS]
    root_b = fb.d[fb.root_sec * SS:(fb.root_sec + fb.root_dir_sec) * SS]

    ea = {p: (c, s) for p, k, c, s in walk(fa, root_a) if k == "FILE"}
    eb = {p: (c, s) for p, k, c, s in walk(fb, root_b) if k == "FILE"}

    print("官方文件 %d 个 / 设备文件 %d 个" % (len(ea), len(eb)))
    only_a = sorted(set(ea) - set(eb))
    only_b = sorted(set(eb) - set(ea))
    if only_a:
        print("\n仅官方有 (%d):" % len(only_a))
        for p in only_a[:20]:
            print("   ", p, ea[p][1], "B")
    if only_b:
        print("\n仅设备有 (%d):" % len(only_b))
        for p in only_b[:20]:
            print("   ", p, eb[p][1], "B")

    print("\n内容不同的文件:")
    tot = 0
    for p in sorted(set(ea) & set(eb)):
        da = fa.read_file(*ea[p])
        db = fb.read_file(*eb[p])
        if da == db:
            continue
        n = sum(1 for x, y in zip(da, db) if x != y)
        n += abs(len(da) - len(db))
        tot += n
        print("  %-28s 官方 %8d B / 设备 %8d B   不同 %8d B" % (p, len(da), len(db), n))
    print("\n合计不同字节: %d" % tot)
    return 0


if __name__ == "__main__":
    sys.exit(main())
