#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Скриншоты экранов Windows-версии: главный, библиотека (все виды), чтение, настройки."""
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
OUT = ROOT / "build" / "screenshots"

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
user32.SetProcessDPIAware()


def find_window(title="ptreader", timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("PtReaderWin", title)
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def grab(hwnd):
    from PIL import Image  # noqa: PLC0415

    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    hdc = user32.GetWindowDC(hwnd)
    mdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(mdc, bmp)
    if not user32.PrintWindow(hwnd, mdc, 2):
        gdi32.BitBlt(mdc, 0, 0, w, h, hdc, 0, 0, 0x00CC0020)

    class BIH(ctypes.Structure):
        _fields_ = [
            ("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
            ("biPlanes", wt.WORD), ("biBitCount", wt.WORD),
            ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
            ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG),
            ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD),
        ]

    bi = BIH()
    bi.biSize = ctypes.sizeof(BIH)
    bi.biWidth = w
    bi.biHeight = -h
    bi.biPlanes = 1
    bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB")
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(hwnd, hdc)
    return img


def click(hwnd, x, y, wait=0.8):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, 0x0201, 1, lp)
    user32.PostMessageW(hwnd, 0x0202, 0, lp)
    time.sleep(wait)


def main() -> int:
    if not GUI.exists():
        print("нет build/ptreader-win.exe")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)

    work = Path(tempfile.mkdtemp())
    app = work / "app"
    app.mkdir()
    shutil.copy2(GUI, app / "ptreader-win.exe")
    books = work / "Books"
    books.mkdir()
    for name in ("cover.fb2", "cover2.fb2", "sample.fb2"):
        src = ROOT / "tests" / "fixtures" / name
        if src.exists():
            shutil.copy2(src, books / name)
    (app / "ptreader.conf").write_text(
        f"books_root={books}\nfont_size=17\n", encoding="utf-8"
    )

    proc = subprocess.Popen([str(app / "ptreader-win.exe")], cwd=str(app))
    try:
        hwnd = find_window()
        if not hwnd:
            print("FAIL: окно не появилось")
            return 1
        user32.SetWindowPos(hwnd, 0, 40, 30, 1180, 860, 0x0040)
        time.sleep(1.5)

        rc = wt.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(rc))
        cw = rc.right
        print(f"клиент {cw}x{rc.bottom}")

        grab(hwnd).save(OUT / "90-win-home.png")

        # «Библиотека» — между «Обновить» и «Настройки»
        click(hwnd, cw - 40 - 104 + 42 - 54, 28 + 16)
        grab(hwnd).save(OUT / "91-win-library-all.png")

        # вкладки: измеряем по тексту, но проще — фиксированные позиции
        # после отрисовки: первая вкладка начинается с x=32
        for idx, name in enumerate(["all", "authors", "series", "recent", "unread"]):
            # вкладки идут подряд, сдвиг ~ (ширина текста + 28 + 8)
            x = 32 + [0, 132, 276, 396, 500][idx] + 40
            click(hwnd, x, 110)
            grab(hwnd).save(OUT / f"9{2 + idx}-win-library-{name}.png")

        # «Настройки»
        click(hwnd, cw - 40 - 32, 28 + 16)
        grab(hwnd).save(OUT / "97-win-settings.png")

        print("ok:", ", ".join(p.name for p in sorted(OUT.glob("9*.png"))))
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
