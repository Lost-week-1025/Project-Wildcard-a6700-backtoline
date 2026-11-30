# Safety Guarantees & Zero-Flash Architecture

Project Wildcard a6700 is engineered around one non-negotiable rule: **zero permanent flash writes**.

---

## 1. 100% Zero-Flash RAM-Only Design
- **Never modifies permanent storage:** Zero writes to `/dev/nflash*`, `/cp/cpapp-b.bin`, `/usr/lib/appFw.so`, `/setting/BACKUP.BIN`, or any `.uxc` menu file.
- **Zero flash-writer binaries in repo:** Automated CI and `--doctor` scan the repository tree to guarantee no flash-writing binaries exist anywhere.
- **Zero CP executable code patches:** Coprocessor updates touch only volatile data tables in CP RAM (`Lmat` / `Chroma` / sensor window / VDF display de-squeeze tables).
- **Instant full firmware revert:** Removing the NP-FZ100 battery for 10 seconds clears both AP Linux RAM and CP sensor RAM back to stock firmware while leaving your personal settings, custom buttons, My Menu, Memory Recall presets, and user LUTs untouched (**NOT a factory reset**).

---

## 2. Multi-Layer Preflight Verification (Fail-Closed)
Every load session enforces multiple checks before a single byte of camera RAM is touched:

1. **Incompatible Camera Blocklist (Host-Side):** Before sending any USB packet, the host runner passively checks connected Sony USB PIDs and refuses to run if an older BIONZ X Sony body is detected (`a6400`, `a6600`, `a6100`, `a7 III`, `a7C`).
2. **Offline Payload Integrity (Host-Side):** Every `.so` payload is checked against `payloads/manifest.json` for exact SHA-256 hash, valid 64-bit little-endian AArch64 `ET_DYN` ELF header, non-zero `DT_INIT`, `DT_NEEDED == 0` (100% freestanding), size `< 65,536 B`, and zero forbidden flash paths.
3. **SHA-256 Staging Readback (USB Transport):** Each `.so` is staged to `/tmp/jiritsu/stage.so`, read back in full, and verified against its exact SHA-256 hash before triggering `/tmp/jiritsu/libJit.so`. All temporary files in `/tmp/jiritsu/` are deleted in the exact same USB session.
4. **Live On-Camera Firmware v2.00 Verification (Camera-Side):** Inside camera RAM, every module verifies exact on-disk SHA-256 digests of `/usr/lib/appFw.so`, `/libsencore.so`, `/libmpr.so`, `/libJiritsu.so`, CP code pages, and every target byte before modifying RAM. If any byte differs from stock **ILCE-6700 Firmware v2.00**, it aborts cleanly with `0` bytes changed.

---

## 3. Runtime Safety Guards
- **Built-in 4K Frame-Rate Guard:** While **4K Open Gate (3:2)** is ON, unsupported `30p / 60p / 100p / 120p` options are automatically hidden inside Sony's `Rec Frame Rate` menu. Attempting to enable Open Gate while already on an unsupported frame rate refuses safely with **`Use 24p`** / **`Use 25/50p`** instead of crashing.
- **Safe macOS SD Card Unmount:** Before detaching Apple's USB mass-storage driver, the runner walks macOS's full I/O Registry (`ioreg`, including USB-C hubs/docks) and runs `diskutil unmountDisk` cleanly (aborting safely if Finder, Photos, or Image Capture is actively using the card).
- **Reproducible Windows WinUSB Helper:** Zero opaque `.exe` files are committed to Git. Official Release ZIPs bundle `windows/bin/wdi-simple.exe` compiled transparently in GitHub Actions from Pete Batard's official `pbatard/libwdi` tag `v1.5.1` (LGPL-3.0).

---

## 4. Building All 20 Payloads From Source
Every `.so` module in `payloads/` is compiled with `-Wall -Wextra -Werror`, `DT_NEEDED = 0`, `0 R_AARCH64_GLOB_DAT`, and `< 64 KiB` from the freestanding C sources in `src/` using Zig 0.13+:

```bash
python3 src/build.py
python3 runner/a6700_ram_runner.py --dry-run
python3 -m unittest discover -s tests -v
```
