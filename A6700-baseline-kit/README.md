# A6700 基线恢复套件

**A6700（ILCE-6700）固件 v2.00 · 分区密钥与基线补丁**

大小 0.62 MB，共 12 个文件。

---

## 里面有什么

```
key\
  partition_key_a6700.txt            157 B   已派生好的分区密钥（k1 / k2）
  esram_a6700.bin                  190,464 B eSRAM dump（密钥表来源）
  CXD90057_Mira_0xFFFF0000.bin      49,152 B BootROM（密钥表本体）

scripts\
  decrypt_emmc.py                    4,958 B 密钥派生 + 分区解密
  make_baseline_patch.py             5,327 B 生成基线补丁
  build_field_model.py              12,740 B 建立字段模型

data\
  a6700_fields.json                351,787 B 字段模型（854 条）
  scan_report.md                     1,059 B  设备差异清单

patches\
  baseline_patch.bin                11,264 B ★ 22 个扇区的密文（可直接写）
  baseline_patch.json                4,927 B  对应扇区清单与校验值
  restore_patch.bin                 11,264 B  撤销补丁
  restore_patch.json                 2,633 B
```

---

## 密钥（已经给你了）

`key\partition_key_a6700.txt`：

```
k1 162c2a3b4bc10da3ff437bf9699ce0957e4aec7524df1ea5bfad7458f987be01
k2 162c2a3b4bc10da3ff437bf9699ce09517be3b47d4942d325d2a4757ba91c330
```

**这是 128 bit 密钥拆成两半写的**（前半 16 字节 = k1 的前半，跟 k2 前半相同）。
实际 AES-XTS 用的是拼接后的完整密钥 — 脚本里已处理好，不用手动拼。

### 怎么派生的（可复核）

```python
esram = open("key/esram_a6700.bin","rb").read()
brom  = open("key/CXD90057_Mira_0xFFFF0000.bin","rb").read()
pad   = brom[0xB800:0xBC00]                      # 1024 B 置换表
idx   = [int.from_bytes(esram[0x243B0+4*i:0x243B0+4*i+4],"little") >> 16
         for i in range(64)]
key   = bytes(pad[i] for i in idx)               # 64 B（XTS 用前 32 B）
```

> 关键常量：**A6700 的密钥索引表在 `esram[0x243B0]`**
> （注意：7M4 是用 `0x239B0`，两者不同，这是最容易踩的坑）

---

## 分区起始扇区

```
nflasha15   0x1BE000    673,741,824 B   AP 根（/usr，ext2）
nflasha5    0x041800    248,637,568 B   WBI 快照
```

---

## 加解密方式

AES-XTS，**tweak = 绝对扇区号（小端 16 字节）**：

```python
from Crypto.Cipher import AES
ct = AES.new(key[:32], AES.MODE_XTS,
             tweak=sector.to_bytes(16,"little")).encrypt(plain_512B)
```

按扇区独立，16 字节块扩散 —— 所以改哪几个块，只有哪几个块变。

---

## 现成的补丁（最省事）

`patches\baseline_patch.bin` 是 **22 个扇区 × 512 B = 11,264 B** 的**密文**，
按 `baseline_patch.json` 里的 `offset_in_bin` 取出对应扇区，直接写到 `sector` 指定的位置即可。

```json
{
  "total_sectors": 22,
  "key_k1": "162c2a3b...",
  "sectors": [
    {"sector": 302626, "sector_hex": "0x049E22", "changed": true,
     "plain_sha256": "549bbf72...", "cipher_sha256": "0c970740...",
     "offset_in_bin": 0},
    ...
  ]
}
```

每条都带 `cipher_sha256`，写完读回可以逐扇区核对。

> ⚠️ **这 22 个扇区是旧版基线表**。设备实际差异现在是 **80 个扇区**
> （见 `data/scan_report.md`）。要完整回滚得用 `make_baseline_patch.py`
> 按扫描报告重新生成。

---

## 还需要什么

这套件**不含固件镜像**（太大）。要生成补丁，需要：

```
① BODYDATA.DAT（官方 v2.00 原包，自行从索尼官网下载）
   MD5 必须是 92cefb207c53e3ac3f00ee8b3bdb8bd2
② 把脚本里的路径改成你自己的
```

官方镜像解出来后应该核对：

| 文件 | 大小 | SHA256 |
|---|---:|---|
| nflasha15.img | 673,741,824 | `8dfa61a10f3c91f39e13fc640ad022afcd697168a9d3a3d15353a0ad1e70f872` |
| nflasha5.img | 248,637,568 | `f0f728ac06680e9e237383606d3b920ceebc94ee5a6bd5e00eba2929f88eba48` |
| appFw_stock.so | 89,027,992 | `e65fd595052be5d0e98ce8000dfcb94f90a2f8309de70ef140375052009b0ef3` |

---

## 脚本里的硬编码路径（要改）

```python
# decrypt_emmc.py
DUMP    = r"D:\A6700-FB\dump\nflasha_full.bin"      # 你的整盘 dump
ESRAM   = r"D:\A6700-FB\dump\esram_a6700.bin"
BROM    = r"...\CXD90057_Mira_0xFFFF0000.bin"
KEYFILE = r"D:\A6700-FB\dump\partition_key_a6700.txt"
OUTDIR  = r"D:\A6700-FB\dump\dec"

# make_baseline_patch.py
PLAIN   = r"...\_unpacked\a6700_fdat_plain.bin"     # 解包后的 FDAT 载荷
DEC     = r"D:\A6700-FB\dump\dec"
```

---

## 安全红线（务必转告）

1. **绝不写 `nflasha1`（更新器）、`nflasha2`（/setting）** —— 写了基本等于变砖
2. **写 boot0 / boot1 前必须有第二份备份**，且只走 BootROM 串口救
3. 写之前**先确认目标区域是空闲的**
4. 每写一个扇区都要**写台账**（扇区号、原密文、新密文、时间）
5. 写完**立刻读回核对** `cipher_sha256`，不要只看命令返回成功

---

## 免责

```
本套件只提供方法与数据，不保证任何结果。
写入 eMMC 有变砖风险，且可能影响保修。
救砖只能提供"机会"，不构成承诺。
```
