#!/usr/bin/env python3
"""Offline verification & unit test suite for Project Wildcard a6700 (zero USB contact)."""
from __future__ import annotations

import hashlib
import json
import plistlib
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
RUNNER_DIR = REPO_ROOT / "runner"
TOOLS_DIR = REPO_ROOT / "tools"
for p in (str(RUNNER_DIR), str(TOOLS_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import a6700_ram_runner as runner  # noqa: E402
import package_release  # noqa: E402
import wildcard_doctor as doctor  # noqa: E402
import windows_driver as win_drv  # noqa: E402


def _ioreg_entry(cls: str, children=(), **props):
    return dict(props, IOObjectClass=cls, IORegistryEntryChildren=list(children))


def _a6700_msc(pid: int = 0x0E76, disks=("disk4",)):
    media = [
        _ioreg_entry("IOMedia", [_ioreg_entry("IOMedia", **{"BSD Name": f"{d}s1", "Whole": False})], **{"BSD Name": d, "Whole": True})
        for d in disks
    ]
    drv = _ioreg_entry("IOUSBMassStorageInterfaceNub", [_ioreg_entry("IOUSBMassStorageDriver", [_ioreg_entry("IOBlockStorageDriver", media)])])
    iface = _ioreg_entry("IOUSBHostInterface", [drv], idVendor=0x054C, idProduct=pid, bInterfaceClass=8)
    return _ioreg_entry(
        "IOUSBHostDevice",
        [iface],
        idVendor=0x054C,
        idProduct=pid,
        locationID=0x01100000,
        **{"USB Product Name": "ILCE-6700"},
    )


def _a6700_service():
    iface = _ioreg_entry("IOUSBHostInterface", [], idVendor=0x054C, idProduct=0x0336, bInterfaceClass=255)
    return _ioreg_entry(
        "IOUSBHostDevice",
        [iface],
        idVendor=0x054C,
        idProduct=0x0336,
        locationID=0x01100000,
        **{"USB Product Name": "ILCE-6700"},
    )


def _usb_hub(*children):
    port = _ioreg_entry("AppleUSB30HubPort", children)
    return _ioreg_entry("IOUSBHostDevice", [_ioreg_entry("AppleUSB30Hub", [port])], idVendor=0x05E3, idProduct=0x0610)


def _fake_mac_subprocess(tops, unmount_rc: int = 0, calls: list | None = None):
    def run(cmd, **kwargs):
        if calls is not None:
            calls.append(cmd)
        if cmd[0] == "ioreg":
            if tops is None:
                raise OSError("ioreg unavailable")
            return subprocess.CompletedProcess(cmd, 0, stdout=plistlib.dumps(tops, fmt=plistlib.FMT_XML), stderr=b"")
        if cmd[:2] == ["diskutil", "unmountDisk"]:
            return subprocess.CompletedProcess(cmd, unmount_rc, stdout=f"Unmount of all volumes on {cmd[2]}", stderr="")
        raise AssertionError(f"Unexpected subprocess command: {cmd!r}")
    return run


class ZeroFlashAndPayloadTests(unittest.TestCase):
    def test_zero_flash_tree_clean(self):
        doctor.verify_repo_zero_flash_tree(REPO_ROOT)

    def test_pmca_re_pinned_hashes(self):
        commit = doctor.verify_pmca_pin(runner.PMCA_DIR)
        self.assertEqual(commit, "a82f5baaa8e9c3d9f28f94699e860fb2e48cc8e0")

    def test_pmca_re_pin_handles_lf_and_crlf_checkouts(self):
        import shutil

        with tempfile.TemporaryDirectory() as td:
            copy_dir = Path(td) / "pmca_lf"
            shutil.copytree(runner.PMCA_DIR, copy_dir)
            for pyf in copy_dir.rglob("*.py"):
                pyf.write_bytes(pyf.read_bytes().replace(b"\r\n", b"\n"))
            self.assertEqual(doctor.verify_pmca_pin(copy_dir), "a82f5baaa8e9c3d9f28f94699e860fb2e48cc8e0")
            # Tampering with a single code byte must still fail closed!
            target = copy_dir / "pmca" / "usb" / "constants.py"
            target.write_bytes(target.read_bytes() + b"\n# tampered\n")
            with self.assertRaises(doctor.SafetyError):
                doctor.verify_pmca_pin(copy_dir)

    def test_all_20_payloads_verified(self):
        verified = runner.verify_all_payloads()
        self.assertEqual(len(verified), 20)
        names = {Path(v["file"]).name for v in verified}
        self.assertIn("a6700_og_menu_ram.so", names)
        self.assertIn("a6700_looks_pack_ram.so", names)
        self.assertIn("a6700_cc_restore_stock.so", names)
        self.assertIn("a6700_desq_probe_ro.so", names)
        self.assertIn("a6700_desq_ram.so", names)
        self.assertIn("a6700_desq_off_ram.so", names)

    def test_wild_trilogy_5ghz_leica_and_wb_notes_embedded(self):
        menu_bin = (REPO_ROOT / "payloads" / "a6700_og_menu_ram.so").read_bytes()
        looks_bin = (REPO_ROOT / "payloads" / "a6700_looks_pack_ram.so").read_bytes()
        for needle in (
            b"Wild Shooting",
            b"Wild Looks",
            b"Wild Setup",
            b"4K Open Gate (3:2)",
            b"3:2 Playback Fix",
            b"De-Squeeze (1.3x)",
            b"Cine EI / Quick",
            b"SD Speed Bypass",
            b"Power-Off Shutter",
            b"5GHz Wi-Fi",
            b"/libWlanResource.so",
            b"/libNetService.so",
            b"wifi5g=",
        ):
            self.assertIn(needle, menu_bin, f"Missing {needle!r} in a6700_og_menu_ram.so")
        self.assertNotIn(b"FTP Transfer", menu_bin)

        for needle in (
            b"Stock\x00",
            b"FL2 / FL3\x00",
            b"Fujifilm\x00",
            b"Leica\x00",
            b"Leica Classic\x00",
            b"Leica Contemporary\x00",
            b"Leica Eternal\x00",
            b"Leica M9 CCD\x00",
            b"Leica Chrome\x00",
            b"Leica Brass\x00",
            b"Leica Teal\x00",
            b"Leica Mono HC\x00",
            b"a6700_apply_desq",
            b"a6700_get_desq_on",
            b"a6700_get_look_str",
        ):
            self.assertIn(needle, looks_bin, f"Missing {needle!r} in a6700_looks_pack_ram.so")
        self.assertEqual(looks_bin.count(b"Rec WB:"), 16)
        for banned in (b"FX2 (FL2 / FL3)", b"Fujifilm 8-Sim", b"Leica 8-Sim", b"Fuji Slide (ST/PT)"):
            self.assertNotIn(banned, looks_bin, f"Unexpected legacy string {banned!r} in a6700_looks_pack_ram.so")

    def test_android_bundled_payloads_match_root(self):
        android_assets = REPO_ROOT / "android" / "app" / "src" / "main" / "assets" / "payloads"
        for fname in (
            "a6700_looks_pack_ram.so",
            "a6700_og_menu_ram.so",
            "a6700_cc_restore_stock.so",
            "manifest.json",
        ):
            root_bytes = (REPO_ROOT / "payloads" / fname).read_bytes()
            apk_bytes = (android_assets / fname).read_bytes()
            self.assertEqual(root_bytes, apk_bytes, f"Android asset drift in {fname}")

    def test_mac_scripts_strict_lf(self):
        for fname in ("Project_Wildcard_a6700.command", "setup_mac.command"):
            p = REPO_ROOT / "mac" / fname
            raw = p.read_bytes()
            self.assertTrue(raw.startswith(b"#!/usr/bin/env bash\n"), f"{fname} missing LF bash shebang")
            self.assertNotIn(b"\r", raw, f"{fname} contains CRLF!")

    def test_no_unwanted_exe_in_repo(self):
        exes = [
            p for p in REPO_ROOT.rglob("*.exe")
            if ".venv" not in p.parts and ".git" not in p.parts and "bin" not in p.parts
        ]
        self.assertEqual(exes, [], f"Unexpected executables tracked in repo: {exes}")

    def test_fuji_v41_zero_picture_profile_slots(self):
        import re

        hdr = (REPO_ROOT / "src" / "a6700_fuji_spec.h").read_text(encoding="utf-8")
        self.assertIn("a6700_fuji_ram_v4_1_clean_slots_8looks", hdr)
        self.assertRegex(hdr, r"#define\s+FUJI_DESC_COUNT\s+12U")
        self.assertRegex(hdr, r"#define\s+FUJI_AUX_DESC_COUNT\s+6U")
        self.assertRegex(hdr, r"#define\s+FUJI_MODE_COUNT\s+3U")
        # Ensure zero descriptor addresses in Picture Profile range desc[20..36]
        base = 0x2088C294
        pp_addrs = {f"0x{base + i * 0x48:08x}" for i in range(20, 37)}
        found = set(re.findall(r"0x2088[0-9a-f]{4}", hdr.lower()))
        self.assertEqual(found & pp_addrs, set(), f"Forbidden PP slot address found: {found & pp_addrs}")


class DoctorAndSafetyTests(unittest.TestCase):
    def test_bionz_x_blocklist(self):
        for pid in (0x0C68, 0x0C9F, 0x0C9B, 0x0C34, 0x0D0A):
            with self.assertRaises(doctor.SafetyError):
                doctor.check_no_blocked_bionz_x([pid])
        # a6700 PIDs must pass cleanly
        doctor.check_no_blocked_bionz_x([0x0E76, 0x0336, 0x096F])

    def test_recommend_next_action_states(self):
        msg_none = doctor.recommend_next_action([], platform="win32")
        self.assertIn("Mass Storage", msg_none)

        msg_off = doctor.recommend_next_action([{"pid": 0x096F, "libusb_ready": False}], platform="win32")
        self.assertIn("Powered OFF", msg_off)

        msg_mtp = doctor.recommend_next_action([{"pid": 0x0E77, "libusb_ready": False}], platform="win32")
        self.assertIn("MTP", msg_mtp)

        msg_usbstor = doctor.recommend_next_action(
            [{"pid": 0x0E76, "service": "usbstor", "libusb_ready": False}],
            platform="win32",
        )
        self.assertIn("00_Setup_WinUSB_Driver.cmd", msg_usbstor)

        msg_ready_win = doctor.recommend_next_action(
            [{"pid": 0x0E76, "service": "winusb", "libusb_ready": True}],
            platform="win32",
        )
        self.assertIn("Project_Wildcard_a6700.cmd", msg_ready_win)

        msg_ready_mac = doctor.recommend_next_action(
            [{"pid": 0x0E76, "service": "macos-usb", "libusb_ready": True}],
            platform="darwin",
        )
        self.assertIn("Project_Wildcard_a6700.command", msg_ready_mac)

    def test_parse_oem_infs(self):
        sample = "\n  oem12.inf \nOEM45.INF\noem12.inf\ninvalid.inf\n../evil.inf\n"
        self.assertEqual(win_drv.parse_oem_infs(sample), ["oem12.inf", "OEM45.INF"])

    def test_cli_dry_run_and_doctor_json(self):
        dry = subprocess.run(
            [sys.executable, "-I", "-B", str(RUNNER_DIR / "a6700_ram_runner.py"), "--dry-run"],
            capture_output=True,
            text=True,
            check=True,
        )
        self.assertIn("ALL 20 PAYLOADS VERIFIED", dry.stdout)

        doc = subprocess.run(
            [sys.executable, "-I", "-B", str(RUNNER_DIR / "a6700_ram_runner.py"), "--doctor", "--json"],
            capture_output=True,
            text=True,
            check=True,
        )
        parsed = json.loads(doc.stdout)
        self.assertTrue(parsed["zero_flash_tree_verified"])
        self.assertEqual(parsed["payloads_verified"], 20)
        self.assertTrue(parsed["bionz_x_guard_ok"])


class MacTakeoverAndMockE2ETests(unittest.TestCase):
    def test_ioreg_hub_and_unmount(self):
        calls = []
        unmounted = runner.prepare_macos_usb(
            euid_fn=lambda: 0,
            run_fn=_fake_mac_subprocess([_usb_hub(_a6700_msc())], calls=calls),
            sleep_fn=lambda _s: None,
        )
        self.assertEqual(unmounted, ["disk4"])
        self.assertIn(["diskutil", "unmountDisk", "/dev/disk4"], calls)

    def test_prepare_macos_blocks_bionz_x(self):
        with self.assertRaises(doctor.SafetyError):
            runner.prepare_macos_usb(
                euid_fn=lambda: 0,
                run_fn=_fake_mac_subprocess([_a6700_msc(pid=0x0C68)]),
                sleep_fn=lambda _s: None,
            )

    def test_prepare_macos_skips_service_mode(self):
        calls = []
        unmounted = runner.prepare_macos_usb(
            euid_fn=lambda: 501,
            run_fn=_fake_mac_subprocess([_a6700_service()], calls=calls),
            sleep_fn=lambda _s: None,
        )
        self.assertEqual(unmounted, [])
        self.assertFalse(any(c[0] == "diskutil" for c in calls))

    def test_cmd_wildcard_one_session_mock_e2e(self):
        fake_fs: dict[str, bytes] = {}
        state = {"sessions": 0, "runs": []}

        class MockChannel:
            def __init__(self, allowed):
                self.allowed = set(allowed)

            def __enter__(self):
                state["sessions"] += 1
                return self

            def __exit__(self, *a):
                pass

            def read(self, n, missing=False):
                return fake_fs.get(n)

            def write(self, n, data):
                fake_fs[n] = data

            def remove(self, n):
                fake_fs.pop(n, None)

            def run_module(self, blob, stage_name, out_name="rampatch.result", trigger_name="libJit.so", force=False, **kw):
                fake_fs[stage_name] = blob
                fake_fs[trigger_name] = blob
                state["runs"].append(hashlib.sha256(blob).hexdigest())
                fake_fs[out_name] = b"RESULT=APPLY_OK feature=wildcard\n"
                return fake_fs[out_name], {}

        class MockJiritsu:
            Channel = MockChannel

        orig_logs = runner.LOGS_DIR
        try:
            with tempfile.TemporaryDirectory() as td:
                runner.LOGS_DIR = Path(td)
                results = runner.cmd_wildcard(jiritsu_mod=MockJiritsu)
                self.assertEqual(len(results), 2)
                self.assertEqual(state["sessions"], 1)
                self.assertEqual(len(state["runs"]), 2)
                self.assertEqual(len(fake_fs), 0)
        finally:
            runner.LOGS_DIR = orig_logs


class ReleasePackagerTests(unittest.TestCase):
    def test_desktop_zip_preserves_mac_exec_bits(self):
        with tempfile.TemporaryDirectory() as td:
            out_zip = Path(td) / "Project_Wildcard_a6700_Desktop.zip"
            info = package_release.build_desktop_zip(out_zip, repo_root=REPO_ROOT)
            self.assertGreater(info["files"], 30)
            with zipfile.ZipFile(out_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("Project_Wildcard_a6700/mac/Project_Wildcard_a6700.command", names)
                self.assertIn("Project_Wildcard_a6700/windows/00_Setup_WinUSB_Driver.cmd", names)
                self.assertIn("Project_Wildcard_a6700/windows/99_Restore_Normal_Windows_USB.cmd", names)
                self.assertIn("Project_Wildcard_a6700/windows/Project_Wildcard_a6700.cmd", names)
                self.assertNotIn("Project_Wildcard_a6700/android/settings.gradle.kts", names)
                zi = zf.getinfo("Project_Wildcard_a6700/mac/Project_Wildcard_a6700.command")
                self.assertEqual(zi.create_system, 3)
                self.assertEqual((zi.external_attr >> 16) & 0o777, 0o755)


if __name__ == "__main__":
    unittest.main(verbosity=2)
