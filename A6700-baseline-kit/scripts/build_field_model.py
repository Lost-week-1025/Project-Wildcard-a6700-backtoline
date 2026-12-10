#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""build_field_model.py -- 建立字段级模型（统一三重坐标 + 语义 + 来源）。

为什么需要
    现在只知道"nflasha15 差 9 字节、nflasha5 差 21 字节"。
    但要做得更细，每个字节都得能回答四个问题：
        ① 它在镜像里的偏移是多少？
        ② 它在分区里的偏移是多少？
        ③ 它落在哪个**绝对扇区**的哪个字节？
        ④ 它是谁改的、叫什么、用途是什么？

数据源
    POWERFUL 0.5.5   data/a6700-2.00.json   （562 条 edits）
    FireHydrant      plan.h 里的 tables      （180 个站点）
    我们的差异        官方基线 vs 12-03 解密镜像

产物
    _data\\a6700_fields.json    字段模型（机器可读）
    _data\\a6700_fields.md      字段表（人可读）
"""
from __future__ import annotations

import json
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from ext2tool import Ext2  # noqa: E402

POWERFUL = Path(r"E:\Agent\CXDD90057-6700-FP\Powerful6700-0.5.5-Windows-x64\Powerful6700"
                r"\_internal\a6700_unlock\data\a6700-2.00.json")
FH_ROOT = Path(r"D:\Agent\FireHydrant_CineEI_RAMPATCH_20261025"
               r"\FireHydrant_CineEI_RAMPATCH_20261025\FireHydrant")
PLAIN = Path(r"E:\Agent\CXDD90057-6700-FP\_unpacked\a6700_fdat_plain.bin")
WILDCARD = Path(r"E:\Agent\CXDD90057-6700-FP\Project-Wildcard-a6700-main\Project-Wildcard-a6700-main\src\a6700_features_spec.h")
# ELF 段映射：第二 LOAD 段 p_offset=0x04489AA0 / p_vaddr=0x04499AA0
SEG2_OFF, SEG2_VA = 0x04489AA0, 0x04499AA0
def off2va(off: int) -> int:
    return off + (SEG2_VA - SEG2_OFF) if off >= SEG2_OFF else off
DEC = Path(r"D:\A6700-FB\dump\dec")
IMG15 = DEC / "nflasha15.img"
OUT_DIR = HERE.parent / "_data"

TAR_BASE = 1_253_888
PART_START = {"nflasha15": 0x1BE000, "nflasha5": 0x41800}
PART_IMAGE = {"nflasha15": "app", "nflasha5": "wbi"}


# ---------------------------------------------------------------- 工具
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


def appfw_block_map() -> list[int]:
    """appFw.so 的块列表（文件块序号 -> 分区内块号）。"""
    fs = Ext2(IMG15)
    ino = fs.lookup("/lib/appFw.so")
    node = fs.inode(ino)
    bs = fs.block_size
    ptrs = list(node["block"][:12])
    per = bs // 4
    if node["block"][12]:
        ptrs += list(struct.unpack_from("<%dI" % per, fs.read_block(node["block"][12]), 0))
    if node["block"][13]:
        p = fs.read_block(node["block"][13])
        for j in range(per):
            b2 = struct.unpack_from("<I", p, 4 * j)[0]
            if b2:
                ptrs += list(struct.unpack_from("<%dI" % per, fs.read_block(b2), 0))
    if node["block"][14] and len(ptrs) * bs < node["size"]:
        p = fs.read_block(node["block"][14])
        for j in range(per):
            b2 = struct.unpack_from("<I", p, 4 * j)[0]
            if not b2:
                continue
            p2 = fs.read_block(b2)
            for k in range(per):
                b3 = struct.unpack_from("<I", p2, 4 * k)[0]
                if not b3:
                    continue
                ptrs += list(struct.unpack_from("<%dI" % per, fs.read_block(b3), 0))
                if len(ptrs) * bs >= node["size"]:
                    break
            if len(ptrs) * bs >= node["size"]:
                break
    fs.f.close()
    return ptrs, bs


def fh_sites() -> list[dict]:
    BLOCK = re.compile(r"static const struct (\w+) (\w+)\[[^\]]*\]\s*=\s*\{(.*?)\r?\n\};", re.S)
    EB = re.compile(r"\{\s*0x([0-9A-Fa-f]{5,9})(?:ull|u)?\s*,\s*\{([^}]*)\}")
    EW = re.compile(r"\{0x([0-9A-Fa-f]{5,9})[^,]*,\s*0x[0-9A-Fa-f]+[^,]*,\s*0x[0-9A-Fa-f]+")
    out = []
    for plan in sorted(FH_ROOT.rglob("plan.h")):
        text = plan.read_text(encoding="utf-8", errors="replace")
        step = plan.parent.name
        for _t, table, body in BLOCK.findall(text):
            low = table.lower()
            if low.startswith("guard"):
                for m in EB.finditer(body):
                    out.append(dict(step=step, table=table, addr=int(m.group(1), 16), kind="guard"))
            elif low in ("site", "sites", "pair", "pairs", "group", "groups", "word", "words"):
                for m in EW.finditer(body):
                    out.append(dict(step=step, table=table, addr=int(m.group(1), 16), kind="write"))
    return out


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    # 1) 我们已知的实际差异（分区内偏移）
    idx = tar_index(PLAIN)
    diffs: dict[str, set[int]] = {}
    for part in ("nflasha15", "nflasha5"):
        boff, bsize = idx["0700_part_image/dev/" + part]
        with open(PLAIN, "rb") as f:
            f.seek(boff)
            base = f.read(bsize)
        cur = (DEC / ("%s.img" % part)).read_bytes()
        n = min(len(cur), len(base))
        diffs[part] = {i for i in range(n) if base[i] != cur[i]}
    print("实际差异：nflasha15=%d  nflasha5=%d"
          % (len(diffs["nflasha15"]), len(diffs["nflasha5"])))

    # 2) appFw 块映射
    ptrs, bs = appfw_block_map()
    def app_img2part(img_off: int) -> int | None:
        blk = img_off // bs
        if blk >= len(ptrs) or ptrs[blk] == 0:
            return None
        return ptrs[blk] * bs + (img_off % bs)

    fields = []

    # 3) POWERFUL 的编辑
    if POWERFUL.is_file():
        d = json.loads(POWERFUL.read_text(encoding="utf-8"))
        for e in d.get("edits", []):
            img = e.get("image")
            off = e.get("offset")
            if not isinstance(off, int):
                continue
            rec = dict(
                source="powerful",
                source_id=e.get("id"),
                feature=e.get("feature"),
                purpose=e.get("purpose"),
                image=img,
                image_offset=off,
                elf_va=(off2va(off) if img == "app" else None),
                width=1,
                enabled=e.get("enabled"),
                disabled=e.get("disabled"),
            )
            if img == "app":
                po = app_img2part(off)
                if po is not None:
                    rec["partition"] = "nflasha15"
                    rec["partition_offset"] = po
                    rec["absolute_sector"] = PART_START["nflasha15"] + po // 512
                    rec["byte_in_sector"] = po % 512
                    rec["changed_on_camera"] = po in diffs["nflasha15"]
            elif img == "wbi":
                rec["partition"] = "nflasha5"
                rec["partition_offset"] = off
                rec["absolute_sector"] = PART_START["nflasha5"] + off // 512
                rec["byte_in_sector"] = off % 512
                rec["changed_on_camera"] = off in diffs["nflasha5"]
            fields.append(rec)

    # 4) FireHydrant 的站点（appFw VMA）
    fh = fh_sites()
    seen = set()
    for s in fh:
        a = s["addr"]
        if a in seen:
            continue
        seen.add(a)
        po = app_img2part(a)
        rec = dict(
            source="firehydrant",
            source_id="%s/%s" % (s["step"], s["table"]),
            feature="cine_ei",
            purpose="CineEI 站点（运行期补丁）",
            image="app",
            image_offset=a,
            width=1,
        )
        if po is not None:
            rec["partition"] = "nflasha15"
            rec["partition_offset"] = po
            rec["absolute_sector"] = PART_START["nflasha15"] + po // 512
            rec["byte_in_sector"] = po % 512
            rec["changed_on_camera"] = po in diffs["nflasha15"]
        fields.append(rec)

    # 4b) Project-Wildcard 的字节补丁表（115 条，VA 坐标）
    if WILDCARD.is_file():
        import re as _re
        _t = WILDCARD.read_text(encoding="utf-8", errors="replace")
        _m = _re.search(r"FEAT_BYTE_PATCHES\[.*?\]\s*=\s*\{(.*?)\n\};", _t, _re.S)
        if _m:
            for _r in _re.findall(r"0x([0-9A-Fa-f]+)ULL\s*,\s*(\d)U\s*,\s*0x([0-9A-Fa-f]+)U\s*,\s*0x([0-9A-Fa-f]+)U[^/]*/\*\s*(\w+):(\S+?)\s*\*/", _m.group(1)):
                va = int(_r[0], 16)
                off = va - (SEG2_VA - SEG2_OFF) if va >= SEG2_VA else va
                po = app_img2part(off)
                rec = dict(
                    source="wildcard",
                    source_id="%s:%s" % (_r[4], _r[5]),
                    feature=_r[4],
                    purpose="Wildcard 功能位（%s）" % _r[4],
                    image="app",
                    image_offset=off,
                    elf_va=va,
                    enabled=_r[3],
                    disabled=_r[2],
                    width=1,
                )
                if po is not None:
                    rec["partition"] = "nflasha15"
                    rec["partition_offset"] = po
                    rec["absolute_sector"] = PART_START["nflasha15"] + po // 512
                    rec["byte_in_sector"] = po % 512
                    rec["changed_on_camera"] = po in diffs["nflasha15"]
                fields.append(rec)

    # 5) 实际差异里没有被任何工具认领的
    claimed15 = {f["partition_offset"] for f in fields
                 if f.get("partition") == "nflasha15" and f.get("changed_on_camera")}
    claimed5 = {f["partition_offset"] for f in fields
                if f.get("partition") == "nflasha5" and f.get("changed_on_camera")}
    for part, claimed in (("nflasha15", claimed15), ("nflasha5", claimed5)):
        for po in sorted(diffs[part] - claimed):
            fields.append(dict(
                source="unknown",
                source_id=None,
                feature=None,
                purpose="未被任何已知工具认领",
                image=PART_IMAGE[part],
                partition=part,
                partition_offset=po,
                absolute_sector=PART_START[part] + po // 512,
                byte_in_sector=po % 512,
                width=1,
                changed_on_camera=True,
            ))

    # 6) 输出
    model = dict(
        device="a6700",
        firmware="2.00",
        generated_from=dict(
            powerful=str(POWERFUL),
            firehydrant=str(FH_ROOT),
            baseline=str(PLAIN),
        ),
        totals=dict(
            fields=len(fields),
            powerful=sum(1 for f in fields if f["source"] == "powerful"),
            firehydrant=sum(1 for f in fields if f["source"] == "firehydrant"),
            wildcard=sum(1 for f in fields if f["source"] == "wildcard"),
            unknown=sum(1 for f in fields if f["source"] == "unknown"),
            changed_on_camera=len({(f.get("partition"), f["partition_offset"])
                                    for f in fields if f.get("changed_on_camera")}),
        ),
        fields=fields,
    )
    (OUT_DIR / "a6700_fields.json").write_text(
        json.dumps(model, indent=1, ensure_ascii=False), encoding="utf-8")

    # 人可读表
    lines = ["# a6700 字段模型", "",
             "| 来源 | 名称 | 功能 | 分区 | 绝对扇区 | 扇区内 | 相机上已改 | 用途 |",
             "|---|---|---|---|---:|---:|---|---|"]
    for f in fields:
        if not f.get("partition"):
            continue
        lines.append("| %s | %s | %s | %s | 0x%06X | 0x%03X | %s | %s |" % (
            f["source"], f.get("source_id") or "-", f.get("feature") or "-",
            f["partition"], f["absolute_sector"], f["byte_in_sector"],
            "是" if f.get("changed_on_camera") else "",
            (f.get("purpose") or "")[:44]))
    (OUT_DIR / "a6700_fields.md").write_text("\n".join(lines) + "\n", encoding="utf-8")

    print("\n字段模型")
    print("  总字段 %d" % model["totals"]["fields"])
    print("  POWERFUL   %d" % model["totals"]["powerful"])
    print("  FireHydrant %d" % model["totals"]["firehydrant"])
    print("  Wildcard    %d" % model["totals"]["wildcard"])
    print("  未认领     %d" % model["totals"]["unknown"])
    print("  相机上已改 %d" % model["totals"]["changed_on_camera"])
    print("\n产物")
    print("  %s" % (OUT_DIR / "a6700_fields.json"))
    print("  %s" % (OUT_DIR / "a6700_fields.md"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
