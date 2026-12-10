#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""bk4_diff.py -- 判断两份文件是「原地改写」还是「插入/删除」。

插入会让后面全部后移，按固定偏移比哈希永远对不上；
用共同前缀 + 共同后缀就能一眼判出来。

用法
    python bk4_diff.py <基准> <待查>
    python bk4_diff.py <基准> <待查> --min-run 256
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path


def common_prefix(a: bytes, b: bytes) -> int:
    n = min(len(a), len(b))
    lo, hi = 0, n
    while lo < hi:                       # 二分加速
        mid = (lo + hi + 1) // 2
        if a[:mid] == b[:mid]:
            lo = mid
        else:
            hi = mid - 1
    return lo


def common_suffix(a: bytes, b: bytes) -> int:
    n = min(len(a), len(b))
    lo, hi = 0, n
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if a[len(a) - mid:] == b[len(b) - mid:]:
            lo = mid
        else:
            hi = mid - 1
    return lo


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="判断原地改写 vs 插入/删除")
    ap.add_argument("base", type=Path)
    ap.add_argument("test", type=Path)
    ap.add_argument("--min-run", type=int, default=256, help="判定为'位移'的最小重合段")
    a = ap.parse_args(argv)

    A = a.base.read_bytes()
    B = a.test.read_bytes()
    print("基准 %s  %d B" % (a.base.name, len(A)))
    print("待查 %s  %d B" % (a.test.name, len(B)))
    print()

    if A == B:
        print("✅ 完全相同")
        return 0

    p = common_prefix(A, B)
    s = common_suffix(A, B)
    # 防止重叠
    if p + s > min(len(A), len(B)):
        s = min(len(A), len(B)) - p

    mid_a = len(A) - p - s
    mid_b = len(B) - p - s
    delta = len(B) - len(A)

    print("共同前缀   0x%06X  (%d B)" % (p, p))
    print("共同后缀   0x%06X  (%d B)" % (s, s))
    print("中间差异段  基准 %d B / 待查 %d B   差 %+d" % (mid_a, mid_b, delta))
    print()

    if delta == 0:
        print("判定：**原地改写**（长度相同，无位移）")
        print("  → 差异区间 0x%06X – 0x%06X（%d B）" % (p, len(A) - s, mid_a))
        if mid_a == 8192:
            print("  ★ 差异长度正好 8192 B")
    else:
        print("判定：**长度不同 → 存在插入或删除**")
        print("  → 变化点在 0x%06X 附近，%+d B" % (p, delta))
        if abs(delta) == 8192:
            print("  ★ 差正好 8192 B —— 追加/删掉了一个 8192 字节的块")

    # 位移检测：取待查中间段的一段，看它是否出现在基准的更靠后位置
    if p < len(B):
        probe_len = min(a.min_run, len(B) - p)
        probe = B[p:p + probe_len]
        pos = A.find(probe, p)
        if pos < 0:
            pos = A.find(probe)
        if pos >= 0 and pos != p:
            print()
            print("位移检测：待查偏移 0x%06X 的片段出现在基准 0x%06X" % (p, pos))
            print("  → 位移 %+d B（%.1f 扇区）" % (pos - p, (pos - p) / 512))
            if pos > p:
                print("  → 基准在待查里被**删掉**了一段，或在待查里**插入了**一段")
    return 0


if __name__ == "__main__":
    sys.exit(main())
