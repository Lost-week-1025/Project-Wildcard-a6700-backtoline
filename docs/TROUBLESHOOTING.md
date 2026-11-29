# Troubleshooting Guide

Run the built-in **Doctor** check first whenever something isn't connecting — it never touches your camera and tells you in plain English what your computer sees:
- **Windows:** Open `windows\Project_Wildcard_a6700.cmd` and type **`S`**
- **macOS:** Open `mac/Project_Wildcard_a6700.command` and type **`s`**
- **CLI:** `python3 runner/a6700_ram_runner.py --doctor`

---

## Camera & In-Camera Menu Issues

### Album ↔ Shooting feels slightly slower after enabling Open Gate
Sony's in-camera 3:2 Open Gate playback fix allocates Sony's 671 MB 8K decode pool instead of the stock 190 MB 4K pool.
- **Fix:** Open **`Setup → Operation Customize → Wildcard`** and switch **`3:2 Playback Fix`** to **OFF**. Album switching immediately snaps back to stock speed while Open Gate keeps recording normally *(your 3:2 MP4 files remain 100% valid on the SD card and play normally on PC, Mac, and phone)*.

### Open Gate refuses with `Use 24p` or `Use 25/50p`
Your active 4K `Rec Frame Rate` is set to `30p`, `60p`, `100p`, or `120p`.
- **Fix:** Switch `Rec Frame Rate` to **`24p`** (NTSC) or **`25p` / `50p`** (PAL) first, then toggle **4K Open Gate (3:2)** ON. The IMX684 sensor's full-height 3:2 readout is hardware-limited to `24p / 25p / 50p` (`4K 60p` Open Gate is intentionally blocked for stability).

### Switching to Memory Recall (`MR 1 / 2 / 3`) presets
Switch **4K Open Gate (3:2)** to **OFF** before turning the mode dial to a Memory Recall slot saved with `4K 60p`, `30p`, or `120p`.

### `dmm_57f_already_divided` or `sizetbl_guards_uninitialized`
The camera was switched to Movie mode (or already loaded once) before plugging in USB, so Sony's video buffer memory was already partitioned.
- **Fix:** Unplug USB → turn camera OFF → **pull the battery for 10 seconds** → reinsert battery → leave mode dial on **Photo / Stills** *(not Movie)* → turn ON → plug USB MSC → re-run loader.

### Cine EI stayed selected after a battery pull
Sony saves the active `Log Shooting` preference in camera settings across reboots.
- **Fix:** Re-load Project Wildcard → toggle **Cine EI / Quick** ON → go to **`Shooting → Image Quality/Rec → Log Shooting Setting → Off`** → switch **Cine EI / Quick** back to OFF (or pull battery).

### Creative Looks still look modified after a battery pull
On a normal power-off, Sony saves the currently active CP RAM Creative Look tables into `/setting/BACKUP`.
- **Fix:** Select **`Stock`** in **`Creative Looks`** (or press **`R`** / **Restore Creative Looks** in the Windows/Mac/Android loader) and **power the camera OFF normally once** so Sony flushes clean factory-stock tables back to cache. *(Fresh loads of Project Wildcard also automatically reset Creative Looks to Sony Stock on boot.)*

### `leftover files in /tmp/jiritsu/`
An earlier USB transfer was interrupted before cleanup completed.
- **Fix:** Select **Clean `/tmp/jiritsu`** (`C` in Windows/Mac loader, or tap **Clean `/tmp/jiritsu`** in Android), unplug/replug USB MSC, and load again.

---

## Windows Setup & USB Issues

### Camera not detected or `USBSTOR` driver shown in Doctor
Windows defaults to mounting your camera as an SD card reader (`USBSTOR`).
- **Fix:** Double-click **`windows\00_Setup_WinUSB_Driver.cmd`** once (with camera ON in Mass Storage mode) and accept the Administrator prompt. It binds Microsoft **WinUSB** to both `054C:0E76` and `054C:0336` automatically — no Zadig needed!
- *Note:* If you cloned the repo via `git clone` instead of downloading **`Project_Wildcard_a6700_Desktop.zip`** from [Releases](https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest), download the Release ZIP for 1-click setup, or install WinUSB/`libusb-win32` via official [Zadig](https://zadig.akeo.ie/).

### How do I view my camera's SD card in Windows Explorer again?
Double-click **`windows\99_Restore_Normal_Windows_USB.cmd`**, accept the Administrator prompt, and reconnect USB. Normal Windows USB Mass Storage returns in ~3 seconds.

### Camera shows `054C:096F` (Powered OFF) or `054C:0E77` (MTP)
- **`054C:096F`:** The camera power switch is OFF (USB charging only). Flip the power switch ON.
- **`054C:0E77` / `054C:0E78`:** Go to **`Menu → Setup → USB → USB Connection Mode → Mass Storage (MSC)`** and reconnect USB.

---

## macOS Issues

### "Apple could not verify Project_Wildcard_a6700.command" or "do not have appropriate access privileges"
macOS Gatekeeper quarantines downloaded `.command` scripts until cleared once.
- **Fix:** Open Terminal and run:
  ```bash
  xattr -cr ~/Downloads/Project_Wildcard_a6700
  chmod +x ~/Downloads/Project_Wildcard_a6700/mac/*.command
  ```
  *(Tip: type `xattr -cr ` with a trailing space, drag the unzipped `Project_Wildcard_a6700` folder straight into the Terminal window, press Return, then run the `chmod +x` line.)*

### `Could not unmount` camera SD card
Finder, Photos, or Image Capture is actively holding the SD card volume open.
- **Fix:** Close Photos, Image Capture, and any Finder window browsing the camera card, then re-run `mac/Project_Wildcard_a6700.command`.

---

## Android USB-OTG Issues

### Camera disconnects or phone won't detect camera
- Make sure **`Menu → Setup → USB → USB Power Supply → Off`** is set on the a6700 (otherwise the camera draws charging power and browns out your phone's USB-OTG port).
- Verify your cable is a **USB data cable** (charging-only cables won't enumerate USB).
- On the very first run, tap **Allow** on **both** Android USB prompts (`054C:0E76` and `054C:0336`) and check **"Always"** so future runs are 1-tap.

---

## Firmware Version Check
Project Wildcard a6700 strictly supports **Sony ILCE-6700 Firmware v2.00** only. Never attempt to bypass the firmware SHA-256 check on other firmware versions or camera models.
