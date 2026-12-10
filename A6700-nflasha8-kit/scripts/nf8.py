#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""nf8.py -- nflasha8（CP 镜像分区）只读分析 / 差异定位 / 恢复补丁生成。

nflasha8 起始扇区 0x0EC000，大小 64 MiB（131072 扇区），
官方包内镜像 25,008,128 B（48844 扇区）。
加密：AES-256-XTS，tweak = 绝对扇区号（小端 16 字节），
密钥由 esram[0x243B0] 的 64 项索引查 bootrom[0xB800:0xBC00] 得到。

用法
    python nf8.py decrypt --dump <整盘dump> --out device.img
    python nf8.py diff    --official official.img --device device.img
    python nf8.py patch   --official official.img --device device.img --out patch
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

from Crypto.Cipher import AES

SS = 512
START8 = 0x0EC000            # nflasha8 起始扇区
COUNT8 = 0x20000             # 64 MiB
TABLE_OFF = 0x243B0          # eSRAM 里密钥索引表偏移（A6700）
PAD_OFF, PAD_LEN = 0xB800, 0x400

HERE = Path(__file__).resolve().parent
KEYDIR = HERE.parent / "key"


# ---------------------------------------------------------------- 密钥
def build_key(esram: Path | None = None, brom: Path | None = None) -> bytes:
    esram = esram or (KEYDIR / "esram_a6700.bin")
    brom = brom or (KEYDIR / "CXD90057_Mira_0xFFFF0000.bin")
    pad = brom.read_bytes()[PAD_OFF:PAD_OFF + PAD_LEN]
    e = esram.read_bytes()
    idx = [struct.unpack_from("<I", e, TABLE_OFF + 4 * i)[0] >> 16 for i in range(64)]
    if max(idx) >= len(pad):
        raise SystemExit("索引越界：esram 与 bootrom 不匹配")
    return bytes(pad[i] for i in idx)


def _xts(key: bytes, sector: int):
    return AES.new(key, AES.MODE_XTS, tweak=sector.to_bytes(16, "little"))


# ---------------------------------------------------------------- 子命令
def cmd_decrypt(a) -> int:
    key = build_key()
    dump = a.dump.read_bytes() if a.dump.stat().st_size < (1 << 31) else None
    src = open(a.dump, "rb")
    src.seek(START8 * SS)
    n = a.sectors
    if n <= 0:
        n = COUNT8
    out = bytearray()
    for i in range(n):
        ct = src.read(SS)
        if len(ct) < SS:
            break
        out += _xts(key, START8 + i).decrypt(ct)
    src.close()
    Path(a.out).write_bytes(bytes(out))
    print("解密 %d 扇区 -> %s (%d B)" % (n, a.out, len(out)))
    return 0


def cmd_encrypt(a) -> int:
    key = build_key()
    data = Path(a.plain).read_bytes()
    out = bytearray()
    for i in range(len(data) // SS):
        out += _xts(key, START8 + i).encrypt(data[i * SS:(i + 1) * SS])
    Path(a.out).write_bytes(bytes(out))
    print("加密 %d 扇区 -> %s" % (len(data) // SS, a.out))
    return 0


def cmd_diff(a) -> int:
    off = Path(a.official).read_bytes()
    dev = Path(a.device).read_bytes()
    n = min(len(off), len(dev)) // SS
    print("官方 %d B (%d 扇区) / 设备 %d B (%d 扇区)"
          % (len(off), len(off) // SS, len(dev), len(dev) // SS))
    if len(off) != len(dev):
        print("⚠ 长度不同，只比较前 %d 扇区" % n)

    diffs = []
    for i in range(n):
        if off[i * SS:(i + 1) * SS] != dev[i * SS:(i + 1) * SS]:
            diffs.append(i)

    print()
    print("差异扇区 %d 个 = %d B" % (len(diffs), len(diffs) * SS))
    if not diffs:
        print("✅ 与官方基线一致")
        return 0

    runs = []
    s = e = diffs[0]
    for x in diffs[1:]:
        if x == e + 1:
            e = x
        else:
            runs.append((s, e))
            s = e = x
    runs.append((s, e))

    print()
    print("区间 %d 段：" % len(runs))
    for s, e in runs:
        print("  扇区 0x%06X – 0x%06X   %d 扇区 / %d B"
              % (START8 + s, START8 + e, e - s + 1, (e - s + 1) * SS))

    # 字节级差异总量
    total = sum(1 for i in range(n * SS) if off[i] != dev[i])
    print()
    print("字节级差异合计 %d B" % total)
    if total == 8192:
        print("★ 正好 8192 B —— 与「CP 守卫 8192 字节」吻合")
    return 0


def cmd_patch(a) -> int:
    key = build_key()
    off = Path(a.official).read_bytes()
    dev = Path(a.device).read_bytes()
    n = min(len(off), len(dev)) // SS

    blob = bytearray()
    sectors = []
    for i in range(n):
        pt = off[i * SS:(i + 1) * SS]
        if pt == dev[i * SS:(i + 1) * SS]:
            continue
        sec = START8 + i
        ct = _xts(key, sec).encrypt(pt)
        blob += ct
        sectors.append({
            "sector": sec,
            "sector_hex": "0x%06X" % sec,
            "offset_in_bin": len(blob) - SS,
            "plain_sha256": hashlib.sha256(pt).hexdigest()[:16],
            "cipher_sha256": hashlib.sha256(ct).hexdigest()[:16],
        })

    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    (out.parent / (out.name + "_patch.bin")).write_bytes(bytes(blob))
    meta = {
        "partition": "nflasha8",
        "start_sector": START8,
        "start_sector_hex": "0x%06X" % START8,
        "key_k1": key[:32].hex(),
        "total_sectors": len(sectors),
        "total_bytes": len(blob),
        "sectors": sectors,
    }
    (out.parent / (out.name + "_patch.json")).write_text(
        json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
    print("补丁: %d 扇区 / %d B" % (len(sectors), len(blob)))
    print("  %s" % (out.parent / (out.name + "_patch.bin")))
    print("  %s" % (out.parent / (out.name + "_patch.json")))
    if len(blob) > 65536:
        print("⚠ 超过 65,536 B 单次投递上限，需要拆批")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="nflasha8（CP 分区）分析工具")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("decrypt", help="从整盘 dump 解出 nflasha8 明文")
    p.add_argument("--dump", required=True, type=Path)
    p.add_argument("--out", required=True)
    p.add_argument("--sectors", type=int, default=0, help="默认整个 64 MiB")
    p.set_defaults(func=cmd_decrypt)

    p = sub.add_parser("encrypt", help="把明文加密成设备可写的密文")
    p.add_argument("--plain", required=True)
    p.add_argument("--out", required=True)
    p.set_defaults(func=cmd_encrypt)

    p = sub.add_parser("diff", help="比对官方基线与设备明文")
    p.add_argument("--official", required=True)
    p.add_argument("--device", required=True)
    p.set_defaults(func=cmd_diff)

    p = sub.add_parser("patch", help="生成恢复补丁（密文 + 清单）")
    p.add_argument("--official", required=True)
    p.add_argument("--device", required=True)
    p.add_argument("--out", required=True, help="输出前缀，如 patch/nf8_restore")
    p.set_defaults(func=cmd_patch)

    a = ap.parse_args(argv)
    return a.func(a)


if __name__ == "__main__":
    sys.exit(main())
