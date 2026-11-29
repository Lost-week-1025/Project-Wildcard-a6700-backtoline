#!/usr/bin/env python3
"""wildcard_doctor.py -- Passive USB diagnostics & offline zero-flash safety checks.

All functions in this module are 100% read-only and never send USB packets to the camera:
  - Verifies zero flash-writer binaries exist anywhere in the repository tree.
  - Verifies vendored Sony-PMCA-RE matches its pinned SHA-256 file hashes.
  - Passively inspects connected Sony USB devices (Windows SetupAPI / macOS ioreg / Linux sysfs).
  - Hard-blocks incompatible BIONZ X Sony bodies (a6400/a6600/a6100/a7III/a7C) before USB access.
"""
from __future__ import annotations

import ctypes
import hashlib
import json
import os
import plistlib
import re
import subprocess
import sys
from pathlib import Path

SONY_VID = 0x054C
A6700_PID_POWERED_OFF = 0x096F  # USB bus-powered charging / post-service reset
A6700_PID_MSC = 0x0E76          # Mass Storage (primary entry for Project Wildcard)
A6700_PID_MSC_ALT = 0x047D      # Alternate Mass Storage PID
A6700_PID_MTP = 0x0E77          # Media Transfer Protocol (switch to MSC)
A6700_PID_PC_REMOTE = 0x0E78    # PC Remote / PTP (switch to MSC)
A6700_PID_SERVICE = 0x0336      # Sony Senser / Jiritsu Service Mode

# Known BIONZ X bodies that MUST NEVER receive BIONZ XR Senser commands
BIONZ_X_BLOCKED_PIDS: dict[int, str] = {
    0x0C68: "ILCE-6400 (a6400 -- BIONZ X)",
    0x0C9F: "ILCE-6600 (a6600 -- BIONZ X)",
    0x0C9B: "ILCE-6100 (a6100 -- BIONZ X)",
    0x0C34: "ILCE-7M3 (a7 III -- BIONZ X)",
    0x0D0A: "ILCE-7C (a7C -- BIONZ X)",
}

PID_DESCRIPTIONS: dict[int, str] = {
    A6700_PID_POWERED_OFF: "Powered OFF / USB Charging (turn camera power switch ON)",
    A6700_PID_MSC: "Mass Storage (MSC) -- Ready for Project Wildcard",
    A6700_PID_MSC_ALT: "Mass Storage (MSC Alternate PID)",
    A6700_PID_MTP: "Media Transfer Protocol (MTP) -- Switch USB mode to Mass Storage",
    A6700_PID_PC_REMOTE: "PC Remote (PTP) -- Switch USB mode to Mass Storage",
    A6700_PID_SERVICE: "Sony Service / Jiritsu Mode (Senser Active)",
}

WINUSB_SERVICES = frozenset({"winusb", "libusb0", "libusbk"})

# Flash-writer filenames that must NEVER exist anywhere inside Project Wildcard
FORBIDDEN_REPO_BINARIES: frozenset[str] = frozenset({
    "writer.elf",
    "flash_write.elf",
    "pilot_ap_flash.so",
    "cpdelta.so",
    "custom-sound-writer.elf",
})


class SafetyError(RuntimeError):
    """Raised when a preflight zero-flash or hardware compatibility guard fails."""


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_no_blocked_bionz_x(pids: list[int] | set[int]) -> None:
    """Abort immediately if an incompatible older BIONZ X Sony body is connected."""
    for pid in sorted(set(pids)):
        if pid in BIONZ_X_BLOCKED_PIDS:
            raise SafetyError(
                f"Blocked incompatible BIONZ X camera on USB: 054C:{pid:04X} ({BIONZ_X_BLOCKED_PIDS[pid]}). "
                "Project Wildcard is strictly for Sony ILCE-6700 (BIONZ XR, Firmware v2.00). "
                "Disconnect that camera before continuing."
            )


def verify_repo_zero_flash_tree(repo_root: Path) -> None:
    """Confirm no flash-writer binaries exist anywhere in the repository."""
    skip_dirs = {".git", ".venv", ".venv_mac", "build", ".gradle", "__pycache__"}
    found: list[str] = []
    for root, dirs, files in os.walk(repo_root):
        dirs[:] = [d for d in dirs if d not in skip_dirs]
        for fname in files:
            if fname in FORBIDDEN_REPO_BINARIES:
                found.append(str(Path(root) / fname))
    if found:
        raise SafetyError(f"Forbidden flash-writer binary found in repository: {found}")


def verify_pmca_pin(pmca_dir: Path) -> str:
    """Verify vendored Sony-PMCA-RE matches its exact pinned SHA-256 manifest."""
    pin_file = pmca_dir / "PINNED.json"
    if not pin_file.is_file():
        raise SafetyError(f"Missing Sony-PMCA-RE pin manifest: {pin_file}")
    pinned = json.loads(pin_file.read_text(encoding="utf-8"))
    files = pinned.get("files", {})
    if not files:
        raise SafetyError(f"Empty Sony-PMCA-RE pin manifest: {pin_file}")
    for rel_path, expected in files.items():
        target = pmca_dir / rel_path
        if not target.is_file():
            raise SafetyError(f"Missing pinned Sony-PMCA-RE file: {rel_path}")
        raw = target.read_bytes()
        exp = expected.lower()
        lf = raw.replace(b"\r\n", b"\n")
        crlf = lf.replace(b"\n", b"\r\n")
        candidates = {
            hashlib.sha256(raw).hexdigest(),
            hashlib.sha256(lf).hexdigest(),
            hashlib.sha256(crlf).hexdigest(),
        }
        if exp not in candidates:
            actual = hashlib.sha256(raw).hexdigest()
            raise SafetyError(
                f"Modified Sony-PMCA-RE file {rel_path}: got {actual}, expected {expected}"
            )
    return str(pinned.get("commit", "unknown"))


def resolve_libusb1_path() -> str | None:
    """Locate a libusb-1.0 shared library via libusb-package or system paths."""
    try:
        import libusb_package  # type: ignore

        lib_path = libusb_package.get_library_path()
        if lib_path and Path(lib_path).is_file():
            return str(lib_path)
    except Exception:
        pass

    candidates = [
        Path(sys.executable).parent / "libusb-1.0.dll",
        Path("/opt/homebrew/lib/libusb-1.0.dylib"),
        Path("/usr/local/lib/libusb-1.0.dylib"),
        Path("/opt/local/lib/libusb-1.0.dylib"),
        Path("/usr/lib/x86_64-linux-gnu/libusb-1.0.so.0"),
        Path("/usr/lib/aarch64-linux-gnu/libusb-1.0.so.0"),
    ]
    for cand in candidates:
        if cand.is_file():
            return str(cand)
    return None


def has_libusb0_backend() -> bool:
    """Check whether pyusb's libusb0 backend (Zadig libusb-win32) is available."""
    try:
        import usb.backend.libusb0 as libusb0  # type: ignore

        return libusb0.get_backend() is not None
    except Exception:
        return False


def _windows_setupapi_sony_devices() -> list[dict]:
    """Passively enumerate connected Sony (VID_054C) USB devices on Windows via SetupAPI."""
    if sys.platform != "win32":
        return []

    from ctypes import wintypes

    setupapi = ctypes.WinDLL("setupapi", use_last_error=True)
    DIGCF_PRESENT = 0x00000002
    DIGCF_ALLCLASSES = 0x00000004
    SPDRP_DEVICEDESC = 0x00000000
    SPDRP_HARDWAREID = 0x00000001
    SPDRP_SERVICE = 0x00000004
    SPDRP_FRIENDLYNAME = 0x0000000C

    class SP_DEVINFO_DATA(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("ClassGuid", ctypes.c_byte * 16),
            ("DevInst", wintypes.DWORD),
            ("Reserved", ctypes.c_void_p),
        ]

    setupapi.SetupDiGetClassDevsW.argtypes = [
        ctypes.c_void_p, wintypes.LPCWSTR, wintypes.HWND, wintypes.DWORD,
    ]
    setupapi.SetupDiGetClassDevsW.restype = ctypes.c_void_p
    setupapi.SetupDiEnumDeviceInfo.argtypes = [
        ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(SP_DEVINFO_DATA),
    ]
    setupapi.SetupDiEnumDeviceInfo.restype = wintypes.BOOL
    setupapi.SetupDiGetDeviceRegistryPropertyW.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(SP_DEVINFO_DATA),
        wintypes.DWORD,
        ctypes.POINTER(wintypes.DWORD),
        ctypes.c_void_p,
        wintypes.DWORD,
        ctypes.POINTER(wintypes.DWORD),
    ]
    setupapi.SetupDiGetDeviceRegistryPropertyW.restype = wintypes.BOOL
    setupapi.SetupDiDestroyDeviceInfoList.argtypes = [ctypes.c_void_p]

    hdev = setupapi.SetupDiGetClassDevsW(None, "USB", None, DIGCF_PRESENT | DIGCF_ALLCLASSES)
    invalid = ctypes.c_void_p(-1).value
    if not hdev or hdev == invalid:
        return []

    def _get_prop(dev_info: SP_DEVINFO_DATA, prop_id: int) -> str:
        buf = ctypes.create_unicode_buffer(1024)
        reg_type = wintypes.DWORD()
        req = wintypes.DWORD()
        ok = setupapi.SetupDiGetDeviceRegistryPropertyW(
            hdev, ctypes.byref(dev_info), prop_id, ctypes.byref(reg_type),
            buf, ctypes.sizeof(buf), ctypes.byref(req),
        )
        return buf.value.strip() if ok else ""

    rows: list[dict] = []
    seen: set[tuple[int, str]] = set()
    try:
        idx = 0
        while True:
            info = SP_DEVINFO_DATA()
            info.cbSize = ctypes.sizeof(SP_DEVINFO_DATA)
            if not setupapi.SetupDiEnumDeviceInfo(hdev, idx, ctypes.byref(info)):
                break
            idx += 1
            hwid = _get_prop(info, SPDRP_HARDWAREID)
            m = re.search(r"VID_054C&PID_([0-9A-Fa-f]{4})", hwid, re.IGNORECASE)
            if not m:
                continue
            pid = int(m.group(1), 16)
            service = _get_prop(info, SPDRP_SERVICE).lower()
            key = (pid, service)
            if key in seen:
                continue
            seen.add(key)
            name = _get_prop(info, SPDRP_FRIENDLYNAME) or _get_prop(info, SPDRP_DEVICEDESC) or f"Sony 054C:{pid:04X}"
            rows.append({
                "vid": SONY_VID,
                "pid": pid,
                "vid_pid": f"054C:{pid:04X}",
                "name": name,
                "service": service or "(no driver)",
                "libusb_ready": service in WINUSB_SERVICES,
                "mode_description": BIONZ_X_BLOCKED_PIDS.get(
                    pid, PID_DESCRIPTIONS.get(pid, "Unknown Sony USB Device")
                ),
                "blocked_bionz_x": pid in BIONZ_X_BLOCKED_PIDS,
            })
    finally:
        setupapi.SetupDiDestroyDeviceInfoList(hdev)
    return rows


def _walk_ioreg(node: dict):
    yield node
    for child in node.get("IORegistryEntryChildren", []):
        if isinstance(child, dict):
            yield from _walk_ioreg(child)


def _macos_ioreg_sony_devices(run_fn=None) -> list[dict]:
    """Passively enumerate Sony USB devices on macOS via ioreg XML (no sudo needed)."""
    runner = run_fn or subprocess.run
    try:
        res = runner(
            ["ioreg", "-a", "-r", "-c", "IOUSBHostDevice", "-l"],
            capture_output=True,
            timeout=20,
        )
        out = res.stdout or b""
        tops = plistlib.loads(out) if out.strip() else []
    except Exception:
        return []

    rows: list[dict] = []
    for top in tops:
        if not isinstance(top, dict):
            continue
        for dev in _walk_ioreg(top):
            if dev.get("IOObjectClass") != "IOUSBHostDevice" or dev.get("idVendor") != SONY_VID:
                continue
            pid = int(dev.get("idProduct", 0))
            disks = sorted({
                n["BSD Name"]
                for n in _walk_ioreg(dev)
                if n.get("IOObjectClass") == "IOMedia" and n.get("Whole") and n.get("BSD Name")
            })
            rows.append({
                "vid": SONY_VID,
                "pid": pid,
                "vid_pid": f"054C:{pid:04X}",
                "name": dev.get("USB Product Name") or f"Sony 054C:{pid:04X}",
                "service": "macos-usb",
                "libusb_ready": True,
                "disks": disks,
                "mode_description": BIONZ_X_BLOCKED_PIDS.get(
                    pid, PID_DESCRIPTIONS.get(pid, "Unknown Sony USB Device")
                ),
                "blocked_bionz_x": pid in BIONZ_X_BLOCKED_PIDS,
            })
    return rows


def _linux_sysfs_sony_devices() -> list[dict]:
    """Passively enumerate Sony USB devices on Linux via /sys/bus/usb/devices."""
    base = Path("/sys/bus/usb/devices")
    if not base.is_dir():
        return []
    rows: list[dict] = []
    seen: set[int] = set()
    for dev in base.iterdir():
        vid_f = dev / "idVendor"
        pid_f = dev / "idProduct"
        if not (vid_f.is_file() and pid_f.is_file()):
            continue
        try:
            vid = int(vid_f.read_text(encoding="ascii").strip(), 16)
            pid = int(pid_f.read_text(encoding="ascii").strip(), 16)
        except Exception:
            continue
        if vid != SONY_VID or pid in seen:
            continue
        seen.add(pid)
        prod_f = dev / "product"
        name = prod_f.read_text(encoding="utf-8", errors="replace").strip() if prod_f.is_file() else f"Sony 054C:{pid:04X}"
        rows.append({
            "vid": SONY_VID,
            "pid": pid,
            "vid_pid": f"054C:{pid:04X}",
            "name": name,
            "service": "linux-usb",
            "libusb_ready": True,
            "mode_description": BIONZ_X_BLOCKED_PIDS.get(
                pid, PID_DESCRIPTIONS.get(pid, "Unknown Sony USB Device")
            ),
            "blocked_bionz_x": pid in BIONZ_X_BLOCKED_PIDS,
        })
    return rows


def list_sony_usb_devices(platform: str | None = None, ioreg_fn=None) -> list[dict]:
    """Return passively detected Sony (054C) USB devices with zero USB packets sent."""
    plat = platform or sys.platform
    if plat == "win32":
        return _windows_setupapi_sony_devices()
    if plat == "darwin":
        return _macos_ioreg_sony_devices(run_fn=ioreg_fn)
    return _linux_sysfs_sony_devices()


def recommend_next_action(
    devices: list[dict],
    *,
    platform: str | None = None,
    bionz_x_error: str | None = None,
    usb_backend_ready: bool = True,
) -> str:
    """Return a single clear, plain-English next step based on current USB state."""
    plat = platform or sys.platform
    if bionz_x_error:
        return bionz_x_error
    if not usb_backend_ready:
        if plat == "darwin":
            return "libusb backend missing. Re-run mac/setup_mac.command to install libusb-package."
        if plat == "win32":
            return "USB backend missing. Re-run windows\\setup.cmd to install libusb-package / pyusb."
        return "libusb-1.0 missing. Install libusb-1.0 (e.g. `sudo apt install libusb-1.0-0`)."

    if not devices:
        return (
            "No Sony camera detected on USB. Turn your a6700 ON (dial on PHOTO/STILLS), "
            "set Menu -> Setup -> USB -> USB Connection Mode -> Mass Storage (MSC), "
            "and plug in a USB-C data cable."
        )

    pids = {d["pid"] for d in devices}
    if A6700_PID_MTP in pids or A6700_PID_PC_REMOTE in pids:
        return (
            "Camera is in MTP or PC Remote mode. On your a6700 go to "
            "Menu -> Setup -> USB -> USB Connection Mode -> Mass Storage (MSC), then reconnect USB."
        )

    msc_devs = [d for d in devices if d["pid"] in (A6700_PID_MSC, A6700_PID_MSC_ALT)]
    svc_devs = [d for d in devices if d["pid"] == A6700_PID_SERVICE]

    if A6700_PID_POWERED_OFF in pids and not msc_devs and not svc_devs:
        return (
            "Camera detected at 054C:096F (Powered OFF / USB Charging). "
            "Flip the camera power switch ON with the dial on PHOTO/STILLS."
        )

    if plat == "win32":
        if svc_devs and not any(d.get("libusb_ready") for d in svc_devs):
            return (
                "Camera is in Service Mode (054C:0336) with no WinUSB/libusb driver yet. "
                "Double-click windows\\00_Setup_WinUSB_Driver.cmd once (as Administrator)."
            )
        if msc_devs and not any(d.get("libusb_ready") for d in msc_devs):
            return (
                "Camera detected in Mass Storage (054C:0E76) using Windows' default USBSTOR driver. "
                "Double-click windows\\00_Setup_WinUSB_Driver.cmd once (as Administrator) to bind WinUSB."
            )

    if svc_devs or msc_devs:
        if plat == "darwin":
            return "Camera ready! Double-click mac/Project_Wildcard_a6700.command to load Project Wildcard."
        if plat == "win32":
            return "Camera ready! Double-click windows\\Project_Wildcard_a6700.cmd to load Project Wildcard."
        return "Camera ready! Run `python3 runner/a6700_ram_runner.py --wildcard`."

    return "Unrecognized Sony USB PID connected. Ensure your camera is an ILCE-6700 in Mass Storage (MSC) mode."


def run_doctor(
    repo_root: Path,
    pmca_dir: Path,
    verify_payloads_fn,
    *,
    as_json: bool = False,
    platform: str | None = None,
) -> dict:
    """Run all offline integrity checks plus passive USB status diagnostics."""
    plat = platform or sys.platform
    verify_repo_zero_flash_tree(repo_root)
    pmca_commit = verify_pmca_pin(pmca_dir)
    verified_payloads = verify_payloads_fn()

    devices = list_sony_usb_devices(platform=plat)
    bionz_x_error = None
    try:
        check_no_blocked_bionz_x([d["pid"] for d in devices])
    except SafetyError as exc:
        bionz_x_error = str(exc)

    libusb1_path = resolve_libusb1_path()
    libusb0_ok = has_libusb0_backend() if plat == "win32" else False
    usb_backend_ready = (libusb1_path is not None) or libusb0_ok

    next_action = recommend_next_action(
        devices,
        platform=plat,
        bionz_x_error=bionz_x_error,
        usb_backend_ready=usb_backend_ready,
    )

    report = {
        "project": "Project Wildcard a6700",
        "platform": plat,
        "python": sys.version.split()[0],
        "zero_flash_tree_verified": True,
        "pmca_pinned_commit": pmca_commit,
        "payloads_verified": len(verified_payloads),
        "libusb1_path": libusb1_path,
        "libusb0_available": libusb0_ok,
        "usb_backend_ready": usb_backend_ready,
        "bionz_x_guard_ok": bionz_x_error is None,
        "sony_devices": devices,
        "next_action": next_action,
    }

    if as_json:
        print(json.dumps(report, indent=2))
    else:
        print("=== PROJECT WILDCARD a6700 -- DOCTOR & USB STATUS ===")
        print(f"Platform              : {plat} (Python {report['python']})")
        print("Zero-Flash Repo Check : PASS (0 flash-writer binaries in tree)")
        print(f"Pinned Sony-PMCA-RE   : PASS ({pmca_commit[:12]})")
        print(f"Verified RAM Payloads : PASS ({len(verified_payloads)} modules, SHA-256 + ELF64 verified)")
        if libusb1_path:
            print(f"libusb-1.0 (WinUSB)   : READY ({libusb1_path})")
        else:
            print("libusb-1.0 (WinUSB)   : not installed")
        if plat == "win32":
            print(f"libusb0 (Zadig win32) : {'READY' if libusb0_ok else 'not installed'}")
        if devices:
            print("Connected Sony USB    :")
            for d in devices:
                flag = " [BLOCKED]" if d["blocked_bionz_x"] else ""
                print(f"  * {d['vid_pid']} | driver={d['service']} | {d['mode_description']}{flag}")
        else:
            print("Connected Sony USB    : (none detected)")
        print(f"Next Step             : {next_action}")
    return report
