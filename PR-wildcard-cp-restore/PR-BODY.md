# [Issue] CP unit 0 left in a third state after "Restore Creative Looks"

**Suggested title:** `CP unit 0 can be left in a third state after "Restore Creative Looks", blocking all later installs`

---

## Environment

| Item | Value |
|---|---|
| Camera | Sony ILCE-6700 (a6700) |
| Firmware | v2.00 |
| OS | Windows (USB via WinUSB/libusb) |
| Route used | RAM-only look install, then **Restore Creative Looks** |

---

## Describe the bug

After installing a Creative Look variant and then running **Restore Creative Looks**,
the in-camera receipt reports `RESTORE_STOCK_OK` and the CP RAM probe reports
`51/51 cells STOCK` — but CP parameter unit 0 is **not** back to its factory value.

It ends up in a state that is *neither* factory *nor* FL23-installed. Any subsequent
look installation is then rejected during preflight:

```
FL23 CP parameter content does not match a verified version
(parameter group 0, 8192 bytes)
```

Re-running Restore does not change unit 0, and a normal power cycle does not recover it.
The device is effectively stuck: it cannot install, and self-restore does not fix it.

---

## To reproduce

1. Install any Creative Look variant (FL23 / FUJI / Leica …)
2. Run **Restore Creative Looks** → observe `RESTORE_STOCK_OK`
3. Read CP unit 0 (`0x603/0x40`, `key 0x02A40001`, 8192 B) and hash it
4. Attempt another install → preflight fails

---

## Expected behavior

After a successful restore, unit 0 should hash to the factory value, and a subsequent
install should pass preflight.

---

## Evidence

Three distinct SHA-256 values for the same 8192-byte block:

| State | SHA-256 |
|---|---|
| Factory | `91d5e04018cacae6afa1e16c19157ebcd72c7833a5de0d0c220bc963c22c066c` |
| FL23-installed | `73110eca7ea9b154508bd85b30b7774edaa02af8b67832f4ce6854337033cb02` |
| **Observed after Restore** | `7d79f81657ff2143dc620ecb056093d8214f0d6536375cf139807eabd7939d08` |

CP unit 1 (`key 0x02A4000D`) was never affected — it stayed at
`64ceb9aa0279493eff598cc37e024b51e1573f678f73bdaf2c878f6147d9b209` throughout.

### Residual deviation: 28 bytes / 6 runs

```
offset          factory                              after Restore
0x1950-0x1952   e5 ff 09                             00 00 00
0x1954-0x1956   e5 ff 09                             00 00 00
0x1958-0x195F   c0 ff c0 ff c0 ff c0 ff              00 00 00 00 00 00 00 00
0x1990-0x1992   d9 ff 0b                             00 00 00
0x1994-0x1996   d9 ff 0b                             00 00 00
0x1998-0x199F   c0 ff c0 ff c0 ff c0 ff              00 00 00 00 00 00 00 00
```

Interpreted as signed 16-bit, these are two 16-byte fixed-point coefficient groups:

```
0x1950:  [-27, 9, -27, 9, -64, -64, -64, -64]    -> all zeros
0x1990:  [-39, 11, -39, 11, -64, -64, -64, -64]  -> all zeros
```

### It is an in-place zeroing, not an appended record

- Block length unchanged (8192 both sides)
- Common prefix 6480 B, common suffix 1632 B, **shift = 0**
- 8164 / 8192 bytes identical when aligned

So there is no extra record to remove — two coefficient groups simply end up zeroed.

---

## Likely root cause

`src/a6700_cc_restore_stock.c` documents its own scope as:

```
3. Restores sparse 14-byte Chroma (0x02A40001) & Matrix (0x02A4000D)
   Creative Look pmaps to stock.
4. Zeroes all 6 clean aux descriptors desc[2,12,9,19,3,13],
   Chroma slots 22..29 (512 B)
```

That covers the **look / aux / chroma surface** — which is exactly why the CP RAM probe
correctly reports `51/51 STOCK`. The two groups at `0x1950` and `0x1990` sit outside that
surface and never get set back to their factory constants.

Because they live in a **Backup parameter group** rather than the RAM look table,
the camera does not repopulate them from RAM on shutdown — so the deviation survives
power cycles.

---

## Suggested fix

Two options, in order of robustness:

### Option A (recommended): restore the full 8192 B block

Write the factory 8192 B block to `key 0x02A40001` via the camera's own backup command
(`0x603/0x41`) — the same channel FL23 installation uses. That makes unit 0 byte-identical
to factory regardless of which sub-regions drifted.

```c
/* after the existing restore steps */
if (!cp_unit0_equals(FACTORY_SHA256)) {
    cp_backup_write(0x02A40001, FACTORY_UNIT0, 8192);   /* 0x603/0x41 */
    if (!cp_unit0_equals(FACTORY_SHA256)) return ERR_UNIT0_NOT_RESTORED;
}
```

### Option B (minimal): patch just the two coefficient groups

Keep the current path and additionally write these back:

```
0x1950: e5 ff 09 00 e5 ff 09 00 c0 ff c0 ff c0 ff c0 ff
0x1990: d9 ff 0b 00 d9 ff 0b 00 c0 ff c0 ff c0 ff c0 ff
```

Simpler, but assumes nothing else can drift in future variants.

### Either way: fail loudly

A restore that prints `RESTORE_STOCK_OK` while leaving the device in an install-blocking
state is the worst outcome. It would help to compare unit 0 against the factory hash before
reporting success, and to surface a clear error otherwise.

---

## Where the factory block can be obtained

**From the device itself** — no external data needed. `/setting/BACKUP.BIN` (nflasha2, FAT12)
contains a byte-exact copy of the factory 8192 B block at file offset `0x1B2140`:

```
sha256(BACKUP.BIN[0x1B2140 : 0x1B2140 + 8192]) == 91d5e040…c22c066c   ✅
```

> Note: `0x1B2140 = 1,777,984`, and `% 512 == 320` — the block is **not sector-aligned**.
> A search stepping in 512-byte increments will miss it; use byte-wise search.

---

## How to verify a fix

1. Put the camera in the affected state (install → restore)
2. Read unit 0 twice → expect `7d79f816…`
3. Apply the fix, read again → expect `91d5e040…`
4. **Power cycle normally**, read again → still `91d5e040…`
5. Attempt an install → should pass preflight

Reads use `0x603/0x40`; the response is a 4-byte status header followed by the block,
and a terminator read is required when the body length is a multiple of 512.

---

## Additional context

- After a service session the camera drops to **`054C:096F` (HID)**; unplug/replug to get `0E76` back
- The runner needs `--clean` (clears `/tmp/jiritsu/libJit.so`) before each run, otherwise it refuses
- Executing any payload rewrites `file 0`; snapshot and restore it around the session

---

## Attachments

A small bundle is attached with:

| File | Size | Contents |
|---|---:|---|
| `stock_unit0.bin` | 8,192 B | factory CP unit 0 (target state) |
| `observed_unit0.bin` | 8,192 B | unit 0 as read after Restore (third state) |
| `stock_unit1.bin` | 28,672 B | factory CP unit 1 (unaffected, for comparison) |
| `diff_28bytes.txt` | 1,183 B | byte-level deviation table + int16 interpretation |
| `hashes.txt` | 437 B | SHA-256 manifest |

All of it comes from a single device on firmware v2.00. No firmware package content is included.
If you'd rather not receive binary blocks, the attachment is optional — the offset and hash in
"Where the factory block can be obtained" are enough to reproduce on your own device.

---

## Scope

This report is about **restore completeness**, not about the feature itself.
The look installation path worked as documented; only the restore path leaves a residue.
