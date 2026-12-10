#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""make_baseline_patch.py -- 生成"写回干净基线"的最终产物。

思路
    载荷端不做任何加解密 —— 这里先把 22 个扇区的**最终密文**算好，
    载荷只需要按扇区号把 512 字节写进去。这样载荷极小、无加密依赖、出错面最小。

产物
    baseline_patch.bin   22 × 512 B 的密文（按 manifest 顺序）
    baseline_patch.json  清单：每个扇区的绝对扇区号、目标明文 sha256、密文 sha256

验证
    逐扇区：解密 → 应等于官方基线里对应扇区的内容
"""
from __future__ import annotations

import hashlib
import json
import struct
import sys
from pathlib import Path

PLAIN = Path(r"E:\Agent\CXDD90057-6700-FP\_unpacked\a6700_fdat_plain.bin")
TAR_BASE = 1_253_888
DEC = Path(r"D:\A6700-FB\dump\dec")
OUT_BIN = DEC / "baseline_patch.bin"
OUT_JSON = DEC / "baseline_patch.json"

ESRAM = Path(r"D:\A6700-FB\dump\esram_a6700.bin")
BROM = Path(r"E:\Agent\CXDD90057-6700-FP\ILCE-7M4-RE-main项目对比\ILCE-7M4-RE-main\bootrom\CXD90057_Mira_0xFFFF0000.bin")

TABLE_OFF = 0x243B0
PART_START = {"nflasha15": 0x1BE000, "nflasha5": 0x41800}
TARGETS = ["nflasha15", "nflasha5"]


def build_key() -> bytes:
    esram = ESRAM.read_bytes()
    brom = BROM.read_bytes()
    pad = brom[0xB800:0xBC00]
    idx = [struct.unpack_from("<I", esram, TABLE_OFF + 4 * i)[0] >> 16 for i in range(64)]
    return bytes(pad[i] for i in idx)


def tar_index(path: Path) -> dict[str, tuple[int, int]]:
    idx = {}
    with open(path, "rb") as f:
        pos = TAR_BASE
        while True:
            f.seek(pos)
            h = f.read(512)
            if len(h) < 512 or h == b"\0" * 512:
                break
            name = h[:100].split(b"\0")[0].decode("latin1")
            s = h[124:136].split(b"\0")[0]
            size = int(s.decode(), 8) if s else 0
            idx[name] = (pos + 512, size)
            pos += 512 + size + ((512 - size % 512) % 512)
    return idx


def main() -> int:
    from Crypto.Cipher import AES

    key = build_key()
    idx = tar_index(PLAIN)

    # ① 收集需要改写的扇区及其目标明文
    want: dict[int, bytes] = {}       # 绝对扇区 -> 目标明文
    orig: dict[int, bytes] = {}       # 绝对扇区 -> 当前明文
    for part in TARGETS:
        boff, bsize = idx["0700_part_image/dev/" + part]
        with open(PLAIN, "rb") as f:
            f.seek(boff)
            base = f.read(bsize)
        cur = (DEC / ("%s.img" % part)).read_bytes()
        start = PART_START[part]
        for off in range(min(len(cur), len(base))):
            if base[off] == cur[off]:
                continue
            sec = start + off // 512
            in_sec = off % 512
            if sec not in want:
                po = (sec - start) * 512
                bs = bytearray(base[po:po + 512])
                cs = bytearray(cur[po:po + 512])
                if len(bs) < 512:
                    print("  警告: 扇区 0x%06X 基线切片只有 %d B (part=%s po=%d base=%d)"
                          % (sec, len(bs), part, po, len(base)))
                    bs += bytes(512 - len(bs))
                if len(cs) < 512:
                    cs += bytes(512 - len(cs))
                want[sec] = bytes(bs)
                orig[sec] = bytes(cs)
            if in_sec >= len(want[sec]):
                print("  错误: 索引越界 sec=0x%06X in_sec=%d len=%d part=%s off=%d"
                      % (sec, in_sec, len(want[sec]), part, off))
                continue
            # 用基线值覆盖
            b = bytearray(want[sec])
            b[in_sec] = base[off]
            want[sec] = bytes(b)

    sectors = sorted(want)
    print("需要改写 %d 个扇区" % len(sectors))

    # ② 生成密文
    blob = bytearray()
    manifest = []
    bad = 0
    for sec in sectors:
        tw = sec.to_bytes(16, "little")
        pt = want[sec]
        ct = AES.new(key, AES.MODE_XTS, tweak=tw).encrypt(pt)
        # 立即回验
        back = AES.new(key, AES.MODE_XTS, tweak=tw).decrypt(ct)
        if back != pt:
            print("  扇区 0x%06X 往返失败" % sec)
            bad += 1
        # 确认确实变了
        changed = (orig[sec] != pt)
        blob += ct
        manifest.append(dict(
            sector=sec,
            sector_hex="0x%06X" % sec,
            changed=changed,
            plain_sha256=hashlib.sha256(pt).hexdigest()[:16],
            cipher_sha256=hashlib.sha256(ct).hexdigest()[:16],
            offset_in_bin=len(blob) - 512,
        ))
        print("  扇区 0x%06X  变化=%s  明文 %s  密文 %s"
              % (sec, "是" if changed else "否", manifest[-1]["plain_sha256"], manifest[-1]["cipher_sha256"]))

    OUT_BIN.write_bytes(bytes(blob))
    OUT_JSON.write_text(json.dumps(dict(
        total_sectors=len(sectors),
        total_bytes=len(blob),
        key_k1=key[:32].hex(),
        key_k2=key[32:].hex(),
        sectors=manifest,
    ), indent=2, ensure_ascii=False), encoding="utf-8")

    print("\n产物")
    print("  %s  %d B" % (OUT_BIN, OUT_BIN.stat().st_size))
    print("  %s" % OUT_JSON)
    print("\n往返验证: %s" % ("✅ 全部通过" if bad == 0 else "❌ %d 个失败" % bad))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
