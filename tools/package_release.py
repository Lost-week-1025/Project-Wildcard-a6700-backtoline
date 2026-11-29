#!/usr/bin/env python3
"""package_release.py -- Deterministic Desktop Release ZIP packager for Project Wildcard a6700.

Builds `Project_Wildcard_a6700_Desktop.zip` cleanly from any OS (Windows, macOS, Linux) while
preserving Unix execute bits (`0o755`, ZipInfo.create_system = 3) on `mac/*.command` and
`runner/*.py` so macOS Finder double-click works without missing execute permissions.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

INCLUDE_ROOT_FILES = (
    "README.md",
    "LICENSE",
)

INCLUDE_DIRS = (
    "docs",
    "mac",
    "payloads",
    "runner",
    "windows",
)

SKIP_DIR_NAMES = {
    ".git",
    ".venv",
    ".venv_mac",
    "__pycache__",
    "bin",
    "logs",
    "dist",
    "build",
}

SKIP_SUFFIXES = {".pyc", ".pyo", ".log", ".tmp"}

EXEC_SUFFIXES = {".command", ".sh"}


def _is_executable_rel(rel_posix: str) -> bool:
    p = Path(rel_posix)
    if p.suffix in EXEC_SUFFIXES:
        return True
    if rel_posix == "runner/a6700_ram_runner.py":
        return True
    return False


def _add_file_to_zip(zf: zipfile.ZipFile, src: Path, arcname: str, executable: bool) -> None:
    data = src.read_bytes()
    if src.suffix in EXEC_SUFFIXES and b"\r" in data:
        raise ValueError(f"{arcname} contains CRLF (\\r) which breaks macOS bash!")

    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.date_time = (2026, 11, 29, 0, 0, 0)
    # Mark as Unix-created so macOS Unzip preserves execute bits cleanly!
    zi.create_system = 3
    mode = 0o100755 if executable else 0o100644
    zi.external_attr = mode << 16
    zf.writestr(zi, data)


def build_desktop_zip(
    output_zip: Path,
    *,
    repo_root: Path = REPO_ROOT,
    top_folder: str = "Project_Wildcard_a6700",
    wdi_simple: Path | None = None,
    wdi_license: Path | None = None,
) -> dict:
    """Create a clean, verified Windows + macOS Desktop ZIP archive."""
    output_zip.parent.mkdir(parents=True, exist_ok=True)
    added: list[str] = []

    with zipfile.ZipFile(output_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for fname in INCLUDE_ROOT_FILES:
            src = repo_root / fname
            if src.is_file():
                arc = f"{top_folder}/{fname}"
                _add_file_to_zip(zf, src, arc, executable=False)
                added.append(arc)

        for dname in INCLUDE_DIRS:
            root_dir = repo_root / dname
            if not root_dir.is_dir():
                continue
            for cur, dirs, files in os.walk(root_dir):
                dirs[:] = sorted(d for d in dirs if d not in SKIP_DIR_NAMES)
                for fn in sorted(files):
                    src = Path(cur) / fn
                    if src.suffix in SKIP_SUFFIXES or fn in (".DS_Store", "Thumbs.db"):
                        continue
                    rel_posix = src.relative_to(repo_root).as_posix()
                    arc = f"{top_folder}/{rel_posix}"
                    _add_file_to_zip(zf, src, arc, executable=_is_executable_rel(rel_posix))
                    added.append(arc)

        if wdi_simple is not None:
            if not wdi_simple.is_file():
                raise FileNotFoundError(f"Missing wdi-simple.exe: {wdi_simple}")
            arc = f"{top_folder}/windows/bin/wdi-simple.exe"
            _add_file_to_zip(zf, wdi_simple, arc, executable=True)
            added.append(arc)
            if wdi_license is not None and wdi_license.is_file():
                lic_arc = f"{top_folder}/windows/bin/LICENSE-LGPL3.txt"
                _add_file_to_zip(zf, wdi_license, lic_arc, executable=False)
                added.append(lic_arc)

    # Self-verify generated archive Unix execute bits on mac/*.command
    with zipfile.ZipFile(output_zip, "r") as zf:
        for info in zf.infolist():
            if info.filename.endswith(".command"):
                if info.create_system != 3:
                    raise RuntimeError(f"{info.filename} missing Unix create_system=3")
                perm = (info.external_attr >> 16) & 0o777
                if (perm & 0o111) == 0:
                    raise RuntimeError(f"{info.filename} missing +x permission (got {oct(perm)})")

    sha = hashlib.sha256(output_zip.read_bytes()).hexdigest()
    return {
        "output": str(output_zip),
        "files": len(added),
        "bytes": output_zip.stat().st_size,
        "sha256": sha,
    }


def main() -> None:
    ap = argparse.ArgumentParser(description="Build Project_Wildcard_a6700_Desktop.zip")
    ap.add_argument("--out", type=Path, default=REPO_ROOT / "dist" / "Project_Wildcard_a6700_Desktop.zip")
    ap.add_argument("--wdi-simple", type=Path, default=None, help="Optional CI-built wdi-simple.exe to bundle")
    ap.add_argument("--wdi-license", type=Path, default=None, help="Optional LGPL-3.0 license file for libwdi")
    args = ap.parse_args()

    res = build_desktop_zip(args.out, wdi_simple=args.wdi_simple, wdi_license=args.wdi_license)
    print(f"[OK] Built {res['output']} ({res['files']} files, {res['bytes']:,} B)")
    print(f"     SHA-256: {res['sha256']}")


if __name__ == "__main__":
    main()
