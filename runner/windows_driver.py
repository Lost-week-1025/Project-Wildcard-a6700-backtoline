#!/usr/bin/env python3
"""windows_driver.py -- 1-Click Windows WinUSB Driver Setup & Normal USB Restore.

Zero opaque executables are committed in the Git source tree:
  - In official GitHub Release ZIPs (Project_Wildcard_a6700_Desktop.zip), GitHub Actions
    compiles `wdi-simple.exe` cleanly from upstream `pbatard/libwdi` v1.5.1 (LGPL-3.0)
    into `windows/bin/wdi-simple.exe` for true 1-click unattended Microsoft WinUSB binding.
  - When run from a source-only `git clone` without `wdi-simple.exe`, this helper guides
    you to either grab the 1-click Release ZIP or use official signed Zadig while
    automatically handling the `054C:0E76 -> 054C:0336` transition cleanly.
  - `restore_windows_drivers()` requires zero external binaries: it removes custom `oem*.inf`
    bindings for `054C:0E76`/`047D` via Windows' inbox `pnputil` so Windows Explorer mounts
    your camera SD card drive letter again in seconds.
"""
from __future__ import annotations

import ctypes
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

_RUNNER_DIR = Path(__file__).resolve().parent
if str(_RUNNER_DIR) not in sys.path:
    sys.path.insert(0, str(_RUNNER_DIR))

from wildcard_doctor import (
    A6700_PID_MSC,
    A6700_PID_MSC_ALT,
    A6700_PID_MTP,
    A6700_PID_PC_REMOTE,
    A6700_PID_POWERED_OFF,
    A6700_PID_SERVICE,
    SONY_VID,
    SafetyError,
    check_no_blocked_bionz_x,
    list_sony_usb_devices,
)

ALLOWED_DRIVER_PIDS: dict[int, str] = {
    A6700_PID_MSC: "Sony A6700 - Storage",
    A6700_PID_MSC_ALT: "Sony A6700 - Storage",
    A6700_PID_SERVICE: "Sony A6700 - Service",
}

RELEASES_URL = "https://github.com/Mehanna98/Project-Wildcard-a6700/releases/latest"
ZADIG_URL = "https://zadig.akeo.ie/"


def is_windows_admin() -> bool:
    if sys.platform != "win32":
        return False
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def find_wdi_simple(repo_root: Path) -> Path | None:
    """Return bundled `wdi-simple.exe` if present (included in official Release ZIPs)."""
    for rel in ("windows/bin/wdi-simple.exe", "runner/bin/wdi-simple.exe"):
        cand = repo_root / rel
        if cand.is_file():
            return cand
    return None


def _bind_winusb_via_wdi(wdi_exe: Path, pid: int, work_dir: Path, progress=print) -> None:
    if pid not in ALLOWED_DRIVER_PIDS:
        raise SafetyError(f"Refusing to bind WinUSB onto non-a6700 PID 0x{pid:04X}")

    devs = [d for d in list_sony_usb_devices() if d["pid"] == pid]
    if devs and all(d["libusb_ready"] for d in devs):
        progress(f"[DRIVER] 054C:{pid:04X} ({ALLOWED_DRIVER_PIDS[pid]}) already has a compatible USB driver -- skipping.")
        return

    dest = work_dir / f"wdi_054c_{pid:04x}"
    dest.mkdir(parents=True, exist_ok=True)
    cmd = [
        str(wdi_exe),
        "--vid", f"0x{SONY_VID:04X}",
        "--pid", f"0x{pid:04X}",
        "--type", "0",  # 0 = Microsoft WinUSB
        "--name", ALLOWED_DRIVER_PIDS[pid],
        "--dest", str(dest),
        "--log", "0",
    ]
    progress(f"[DRIVER] Installing Microsoft WinUSB for 054C:{pid:04X} ({ALLOWED_DRIVER_PIDS[pid]})...")
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    if res.returncode != 0:
        detail = (res.stderr or res.stdout or "").strip()
        raise RuntimeError(f"wdi-simple failed on 054C:{pid:04X} (exit {res.returncode}): {detail}")

    for _ in range(30):
        now = [d for d in list_sony_usb_devices() if d["pid"] == pid]
        if now and any(d["libusb_ready"] for d in now):
            progress(f"[OK] 054C:{pid:04X} is now bound to Microsoft WinUSB!")
            return
        time.sleep(0.5)
    progress(f"[NOTE] Driver install finished for 054C:{pid:04X}; Windows PnP is settling.")


def setup_windows_drivers(
    repo_root: Path,
    trigger_round1_fn,
    close_service_fn=None,
    progress=print,
) -> int:
    """Bind Microsoft WinUSB to 054C:0E76 and 054C:0336 (Windows Admin once)."""
    if sys.platform != "win32":
        progress("[INFO] macOS and Linux do not require Windows USB drivers -- nothing to install.")
        return 0

    if not is_windows_admin():
        progress("[ERROR] Installing Windows USB drivers requires Administrator rights.")
        progress("        Double-click windows\\00_Setup_WinUSB_Driver.cmd and click Yes on the UAC prompt.")
        return 1

    present = list_sony_usb_devices()
    check_no_blocked_bionz_x([d["pid"] for d in present])

    pids = {d["pid"] for d in present}
    if not present:
        progress("[ERROR] No Sony camera detected on USB.")
        progress("        Turn your a6700 ON, set Menu -> Setup -> USB -> USB Connection Mode -> Mass Storage (MSC),")
        progress("        plug in a USB-C data cable, and re-run this script.")
        return 1
    if A6700_PID_MTP in pids or A6700_PID_PC_REMOTE in pids:
        progress("[ERROR] Camera is in MTP or PC Remote mode.")
        progress("        Change Menu -> Setup -> USB -> USB Connection Mode -> Mass Storage (MSC), reconnect, and retry.")
        return 1
    if A6700_PID_POWERED_OFF in pids and not ({A6700_PID_MSC, A6700_PID_MSC_ALT, A6700_PID_SERVICE} & pids):
        progress("[ERROR] Camera is Powered OFF / USB Charging (054C:096F). Turn the power switch ON and retry.")
        return 1

    wdi_exe = find_wdi_simple(repo_root)
    if wdi_exe is None:
        progress("[INFO] 1-click driver helper (windows\\bin\\wdi-simple.exe) is not present in a source-only git clone.")
        progress(f"       Easiest option: download Project_Wildcard_a6700_Desktop.zip from {RELEASES_URL}")
        progress(f"       Manual option : install WinUSB (or libusb-win32) via official signed Zadig ({ZADIG_URL}).")
        msc_ready = any(
            d["pid"] in (A6700_PID_MSC, A6700_PID_MSC_ALT) and d["libusb_ready"]
            for d in present
        )
        svc_seen = [d for d in present if d["pid"] == A6700_PID_SERVICE]
        if svc_seen and any(d["libusb_ready"] for d in svc_seen):
            progress("[OK] Service Mode (054C:0336) already has a compatible driver bound!")
            return 0
        if msc_ready and not svc_seen:
            progress("\n[ASSIST] 054C:0E76 already has a USB driver! Triggering Service Mode (054C:0336) now")
            progress("         so you can select 054C:0336 in Zadig (Options -> List All Devices -> WinUSB)...")
            trigger_round1_fn()
            progress("[ASSIST] Waiting up to 90s for 054C:0336 to become libusb-ready in Zadig...")
            deadline = time.time() + 90.0
            while time.time() < deadline:
                now_svc = [d for d in list_sony_usb_devices() if d["pid"] == A6700_PID_SERVICE]
                if now_svc and any(d["libusb_ready"] for d in now_svc):
                    progress("[OK] 054C:0336 is now ready! You can run Project_Wildcard_a6700.cmd now.")
                    return 0
                time.sleep(1.0)
            progress("[WARN] Timed out waiting for 054C:0336 driver in Zadig. Re-run anytime.")
        return 1

    work_dir = Path(tempfile.gettempdir()) / "project_wildcard_wdi"
    work_dir.mkdir(parents=True, exist_ok=True)

    # Step 1: Bind WinUSB to Mass Storage (054C:0E76 / 047D)
    for msc_pid in (A6700_PID_MSC, A6700_PID_MSC_ALT):
        if any(d["pid"] == msc_pid for d in present):
            _bind_winusb_via_wdi(wdi_exe, msc_pid, work_dir, progress=progress)
            time.sleep(1.5)

    # Step 2: Transition camera into Service Mode (054C:0336)
    present = list_sony_usb_devices()
    if not any(d["pid"] == A6700_PID_SERVICE for d in present):
        progress("[DRIVER] Sending Round-1 handshake to bring up Service Mode (054C:0336)...")
        trigger_round1_fn()
        progress("[DRIVER] Waiting for Service Mode (054C:0336) to appear on USB...")
        for _ in range(35):
            time.sleep(0.8)
            if any(d["pid"] == A6700_PID_SERVICE for d in list_sony_usb_devices()):
                break

    # Step 3: Bind WinUSB to Service Mode (054C:0336)
    present = list_sony_usb_devices()
    if any(d["pid"] == A6700_PID_SERVICE for d in present):
        _bind_winusb_via_wdi(wdi_exe, A6700_PID_SERVICE, work_dir, progress=progress)
        time.sleep(1.5)
        if close_service_fn is not None:
            try:
                close_service_fn()
            except Exception as exc:
                progress(f"[NOTE] Post-setup Service Mode close: {exc}")
    else:
        progress("[WARN] 054C:0336 did not appear yet. Re-run windows\\00_Setup_WinUSB_Driver.cmd if prompted later.")
        return 1

    progress("\n============================================================")
    progress("  WINUSB DRIVER SETUP COMPLETE!")
    progress("  Both 054C:0E76 (Storage) and 054C:0336 (Service) are ready.")
    progress("  Next: double-click windows\\Project_Wildcard_a6700.cmd")
    progress("  (No Administrator prompt needed for daily loading!)")
    progress("============================================================")
    return 0


def parse_oem_infs(stdout_text: str) -> list[str]:
    """Extract validated `oem<N>.inf` filenames from PowerShell output."""
    infs: list[str] = []
    for raw in stdout_text.splitlines():
        item = raw.strip()
        if re.fullmatch(r"oem\d+\.inf", item, re.IGNORECASE) and item.lower() not in {x.lower() for x in infs}:
            infs.append(item)
    return infs


def restore_windows_drivers(progress=print, run_fn=None) -> int:
    """Remove custom WinUSB/libusb-win32 INF bindings on 054C:0E76/047D so Explorer mounts SD cards again."""
    if sys.platform != "win32":
        progress("[INFO] macOS and Linux do not install persistent USB drivers -- nothing to restore.")
        return 0

    if not is_windows_admin():
        progress("[ERROR] Restoring normal Windows USB Mass Storage requires Administrator rights.")
        progress("        Double-click windows\\99_Restore_Normal_Windows_USB.cmd and click Yes on the UAC prompt.")
        return 1

    present = list_sony_usb_devices()
    check_no_blocked_bionz_x([d["pid"] for d in present])

    runner = run_fn or subprocess.run
    # Query custom oem*.inf bound ONLY to a6700 Mass Storage (054C:0E76 / 047D).
    # Leaving 054C:0336 bound to WinUSB is completely harmless because Windows has no inbox driver for 0336.
    ps_script = (
        "Get-CimInstance Win32_PnPSignedDriver | "
        "Where-Object { $_.DeviceID -match 'VID_054C&PID_(0E76|047D)' -and $_.InfName -like 'oem*.inf' } | "
        "Select-Object -ExpandProperty InfName -Unique"
    )
    res = runner(
        ["powershell", "-NoProfile", "-Command", ps_script],
        capture_output=True,
        text=True,
        timeout=30,
    )
    infs = parse_oem_infs(res.stdout or "")
    if not infs:
        progress("[INFO] No custom oem*.inf driver is currently bound to Sony Storage (054C:0E76).")
    else:
        for inf in infs:
            progress(f"[RESTORE] Removing custom driver package {inf} via pnputil...")
            rm = runner(
                ["pnputil", "/delete-driver", inf, "/uninstall", "/force"],
                capture_output=True,
                text=True,
                timeout=60,
            )
            if rm.returncode != 0:
                detail = ((rm.stdout or "") + " " + (rm.stderr or "")).strip()
                progress(f"[WARN] pnputil note for {inf}: {detail}")
            else:
                progress(f"[OK] Uninstalled {inf}.")

    runner(["pnputil", "/scan-devices"], capture_output=True, text=True, timeout=30)
    progress("\n============================================================")
    progress("  NORMAL WINDOWS USB MASS STORAGE (USBSTOR) RESTORED!")
    progress("  Unplug and reconnect USB-C (or cycle camera power) to see")
    progress("  your SD card drive letter in Windows Explorer again.")
    progress("============================================================")
    return 0
