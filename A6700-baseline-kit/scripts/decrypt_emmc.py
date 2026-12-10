#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""decrypt_emmc.py -- 用 A6700 分区密钥解密 eMMC 用户区。

密钥
    来自 loader 的密钥表（esram 偏移 0x243B0，64 项，每项 = u32 >> 16），
    再以 bootrom[0xB800:0xBC00] 作为替换盒：
        key = bytes(pad[idx_i] for i in range(64))
    实测与 7M4 的密钥相同（两机同 SoC、同 bootrom、同表）。

算法
    AES-XTS，tweak = **绝对扇区号**（小端 16 字节）。

用法
    python decrypt_emmc.py --part nflasha6          # 只解一个分区
    python decrypt_emmc.py --all                    # 解全部有效分区
    python decrypt_emmc.py --sectors 0 0x2000 out.bin   # 任意区间
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

DUMP = Path(r"D:\A6700-FB\dump\nflasha_full.bin")
ESRAM = Path(r"D:\A6700-FB\dump\esram_a6700.bin")
BROM = Path(r"E:\Agent\CXDD90057-6700-FP\ILCE-7M4-RE-main项目对比\ILCE-7M4-RE-main\bootrom\CXD90057_Mira_0xFFFF0000.bin")
KEYFILE = Path(r"D:\A6700-FB\dump\partition_key_a6700.txt")
OUTDIR = Path(r"D:\A6700-FB\dump\dec")

TABLE_OFF = 0x243B0
SECTOR = 512


def build_key() -> bytes:
    esram = ESRAM.read_bytes()
    brom = BROM.read_bytes()
    pad = brom[0xB800:0xBC00]
    idx = [struct.unpack_from("<I", esram, TABLE_OFF + 4 * i)[0] >> 16 for i in range(64)]
    if max(idx) >= len(pad):
        raise SystemExit("索引越界")
    return bytes(pad[i] for i in idx)


def read_partitions(dump_fh) -> list[dict]:
    dump_fh.seek(0)
    head = dump_fh.read(12)
    if head[:4] != b"8246":
        raise SystemExit("dump 首部不是 8246")
    n = struct.unpack_from("<I", head, 8)[0]
    parts = []
    for i in range(n):
        dump_fh.seek(32 + i * 16)
        st, cnt, typ, flag = struct.unpack("<4I", dump_fh.read(16))
        if not (flag & 1):
            continue
        parts.append(dict(idx=i, name="nflasha%d" % (i + 1), start=st, count=cnt, type=typ))
    return parts


def main(argv=None) -> int:
    from Crypto.Cipher import AES

    ap = argparse.ArgumentParser()
    ap.add_argument("--part", help="只解某个分区，如 nflasha6")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--sectors", nargs=2, help="起止扇区（hex）")
    ap.add_argument("--out", default=str(OUTDIR))
    a = ap.parse_args(argv)

    key = build_key()
    k1, k2 = key[:32], key[32:]
    ecb1 = AES.new(k1, AES.MODE_ECB)
    ecb2 = AES.new(k2, AES.MODE_ECB)
    KEYFILE.parent.mkdir(parents=True, exist_ok=True)
    KEYFILE.write_text("k1 %s\nk2 %s\ntable_off 0x%X\n"
                       % (k1.hex(), k2.hex(), TABLE_OFF), encoding="utf-8")
    print("密钥 k1 %s" % k1.hex()[:32])

    outdir = Path(a.out)
    outdir.mkdir(parents=True, exist_ok=True)
    dump = open(DUMP, "rb")

    def decrypt_range(start: int, count: int, dst: Path) -> None:
        with open(dst, "wb") as out:
            for s in range(count):
                dump.seek((start + s) * SECTOR)
                ct = dump.read(SECTOR)
                if len(ct) != SECTOR:
                    break
                t = int.from_bytes(ecb2.encrypt((start + s).to_bytes(16, "little")), "little")
                buf = bytearray()
                for i in range(0, SECTOR, 16):
                    tt = t.to_bytes(16, "little")
                    p = ecb1.decrypt(bytes(x ^ y for x, y in zip(ct[i:i+16], tt)))
                    buf += bytes(x ^ y for x, y in zip(p, tt))
                    carry = t >> 127
                    t = (t << 1) & ((1 << 128) - 1)
                    if carry:
                        t ^= 0x87
                out.write(bytes(buf))

    if a.sectors:
        st, en = int(a.sectors[0], 16), int(a.sectors[1], 16)
        dst = outdir / ("range_%X_%X.bin" % (st, en))
        print("解密扇区 0x%X..0x%X (%d B)" % (st, en, (en - st) * SECTOR))
        decrypt_range(st, en - st, dst)
        print("  -> %s  %d B" % (dst, dst.stat().st_size))
        dump.close()
        return 0

    parts = read_partitions(dump)
    if a.part:
        parts = [p for p in parts if p["name"] == a.part]
        if not parts:
            print("找不到分区 %s" % a.part, file=sys.stderr)
            return 2
    elif not a.all:
        print("有效分区:")
        for p in parts:
            print("  %-10s start=0x%06X count=0x%06X  %.1f MiB  type=%d"
                  % (p["name"], p["start"], p["count"], p["count"] * 512 / 1048576, p["type"]))
        dump.close()
        return 0

    for p in parts:
        dst = outdir / ("%s.img" % p["name"])
        print("解密 %s  0x%X..0x%X  %.1f MiB -> %s"
              % (p["name"], p["start"], p["start"] + p["count"],
                 p["count"] * 512 / 1048576, dst.name))
        decrypt_range(p["start"], p["count"], dst)
        print("   完成 %d B" % dst.stat().st_size)

    dump.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
