#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Воспроизведение бага: «Настройки» открывает книгу.

Условие как у пользователя: в конфиге уже записан last_book, на главном есть
карточка последней книги. Проверяем, что клик по кнопке «Настройки» не
попадает в карточку.
"""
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


def find_window(title="ptreader", timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("PtReaderWin", title)
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def read_report(path: Path) -> dict[str, str]:
    data: dict[str, str] = {}
    if not path.exists():
        return data
    for line in path.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            data[k.strip()] = v.strip()
    return data


def click(hwnd, x, y, wait=1.0):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, 0x0201, 1, lp)
    user32.PostMessageW(hwnd, 0x0202, 0, lp)
    time.sleep(wait)


def overlap(a: str, b: str) -> bool:
    ax1, ay1, ax2, ay2 = (int(v) for v in a.split(","))
    bx1, by1, bx2, by2 = (int(v) for v in b.split(","))
    return not (ax2 <= bx1 or bx2 <= ax1 or ay2 <= by1 or by2 <= ay1)


def main() -> int:
    work = Path(tempfile.mkdtemp())
    app = work / "app"
    app.mkdir()
    shutil.copy2(GUI, app / "ptreader-win.exe")
    books = work / "Books"
    books.mkdir()
    for name in ("cover.fb2", "cover2.fb2", "sample.fb2"):
        shutil.copy2(ROOT / "tests" / "fixtures" / name, books / name)

    # как у пользователя: книга уже открывалась
    (app / "ptreader.conf").write_text(
        f"books_root={books}\nfont_size=17\nlast_book=fnv1a-5d4ce272f8355270\n",
        encoding="utf-8",
    )

    report = app / "ui.txt"
    proc = subprocess.Popen(
        [str(app / "ptreader-win.exe"), f"--ui-report={report}"], cwd=str(app)
    )
    try:
        hwnd = find_window()
        if not hwnd:
            print("FAIL: окно не появилось")
            return 1
        user32.SetWindowPos(hwnd, 0, 40, 30, 1180, 860, 0x0040)
        time.sleep(1.8)

        ui = read_report(report)
        last = ui.get("home.last", "0,0,0,0")
        settings = ui.get("home.settings", "0,0,0,0")
        library = ui.get("home.library", "0,0,0,0")
        print(f"card={last}  settings={settings}  library={library}")

        if last != "0,0,0,0" and overlap(last, settings):
            print("FAIL: карточка книги перекрывает кнопку «Настройки»")
            return 1
        if last != "0,0,0,0" and overlap(last, library):
            print("FAIL: карточка книги перекрывает кнопку «Библиотека»")
            return 1

        # клик по центру кнопки настроек должен открыть настройки
        x1, y1, x2, y2 = (int(v) for v in settings.split(","))
        click(hwnd, (x1 + x2) // 2, (y1 + y2) // 2, wait=1.3)
        ui = read_report(report)
        if ui.get("view") != "2":
            print(f"FAIL: клик по «Настройки» дал view={ui.get('view')} (1 = чтение)")
            return 1

        print("test_win_settings_bug.py OK")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
