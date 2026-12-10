# nflasha8（CP 分区）核对与恢复 · 工具包

> **本包不含官方镜像。** 需要你自己从官方 v2.00 更新包解出 `nflasha8`。
> 包内只有脚本、密钥材料与官方镜像的期望哈希。

---

## 一 · nflasha8 是什么

| 项 | 值 |
|---|---|
| 起始扇区 | **`0x0EC000`**（966,656） |
| 分区大小 | 64 MiB（131,072 扇区） |
| 官方镜像 | 25,008,128 B（48,844 扇区） |
| 期望 sha256 | **`f12fa3699da841786b9d55314c7e05c8fa27c2d1b60a0274e40026b4399a91ed`** |
| 文件系统 | FAT12，簇 16 KB |

内容（12 个文件）：`CPIMG.DAT`、`CPAPP-B.BIN`（CP 应用本体）以及
`MIS.BIN` / `OLDAMTCL.BIN` / `SYSSOUND.BIN` / `DMMCFG.BIN` / `DGU.BIN` /
`MINI_LDR.BIN` / `LOADER~1.BIN` / `PCIE_P~1.BIN` / `TOMCO.TXT`。

> 设备上可能多一个自建的 `NOR_LDR.IMG`。

---

## 二 · 加密

```
算法      AES-256-XTS（64 字节密钥）
tweak     绝对扇区号，小端 16 字节
```

密钥重建：

```python
pad = bootrom[0xB800:0xBC00]
idx = [u32le(esram[0x243B0 + 4*i]) >> 16 for i in range(64)]
key = bytes(pad[i] for i in idx)        # 64 B
```

> ⚠️ **两个致命细节**
> 1. 必须传**完整 64 字节**；用 `key[:32]` 会变成 AES-128-XTS，解出来是乱码
> 2. 索引表偏移 A6700 是 **`0x243B0`**（7M4 是 `0x239B0`）

---

## 三 · 你需要自备什么

| 材料 | 从哪来 |
|---|---|
| `nflasha8_official.img` | 官方 `BODYDATA.DAT` → 解包 → `0700_part_image/dev/nflasha8` |
| 设备侧 nflasha8 内容 | 整盘 dump 的 `0x0EC000` 起 48,844 扇区，或分区读取 |

官方包解出后先核对哈希：

```bash
certutil -hashfile nflasha8_official.img SHA256
# 应为 f12fa3699da841786b9d55314c7e05c8fa27c2d1b60a0274e40026b4399a91ed
```

---

## 四 · 三步流程

```bash
# ① 从整盘 dump 解出设备侧明文
python scripts/nf8.py decrypt --dump <整盘dump.bin> --out device.img

# ② 与官方基线比对（扇区级 + 字节级）
python scripts/nf8.py diff --official <你解出的>nflasha8_official.img --device device.img

# ③ 若需恢复，生成密文补丁
python scripts/nf8.py patch --official <...> --device device.img --out patch/nf8_restore
```

`diff` 会在字节差异正好 8192 时打印「★ 正好 8192 B」。

按文件层面区分「文件被改」还是「FAT 元数据变动」：

```bash
python scripts/fat_compare.py <官方镜像> device.img
```

---

## 五 · 补丁体积与拆批

| 差异量 | 补丁大小 | 投递 |
|---|---:|---|
| 8192 B（16 扇区） | 8,192 B | ✅ 一次 |
| ≤ 128 扇区 | ≤ 65,536 B | ✅ 一次 |
| 更多 | — | ⚠ 需拆批，每批 ≤ 128 扇区 |

---

## 六 · 目录

```
A6700-nflasha8-kit\
├── README.md                          本文件
├── key\
│   ├── partition_key_a6700.txt        已派生 k1/k2 + table_off
│   ├── esram_a6700.bin                190,464 B 密钥索引来源（dump）
│   └── CXD90057_Mira_0xFFFF0000.bin   49,152 B bootrom（第三方公开资料）
├── official\
│   └── nflasha8_official.img.sha256   期望哈希（镜像需自备）
└── scripts\
    ├── nf8.py                         decrypt / diff / patch / encrypt
    ├── fat_compare.py                 按文件比对
    ├── find_block.py                  按哈希搜块（注意 --align 1）
    └── bk4_diff.py                    判断原地改写 vs 插入
```

---

## 七 · 写在最后

**不含任何索尼固件内容**，只提供方法、参数与哈希。

```
写入 eMMC 有风险，且可能影响保修。
救砖只能提供"机会"，不构成承诺。
```
