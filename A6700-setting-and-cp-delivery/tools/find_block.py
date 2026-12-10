#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""find_block.py -- 在任意文件里按哈希前缀搜索固定大小的块。

用途：已知某个 8192 字节块的 sha256 前缀（例如 91d5e040），
      在自己的 img / bin 里定位它到底在哪、偏移多少。

用法
    python find_block.py <文件> --hash 91d5e040
    python find_block.py <文件> --hash 91d5e040 --size 8192
    python find_block.py <文件> --hash 91d5e040 --size 8192 --align 512
    python find_block.py <文件> --hash 91d5e040 --alg all
"""
from __future__ import annotations

import argparse
import hashlib
import sys
import zlib
from pathlib import Path

ALGOS = {
    "sha256": lambda b: hashlib.sha256(b).hexdigest(),
    "sha1": lambda b: hashlib.sha1(b).hexdigest(),
    "md5": lambda b: hashlib.md5(b).hexdigest(),
    "crc32": lambda b: "%08x" % (zlib.crc32(b) & 0xFFFFFFFF),
}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="按哈希前缀搜索固定大小块")
    ap.add_argument("path", type=Path)
    ap.add_argument("--hash", required=True, help="哈希前缀，如 91d5e040")
    ap.add_argument("--size", type=int, default=8192, help="块大小（默认 8192）")
    ap.add_argument("--align", type=int, default=1,
                    help="步长（1=逐字节，最彻底但慢；512=扇区对齐；0=块对齐）")
    ap.add_argument("--alg", default="sha256", choices=list(ALGOS) + ["all"])
    ap.add_argument("--max-hits", type=int, default=20)
    a = ap.parse_args(argv)

    data = a.path.read_bytes()
    target = a.hash.lower()
    step = a.align if a.align > 0 else a.size
    algs = list(ALGOS) if a.alg == "all" else [a.alg]

    total = 0
    if len(data) < a.size:
        print("文件只有 %d B，小于块大小 %d" % (len(data), a.size))
        return 1

    for off in range(0, len(data) - a.size + 1, step):
        blk = data[off:off + a.size]
        for alg in algs:
            v = ALGOS[alg](blk)
            if v.startswith(target):
                print("★ 命中 %s  偏移 0x%06X (%d)  %s" % (alg, off, off, v))
                total += 1
                if total >= a.max_hits:
                    print("… 已达上限 %d" % a.max_hits)
                    return 0

    print("扫描 %d B，步长 %d，块 %d，算法 %s" % (len(data), step, a.size, ",".join(algs)))
    print("命中 %d 处" % total)
    return 0 if total else 2


if __name__ == "__main__":
    sys.exit(main())
