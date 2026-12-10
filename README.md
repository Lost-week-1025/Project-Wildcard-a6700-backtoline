# kits · 可分发套件归档

> 本目录存放**打包好可以直接发给别人的套件**。
> 每个套件有自己的 README，这里只做索引与状态标注。

> ⚠️ **本目录已剔除官方更新包衍生的固件内容**（`nflasha8_official.img` 及其中解出的 11 个 CP 文件）。
> 保留的是：**设备 dump**（`/setting`）、**密钥材料**、**脚本**、**哈希与字段对照表**。
> 需要官方镜像时，请自行从官方更新包解出并核对 `kits\A6700-nflasha8-kit\official\*.sha256`。


---

## 一 · 套件一览

| 套件 | 文件 | 大小 | 内容 | 状态 |
|---|---:|---:|---|---|
| `A6700-baseline-kit\` | 14 | 0.7 MB | 密钥 + 官方镜像哈希 + 22 扇区补丁 + 脚本 | 可用 |
| `A6700-nflasha8-kit\` | 9 | 0.2 MB | **仅脚本与哈希**；官方镜像需自备 | 可用 |
| `A6700-setting-and-cp-delivery\` | 6 | 0.1 MB | **仅 4 个工具**；`/setting` dump 已移除（原件在仓库外） | 已交付 |
| `PR-wildcard-cp-restore\` | 7 | 0.05 MB | **PR 附件**：出厂 unit0/unit1 + 受影响态 + 28 字节差异表 | 待发出 |

---

## 二 · A6700-baseline-kit

发给「需要恢复基线」的人。**含密钥**，外发前确认对象。

```
key\       partition_key_a6700.txt / esram_a6700.bin / bootrom
official\  nflasha15 / nflasha5 官方镜像哈希
patches\   22 扇区补丁（旧版基线表）
scripts\   decrypt_emmc.py / make_baseline_patch.py / build_field_model.py
```

⚠️ 补丁是**旧版 22 扇区表**；设备实际差异现在是 80 扇区，需重跑生成。

---

## 三 · A6700-nflasha8-kit

用于 **CP 分区（nflasha8）** 的核对与恢复。

```
official\nflasha8_official.img   25,008,128 B   sha256 f12fa369…a91ed
scripts\nf8.py                   decrypt / encrypt / diff / patch
scripts\fat_compare.py           按文件比对 FAT
scripts\find_block.py            按哈希搜块（注意 --align 1）
key\
```

**两个致命细节**（README 里也写了）：

1. AES-XTS 要传**完整 64 字节**密钥，用 `key[:32]` 会变 AES-128 解出乱码
2. 索引表偏移 A6700 是 `0x243B0`（7M4 是 `0x239B0`）

---

## 四 · 需要的东西

给 Kazu 那类的协助请求准备的交付包，已完成使命。

```
nflasha2\   BACKUP.BIN / BACKUP.BAK / nflasha2.img（解密后 /setting）
nflasha8\   CPAPP-B.BIN 等 11 个 stock CP 文件 + 官方镜像
tools\      nf8.py / fat_compare.py / find_block.py / bk4_diff.py
```

**关键结论已更正**：`91d5e040…` 那个 8192 B 块**确实在** `BACKUP.BIN @0x1B2140`。
最初报「未找到」是搜索工具缺陷（按 512 步长，而该偏移 `% 512 = 320`，非扇区对齐）。

---

## 五 · 与 rollback-2026-12-09 的关系

`rollback-2026-12-09\` 是**本次回滚全过程**的完整记录包（123 文件），
本目录的套件是从中派生出来的**面向他人的分发件**。

两者不要混：记录包留档，套件外发。

---

## 六 · 不要把整包外发的部分

```
rollback-2026-12-09\        含全部记录与密钥
A6700-baseline-kit\key\     含分区密钥
A6700-setting-and-cp-delivery\nflasha2\         是整台设备的 /setting 内容（含设置数据）
```

外发前逐项确认，只给对方需要的目录。
