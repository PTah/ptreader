#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Windows: логин и токен сохраняются с экрана «Настройки»."""
from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "build" / "ptreader-win.exe"

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()
user32.FindWindowW.restype = ctypes.c_void_p
user32.GetDlgItem.restype = ctypes.c_void_p
user32.GetDlgItem.argtypes = [ctypes.c_void_p, ctypes.c_int]
user32.SendMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_wchar_p]
user32.SendMessageW.restype = ctypes.c_ssize_t


def find_window(timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("PtReaderWin", "ptreader")
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def click(hwnd, x, y, wait=0.5):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, 0x0201, 1, lp)
    user32.PostMessageW(hwnd, 0x0202, 0, lp)
    time.sleep(wait)


def read_report(path: Path) -> dict[str, str]:
    data: dict[str, str] = {}
    if not path.exists():
        return data
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            data[k] = v
    return data


def center(spec: str) -> tuple[int, int]:
    left, top, right, bottom = [int(x) for x in spec.split(",")]
    return (left + right) // 2, (top + bottom) // 2


def main() -> int:
    if not GUI.exists():
        print("skip: нет", GUI)
        return 0

    work = Path(tempfile.mkdtemp())
    app = work / "app"
    app.mkdir()
    shutil.copy2(GUI, app / "ptreader-win.exe")
    books = work / "Books"
    books.mkdir()
    shutil.copy2(ROOT / "tests" / "fixtures" / "sample.fb2", books / "sample.fb2")
    (app / "ptreader.conf").write_text(f"books_root={books}\nfont_size=18\n", encoding="utf-8")
    report = work / "ui.txt"
    proc = subprocess.Popen(
        [str(app / "ptreader-win.exe"), f"--ui-report={report}"], cwd=str(app)
    )
    try:
        hwnd = find_window()
        if not hwnd:
            print("FAIL: окно не появилось")
            return 1
        user32.SetWindowPos(hwnd, 0, 40, 30, 1180, 860, 0x0040)
        time.sleep(1.2)
        ui = read_report(report)
        if "home.settings" not in ui:
            print("FAIL: нет home.settings")
            return 1
        click(hwnd, *center(ui["home.settings"]))
        time.sleep(0.4)
        # SetWindowText из другого процесса не меняет буфер EDIT; нужен WM_SETTEXT.
        user32.SendMessageW(user32.GetDlgItem(hwnd, 101), 0x000C, 0, "https://ptsync.jdoe.ru")
        user32.SendMessageW(user32.GetDlgItem(hwnd, 102), 0x000C, 0, "reader")
        user32.SendMessageW(user32.GetDlgItem(hwnd, 103), 0x000C, 0, "win-token-test")
        ui = read_report(report)
        if ui.get("settings.save", "0,0,0,0") == "0,0,0,0":
            print("FAIL: кнопка Сохранить не попала в ui-report")
            return 1
        click(hwnd, *center(ui["settings.save"]))
        time.sleep(0.4)
        conf = (app / "ptreader.conf").read_text(encoding="utf-8")
        if "sync_user=reader" not in conf or "sync_token=win-token-test" not in conf:
            print(conf)
            print("FAIL: настройки синхронизации не записались")
            return 1
        print("test_win_sync_settings.py OK")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
