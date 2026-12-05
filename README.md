<div align="center">

# Project Wildcard a6700

**Make your Sony a6700 a Wildcard in 10 seconds.**  
*100% Zero-Flash, RAM-Only Native In-Camera Menus for Sony ILCE-6700 (Firmware v2.00).*

[![Verify & Test](https://github.com/Mehanna98/Project-Wildcard-a6700/actions/workflows/ci.yml/badge.svg)](https://github.com/Mehanna98/Project-Wildcard-a6700/actions/workflows/ci.yml)
[![Build Android APK](https://github.com/Mehanna98/Project-Wildcard-a6700/actions/workflows/build-android.yml/badge.svg)](https://github.com/Mehanna98/Project-Wildcard-a6700/actions/workflows/build-android.yml)
[![Latest Release](https://img.shields.io/github/v/release/Mehanna98/Project-Wildcard-a6700?label=Release&color=2ea44f)](https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest)
![Zero Flash](https://img.shields.io/badge/Flash%20Writes-0%20Bytes%20(RAM--Only)-0969da)
![Firmware](https://img.shields.io/badge/Target-ILCE--6700%20FW%20v2.00-orange)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

<br>

![Sony a6700 3:2 Open Gate & Hardware BIONZ XR Creative Looks Demo](assets/wildcard_opengate_and_looks.gif)

*Real straight-out-of-camera a6700 footage: 16:9 → **3:2 Open Gate (`3840 × 2560`, 10-bit 4:2:2)** followed by live **BIONZ XR Hardware Creative Looks** (Stock, FL2 / FL3, Fujifilm, and Leica — zero LUTs, zero post-processing).*

</div>

---

One 10-second USB plug-in from **Android (USB-OTG)**, **macOS**, or **Windows (Zero Zadig)** installs three native Sony menus directly into camera RAM (**Wild Shooting**, **Wild Looks**, and **Wild Setup**) — giving you instant on-camera toggles for **4K 3:2 Open Gate (`3840 × 2560`, 24p NTSC / 25p & 50p PAL)**, **independent 3:2 Playback Fix**, **Hardware 1.3x Anamorphic De-Squeeze (`2.31:1` on LCD, EVF & HDMI + synced AF boxes)**, **FX30 Cine EI / Cine EI Quick**, **SD Card Speed Bypass**, **Power-Off Shutter Curtain**, **Worldwide 5GHz Wi-Fi Unlock**, and a live **Creative Look Pack Switcher** (**Stock**, **FL2 / FL3**, **Fujifilm**, and **Leica** with live native Sony menu names and built-in **Recommended WB** on-camera notes).

Nothing is **ever** written to camera flash. Pulling the battery for 10 seconds clears Project Wildcard from RAM and returns your camera firmware to stock (**NOT a factory reset** — your custom buttons, My Menu, Memory Recall presets, user LUTs, and personal settings stay completely untouched).

---

## 1-Click Download

Grab the ready-to-run release from the **[Latest Release](https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest)** page:

| Platform | Download | Setup Time | Drivers / Root Needed? |
|---|---|---|---|
| **Android Phone** *(USB-OTG, Android 8.0+)* | **`Project_Wildcard_a6700.apk`** | ~30 sec once | **None** (Zero PC, Zero Root — field ready!) |
| **macOS** *(Apple Silicon M1–M4 & Intel)* | **`Project_Wildcard_a6700_Desktop.zip`** | ~30 sec once | **None** (zero Homebrew, bundles `libusb`) |
| **Windows 10 / 11** | **`Project_Wildcard_a6700_Desktop.zip`** | ~30 sec once | **1-Click Built-In** (`00_Setup_WinUSB_Driver.cmd` — **zero Zadig!**) |

---

## Visual Showcase: Hardware BIONZ XR Creative Looks (`v4.1`)

All 12 frames below are **straight-out-of-camera 10-bit 4:2:2 HEIF stills** shot on a locked tripod at identical manual exposure (**ISO 800, 1/50s, f/5.0, Daylight WB**) — rendered in real time by the a6700's BIONZ XR ISP with **zero post-processing**:

![Project Wildcard a6700 Hardware BIONZ XR Creative Looks Comparison](assets/wildcard_creative_looks_showcase.png)

<details>
<summary><b>🔬 Scientific Proof & Engineering Deep-Dive: v4.1 Acros &amp; Movie Astia Full 10-Bit Highlight Fix + Gyroflow Open Gate</b></summary>

<br>

In `v1.0.0` (Fuji Pack `v4.0`), **Acros (`BW`)** and **Movie Astia (`PT`)** were parked on coprocessor descriptor slots `20`, `21`, and `30` — inside Sony's Picture Profile (`20..36`) range. Disassembly of FW v2.00 `cpapp-b.bin` revealed hardcoded Sony `EC_Ref` hooks on those slots clamping peak luma at `65,536 / 122,880` (`546 / 1023` in Stills Full Range, `576 / 1023` in Video TV Range).

**`v1.0.1` (Fuji Pack `v4.1`)** moves Astia onto its native unshared slots (`desc[1/11]`), Acros onto native slots (`desc[4/14]`), and preserves 100% factory-stock Sepia (`SE`) on clean unhooked slots (`desc[3/13]`) — using **zero Picture Profile slots (`20..36`)** and restoring full **10-bit `1023 / 1023`** highlight latitude across both Stills and 4K/Open Gate Video:

![v4.1 Acros Highlight Fix Before vs After Proof](assets/wildcard_v41_acros_fix_proof.png)

<br>

**4K 3:2 Open Gate (`3840 × 2560`, 10-bit 4:2:2) with native 3:2 MP4 headers & synced Gyroflow stabilization (`18.76 ms` readout):**

![Sony a6700 3840x2560 Open Gate in Gyroflow](assets/gyroflow_proof.jpg)

</details>

---

## Native In-Camera Menus (Zero Reboot Needed)

After one 10-second USB load, unplug the cable and control everything straight inside your Sony menus:

### 1. `Shooting → Shooting Mode → Wild Shooting`
Core video and shooting toggles right near the top of Sony's Red Shooting menu (Red #4):

| Toggle | What It Unlocks | Where to Use It |
|---|---|---|
| **4K Open Gate (3:2)** | Full-sensor **`3840 × 2560` (3:2, 10-bit 4:2:2)** across **XAVC HS 4K, XAVC S 4K, and XAVC S-I 4K All-Intra** (**24p NTSC / 25p & 50p PAL**) with native 3:2 MP4 headers and synced Gyroflow metadata (`18.76 ms` readout) — or cleanly back to stock `16:9`. Built-in frame-rate guard hides unsupported `30p / 60p / 100p / 120p` while ON. | Movie mode (`4K` formats show an **`OG`** badge when ON; switch to `24p` NTSC or `25p/50p` PAL before toggling ON) |
| **3:2 Playback Fix** | Enables in-camera playback of `3840 × 2560` Open Gate clips (switches Sony's decoder to the 671 MB 8K pool). Automatically follows Open Gate **and** can be toggled **OFF** independently anytime if Album ↔ Shooting feels slower. | Playback / Movie mode (instant, zero reboot) |
| **De-Squeeze (1.3x)** | True real-time hardware **1.3x (`2.31:1`) anamorphic de-squeeze** across **LCD, EVF, and HDMI** with synchronized **AF / Eye-AF / Touch Tracking boxes** — zero cropping, zero flash writes, zero CP code patches. Toggles cleanly alongside **4K Open Gate (3:2)** in any order. | Movie & Stills modes (`OFF` by default; toggle `ON` when using a 1.3x / 1.33x anamorphic lens) |
| **Cine EI / Quick** | Unlocks Sony FX30-style **Cine EI** & **Cine EI Quick** with dual Base ISO (`800 / 2500`) + LUT monitoring. | After ON here, open **`Shooting → Image Quality/Rec → Log Shooting Setting`** |

### 2. `Exposure/Color → Color/Tone → Wild Looks`
Always boots cleanly on **Stock** on fresh load — switch hardware ISP color packs live anytime (**zero reboot**, real-time in **Stills, 4K Video, 3:2 Open Gate, and EVF**). Sony's native `Creative Look` list, `Fn` screen, headers, and help text automatically rename to match the active pack:

| Pack | Active Creative Look Slots & Live Camera UI Names | Untouched 100% Sony Stock |
|---|---|---|
| **Stock** *(Default)* | All original Sony Creative Looks & native names | All (`ST PT NT VV VV2 FL IN SH BW SE`) |
| **FL2 / FL3** | `IN` → **`FL2 (Film 2)`**, `SH` → **`FL3 (Film 3)`** | `ST PT NT VV VV2 FL BW SE` |
| **Fujifilm** | `ST` → **`Provia`**, `PT` → **`Astia`**, `VV` → **`Velvia`**, `VV2` → **`Classic Neg.`**, `FL` → **`Classic Chrome`**, `IN` → **`Pro Neg. Hi`**, `SH` → **`Eterna`**, `BW` → **`Acros`** *(built-in `Rec WB:` notes on screen)* | `NT` (Neutral), `SE` (Sepia) |
| **Leica** | `ST` → **`Leica Classic`**, `PT` → **`Leica Contemporary`**, `VV` → **`Leica Eternal`**, `VV2` → **`Leica M9 CCD`**, `FL` → **`Leica Chrome`**, `IN` → **`Leica Brass`**, `SH` → **`Leica Teal`**, `BW` → **`Leica Mono HC`** *(built-in `Rec WB:` notes on screen)* | `NT` (Neutral), `SE` (Sepia) |

### 3. `Setup → Operation Customize → Wild Setup`
Hardware and camera setup utilities tucked neatly in Sony's Setup menu:

| Toggle | What It Unlocks | Where to Use It |
|---|---|---|
| **SD Speed Bypass** | Bypasses Sony's SD speed-class lockout in RAM so V60/V30 cards can shoot high-bitrate 120p and All-Intra. | Movie mode (works immediately) |
| **Power-Off Shutter** | Unlocks Sony's anti-dust shutter curtain on power-off. | After ON here, enable **`Setup → Setup Option → Anti-dust Function → Shutter When Pwr OFF → On`** |
| **5GHz Wi-Fi** | Unlocks worldwide 5GHz Wi-Fi channels and the **`Wi-Fi Frequency Band`** menu on regional 2.4GHz-locked cameras (100% RAM-only, reversible back to exact factory region on OFF). | After ON here, toggle **`Network → Wi-Fi → Wi-Fi Connect`** OFF→ON once, then connect to 5GHz networks |

> **Tip:** Press the **`?` / Trash** Help button on any row inside `Wild Shooting`, `Wild Looks`, `Wild Setup`, or Sony's `Creative Look` menu for built-in notes right on your camera screen. See [docs/CREATIVE_LOOKS.md](docs/CREATIVE_LOOKS.md) for the full color-science breakdown and **Recommended White Balance cheat sheet** for Fujifilm and Leica looks.

---

## 10-Second Quick Start

Before connecting USB on **any** platform:
- Set **`Menu → Setup → USB → USB Connection Mode → Mass Storage (MSC)`** on your a6700.
- Start from a fresh power-on with the mode dial on **Photo / Stills** *(not Movie — lets Open Gate expand the 3:2 video buffer cleanly)*.

### Android Phone (USB-OTG — Field Ready)
1. Download **`Project_Wildcard_a6700.apk`** from **[Releases](https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest)** and install it.
2. On your a6700, also set **`Menu → Setup → USB → USB Power Supply → Off`** *(prevents your phone from trying to charge the camera battery)*.
3. Plug a USB-C ↔ USB-C (or OTG) data cable between your phone and camera, open **Wildcard a6700**, and tap **`Load Project Wildcard a6700`**.
   - *First run only:* tap **Allow** (and check **"Always"**) on both Android USB prompts (`054C:0E76` and `054C:0336`).
4. Wait ~10 seconds for **`PROJECT WILDCARD a6700 IS LIVE IN CAMERA RAM!`**, unplug, and shoot!

### macOS (Apple Silicon M1–M4 & Intel)
1. Install **Python 3.9+** ([python.org](https://www.python.org/downloads/macos/) or `xcode-select --install`).
2. Download and unzip **`Project_Wildcard_a6700_Desktop.zip`** from **[Releases](https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest)**.
3. **First time only (unlock Apple Gatekeeper for downloaded scripts):** open Terminal and run:
   ```bash
   xattr -cr ~/Downloads/Project_Wildcard_a6700
   chmod +x ~/Downloads/Project_Wildcard_a6700/mac/*.command
   ```
   *(Adjust the folder path if you unzipped it somewhere else — you can also type `xattr -cr ` and drag the folder into Terminal.)*
4. Plug your a6700 in (Photo dial, MSC mode; close Photos / Image Capture if they open) and double-click **`mac/Project_Wildcard_a6700.command`**.
5. Press **Return**, enter your Mac password once *(so macOS cleanly unmounts the SD card and hands USB control to Wildcard)*, wait ~10 seconds, unplug, and shoot!

### Windows 10 / 11 (1-Click Zero-Zadig Setup)
1. Install **Python 3.10+** from [python.org](https://www.python.org/downloads/) *(check **"Add Python to PATH"**)*.
2. Download and unzip **`Project_Wildcard_a6700_Desktop.zip`** from **[Releases](https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest)**.
3. **One-time driver setup (no Zadig required):** plug your a6700 in (power ON, Mass Storage mode) and double-click **`windows\00_Setup_WinUSB_Driver.cmd`**. Accept the Administrator prompt — it automatically installs Microsoft **WinUSB** for both `054C:0E76` and `054C:0336` in one shot using a reproducibly CI-built `libwdi` helper.
   - *(Already installed `libusb-win32` with Zadig? That continues working automatically too!)*
   - *(Want normal Windows Explorer SD-card access back anytime? Double-click **`windows\99_Restore_Normal_Windows_USB.cmd`** — restores standard Windows USB Mass Storage in 3 seconds.)*
4. **Daily 10-second load (no Admin needed):** double-click **`windows\Project_Wildcard_a6700.cmd`** and press **Enter** → unplug USB when it says **`DONE!`**!
   - *(Type **`S`** in the launcher anytime to run **`--doctor`** — passively checks what Windows sees and tells you the exact fix in plain English.)*

---

## Field Pro-Tip: Swap Batteries Without Losing Wildcard
Want to swap NP-FZ100 batteries mid-shoot without re-loading Project Wildcard?  
Plug a **USB-C PD power bank** into the camera's USB-C port while you swap the battery — the camera stays powered continuously and **Project Wildcard stays live in RAM**!

---

## Unloading Back to Stock Firmware (NOT a Factory Reset)

Unloading only clears Project Wildcard from RAM — **it is NOT a factory reset** and never erases your custom buttons, My Menu, Memory Recall presets, user LUTs, or personal settings:

- **Instant in-camera toggle:** Switch any toggle in **`Wild Shooting`** or **`Wild Setup`** to **OFF**, or pick **`Stock`** in **`Wild Looks`** anytime.
- **Full RAM clear back to stock firmware:**
  1. If you used **Cine EI**, set **`Shooting → Image Quality/Rec → Log Shooting Setting → Off`** first.
  2. If you used **FL2 / FL3**, **Fujifilm**, or **Leica**, select **`Stock`** in **`Wild Looks`** (or run **Restore Creative Looks** in the loader) and **power the camera OFF normally once** so Sony clears its cached look table cleanly.
  3. **Pull the battery for 10 seconds** → both AP Linux RAM and CP sensor RAM return 100% to stock firmware.

---

## Documentation

- **[Safety & Zero-Flash Architecture (`docs/SAFETY.md`)](docs/SAFETY.md)** — Exact SHA-256 verification, BIONZ X wrong-camera blocklist, 4K frame-rate guard, and building all 20 `.so` modules from C source (`src/`).
- **[Troubleshooting (`docs/TROUBLESHOOTING.md`)](docs/TROUBLESHOOTING.md)** — Plain-English fixes for Windows/macOS/Android setup, `3:2 Playback Fix`, `Use 24p`/`Use 25/50p`, `dmm_57f_already_divided`, and Cine EI revert.
- **[Wild Looks & WB Guide (`docs/CREATIVE_LOOKS.md`)](docs/CREATIVE_LOOKS.md)** — Full slot map, Recommended White Balance cheat sheet for Fujifilm and Leica looks, and `v4.1` Lmat color-science breakdown.

---

## Credits & License

Project Wildcard a6700 is built with gratitude on top of open Sony BIONZ XR camera research by the community:

- **[ArcaneLantern](https://github.com/ArcaneLantern)** — A7 IV & A7S III Open Gate architecture, ISP 3000-byte record mapping, DMM raw write buffer sizing, `lcdfill_v2`, `ogfile2560`, and macOS `ioreg`/`libusb-package` USB takeover methodology.
- **[FireHydrant / Himpq](https://github.com/himpq)** — Jiritsu USB service transport (`jiritsu.py`, MIT License) and BIONZ XR research.
- **[ma1co / Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE)** — Sony MSC → Service Mode authentication (`sony-pmca-re`, MIT License).
- **[Pete Batard / libwdi](https://github.com/pbatard/libwdi)** — Official `wdi-simple.exe` (LGPL-3.0, compiled reproducibly in GitHub Actions from tag `v1.5.1` for desktop release ZIPs).
- **Powerful6700 / A7C II & a6700 community researchers**, **[Erlla/sony-a7m4-custom-firmware](https://github.com/Erlla/sony-a7m4-custom-firmware)**, **[DavidBuchanan314/fwtool.py](https://github.com/DavidBuchanan314/fwtool.py)**, and **[leogenot/sony-a7iv-feature-research](https://github.com/leogenot/sony-a7iv-feature-research)** — foundational BIONZ XR analysis, Cine EI, FX2 FL2/FL3, and feature flag research.

Licensed under **GNU General Public License v3.0** (see [LICENSE](LICENSE)). Vendored third-party libraries retain their original MIT licenses in `runner/third_party/`.
