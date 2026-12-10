# A6700 · 设置区与 CP 参数工具包

> **本包只含工具，不含设备 dump。**
> `/setting`（nflasha2）的完整 dump 与 `BACKUP.BIN` 已从仓库移除，
> 原件保存在仓库外：`_out\nflasha2\`、`D:\A6700-FB\dump\nflasha_full.bin`。

---

## 一 · 这个包是干什么的

用于处理**相机 `/setting` 分区（nflasha2）与 CP 参数组**的核对类工具集合。

当初是为了解决一个具体问题：某台相机被第三方工具「恢复出厂外观」后，
CP 参数组 0 停在**第三种状态**，导致之后所有功能安装被预检拒绝。
定位过程需要读 `/setting` 与 `BACKUP.BIN`。

问题已解决，结论见 `docs/120-rollback-worklog-2026-12-09.md`。

---

## 二 · 保留下来的工具

| 工具 | 用途 |
|---|---|
| `nf8.py` | nflasha8（CP 分区）：decrypt / encrypt / diff / patch |
| `fat_compare.py` | FAT12/16 文件系统按文件比对（区分"文件被改"还是"元数据变动"） |
| `find_block.py` | 按哈希前缀在任意文件里搜固定大小块 |
| `bk4_diff.py` | 判断两份文件是**原地改写**还是**插入/删除** |

---

## 三 · 关键参数（不含数据）

| 项 | 值 |
|---|---|
| nflasha2 起始扇区 | `0x00C000`，20 MiB（`/setting`，FAT12） |
| nflasha8 起始扇区 | `0x0EC000`，64 MiB（CP 镜像，FAT12） |
| 加密 | AES-256-XTS，tweak = 绝对扇区号（小端 16 字节） |
| 密钥 | `pad = bootrom[0xB800:0xBC00]`；`idx = [u32le(esram[0x243B0+4i]) >> 16]`；`key = bytes(pad[i])`（64 B） |

**CP 参数组**：

| unit | key | 大小 | 出厂 sha256 |
|---|---|---:|---|
| unit0 | `0x02A40001` | 8,192 B | `91d5e040…c066c` |
| unit1 | `0x02A4000D` | 28,672 B | `64ceb9aa…9b209` |

读写：`0x603/0x40` 读、`0x603/0x41` 写（相机自己的 Backup 命令，非 raw flash）。

---

## 四 · 出厂 8192 B 在哪

在设备自己的 `/setting/BACKUP.BIN`（FAT12）里：

```
sha256(BACKUP.BIN[0x1B2140 : +8192]) == 91d5e040…c22c066c
```

> ⚠️ `0x1B2140 = 1,777,984`，**对 512 取模 = 320，不是扇区对齐**。
> 用 `find_block.py` 时必须 `--align 1`，按 512 步长会漏。

也可以用 `cst-6700-verifier --cp-dump` 直接从相机读（不需要 dump）。

---

## 五 · 怎么用

```bash
# 从任意整盘 dump 解出 nflasha2 明文
python nf8.py decrypt --dump <dump.bin> --out nflasha2.img   # 改 START8 为 0xC000

# 在 BACKUP.BIN 里定位出厂块（逐字节搜）
python find_block.py BACKUP.BIN --hash 91d5e040 --size 8192 --align 1

# 判断两份文件是原地改还是插入
python bk4_diff.py BACKUP.BAK BACKUP.BIN
```

> `nf8.py` 默认目标是 nflasha8（`START8 = 0x0EC000`）。
> 处理 nflasha2 时需把 `START8` 改为 `0x00C000`、块大小改为 20 MiB。

---

## 六 · 目录

```
A6700-setting-and-cp-delivery\
├── README.md              本文件
├── QQ_2026-12-09_*.png    原始协助请求截图
└── tools\
    ├── nf8.py
    ├── fat_compare.py
    ├── find_block.py
    └── bk4_diff.py
```

---

## 七 · 为什么不带 dump

`/setting` 里除了设置备份，还有：

```
DEFDET.BIN   5 MB   逐台工厂标定
PSD.BIN      2.9 MB 逐台标定
BACKUP.BIN   2.3 MB 设置备份
```

这些是**这台机器专有的设备状态**，不是分析结论的一部分。
加上 20.9 MB 的完整分区 dump 对复现没有增量价值（需要的 8 KB 已单独保存），
因此只保留方法与参数。

> 人脸槽 `FACEREC0-7.BIN` 经检查全为零（未录入过），不涉及生物特征。
