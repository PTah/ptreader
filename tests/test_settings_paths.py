#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""books_root must accept any path: relative, absolute, drive letter, UNC.

Runs the real GUI binary in headless mode (--scan-report FILE) with a
temporary ptreader.conf next to it, which is exactly the code path users hit.
"""
from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "build" / "ptreader-win.exe"
FIXTURE = ROOT / "tests" / "fixtures" / "sample.fb2"


def fail(msg: str) -> None:
    print(f"FAIL: {msg}", file=sys.stderr)
    raise SystemExit(1)


def scan(exe_dir: Path, books_root: str, tag: str) -> dict[str, str]:
    (exe_dir / "ptreader.conf").write_text(f"books_root={books_root}\n", encoding="utf-8")
    report = exe_dir / f"report-{tag}.txt"
    if report.exists():
        report.unlink()
    proc = subprocess.run(
        [str(exe_dir / "ptreader-win.exe"), f"--scan-report={report}"],
        cwd=str(exe_dir),
        capture_output=True,
        text=True,
        timeout=60,
    )
    if not report.exists():
        fail(f"no scan report for {books_root!r} (rc={proc.returncode})\n{proc.stdout}{proc.stderr}")
    data: dict[str, str] = {}
    for line in report.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            data[k.strip()] = v.strip()
    data["_rc"] = str(proc.returncode)
    return data


def main() -> int:
    if not GUI.exists():
        print("test_settings_paths.py SKIP (no GUI binary)")
        return 0

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        exe_dir = work / "app"
        exe_dir.mkdir()
        shutil.copy2(GUI, exe_dir / "ptreader-win.exe")
        (exe_dir / "Books").mkdir()
        shutil.copy2(FIXTURE, exe_dir / "Books" / "sample.fb2")

        external = work / "elsewhere" / "library"
        external.mkdir(parents=True)
        shutil.copy2(FIXTURE, external / "sample.fb2")

        # 1. relative to the EXE
        r = scan(exe_dir, "Books", "rel")
        if r.get("count") != "1":
            fail(f"relative Books/ not scanned: {r}")

        # 2. absolute path outside the app directory
        r = scan(exe_dir, str(external), "abs")
        if r.get("count") != "1":
            fail(f"absolute path not scanned: {r}")

        # 3. drive-qualified path, when such a drive exists
        drive_root = Path(str(external)).drive + "\\"
        if drive_root and Path(drive_root).exists():
            r = scan(exe_dir, str(external), "drive")
            if r.get("count") != "1":
                fail(f"drive-qualified path not scanned: {r}")

        # 4. missing directory: reported, not silently empty
        r = scan(exe_dir, "NoSuchDirectory", "missing")
        if r.get("count") != "0":
            fail(f"missing directory produced books: {r}")
        if r.get("error") != "2":
            fail(f"missing directory error code {r.get('error')}, expected 2 (NOT_FOUND)")

        print("test_settings_paths.py OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
