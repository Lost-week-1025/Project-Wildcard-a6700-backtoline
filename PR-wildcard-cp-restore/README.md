# PR 附件 · Project-Wildcard-a6700 CP unit0 恢复数据

> 配套文稿：`PR-BODY.md`（**Issue 版**，可直接贴到 GitHub 新建 Issue）
> 用途：让对方能**独立复现**「Restore 后 unit0 停在第三种状态」并验证修法。

---

## 一 · 三个 8 KB / 28 KB 块

| 文件 | 大小 | SHA-256 | 是什么 |
|---|---:|---|---|
| **`stock_unit0.bin`** | 8,192 B | `91d5e04018cacae6afa1e16c19157ebcd72c7833a5de0d0c220bc963c22c066c` | **出厂 unit0**（目标态） |
| `observed_unit0.bin` | 8,192 B | `7d79f81657ff2143dc620ecb056093d8214f0d6536375cf139807eabd7939d08` | Restore 之后的实际态（第三种） |
| `stock_unit1.bin` | 28,672 B | `64ceb9aa0279493eff598cc37e024b51e1573f678f73bdaf2c878f6147d9b209` | 出厂 unit1（全程未受影响，对照用） |

读取方式：`0x603/0x40`，`key` 分别为 `0x02A40001`（unit0）与 `0x02A4000D`（unit1）。
返回是 **4 字节状态头 + 内容**；体长为 512 倍数时还要读一次 terminator。

---

## 二 · 差异只有 28 字节 / 6 段

`diff_28bytes.txt` 是纯文本对照表。摘要：

```
offset          factory                              after Restore
0x1950-0x1952   e5 ff 09                             00 00 00
0x1954-0x1956   e5 ff 09                             00 00 00
0x1958-0x195F   c0 ff c0 ff c0 ff c0 ff              00 00 00 00 00 00 00 00
0x1990-0x1992   d9 ff 0b                             00 00 00
0x1994-0x1996   d9 ff 0b                             00 00 00
0x1998-0x199F   c0 ff c0 ff c0 ff c0 ff              00 00 00 00 00 00 00 00
```

按 int16 解读是两个 16 字节定点系数组：

```
0x1950:  [-27, 9, -27, 9, -64, -64, -64, -64]    -> 全 0
0x1990:  [-39, 11, -39, 11, -64, -64, -64, -64]  -> 全 0
```

**长度不变、共同前缀 6480 B、共同后缀 1632 B、shift = 0**
→ 原位清零，不是追加。所以不需要"删一条记录"，只需把这两组写回。

---

## 三 · 复现步骤

```python
# 1) 读 unit0 两次，要求一致
a = cp_cmd(0x40, 0x02A40001); b = cp_cmd(0x40, 0x02A40001)
assert a == b and len(a) == 8192

# 2) 与 stock_unit0.bin 对比
import hashlib
h = hashlib.sha256(a).hexdigest()
# 期望：7d79f816…（第三种）或 91d5e040…（已恢复）

# 3) 写回出厂块，走相机自己的 Backup 写命令
cp_cmd(0x41, 0x02A40001, open("stock_unit0.bin","rb").read())

# 4) 回读校验
assert hashlib.sha256(cp_cmd(0x40, 0x02A40001)).hexdigest() == \
       "91d5e04018cacae6afa1e16c19157ebcd72c7833a5de0d0c220bc963c22c066c"

# 5) 正常关机 → 开机 → 再读一次，仍应为 91d5e040…（持久化）
```

---

## 四 · 出厂块的另一个来源（设备自带）

不需要外部数据也能拿到出厂块 —— 相机自己的 `/setting/BACKUP.BIN`
（nflasha2，FAT12）里有一份逐字节相同的副本：

```
sha256(BACKUP.BIN[0x1B2140 : 0x1B2140 + 8192]) == 91d5e040…c22c066c   ✅
```

> ⚠️ `0x1B2140 = 1,777,984`，**对 512 取模 = 320，不是扇区对齐**。
> 按 512 字节步长搜索会漏掉，必须逐字节或至少 16 字节步长。

---

## 五 · 可以直接引用的对照值

| 状态 | SHA-256 |
|---|---|
| 出厂 | `91d5e04018cacae6afa1e16c19157ebcd72c7833a5de0d0c220bc963c22c066c` |
| FL23 已装 | `73110eca7ea9b154508bd85b30b7774edaa02af8b67832f4ce6854337033cb02` |
| **Restore 之后（第三种）** | `7d79f81657ff2143dc620ecb056093d8214f0d6536375cf139807eabd7939d08` |
| unit1（全程不变） | `64ceb9aa0279493eff598cc37e024b51e1573f678f73bdaf2c878f6147d9b209` |

---

## 六 · 目录

```
PR-wildcard-cp-restore\
├── PR-BODY.md           Issue 正文（直接贴 GitHub）
├── README.md            本文件
├── stock_unit0.bin      8,192 B   出厂 unit0  ★
├── observed_unit0.bin   8,192 B   Restore 后实际态
├── stock_unit1.bin     28,672 B   出厂 unit1（对照）
├── diff_28bytes.txt     28 字节差异表
└── hashes.txt           全部哈希
```

---

## 七 · 这些数据的性质

`stock_unit0.bin` / `stock_unit1.bin` 是**从设备读取的参数块**
（`0x603/0x40` 读出，或从设备自己生成的 `/setting/BACKUP.BIN` 中切出），
**不是索尼固件包体内容**。

`observed_unit0.bin` 是同一台设备在受影响状态下的读取结果。

若对方希望避免接收任何厂商数据，可用第四节的方法在他们自己的设备上取。
