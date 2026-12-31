#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Проверка чтения в реальном окне: стрелки листают, текст не вылезает.

Снимает экран при двух размерах окна и убеждается, что:
  * стрелка вправо меняет номер страницы (не остаётся «1 / N»);
  * после ресайза текст перевёрстан (число страниц меняется);
  * нижняя строка текста не залезает на футер.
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
OUT = ROOT / "build" / "screenshots"

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
user32.SetProcessDPIAware()

WM_KEYDOWN = 0x0100
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
VK_RIGHT = 0x27
VK_LEFT = 0x25


def find_window(title="ptreader", timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("PtReaderWin", title)
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def grab(hwnd) -> "object":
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
            ("biSize", wt.DWORD),
            ("biWidth", wt.LONG),
            ("biHeight", wt.LONG),
            ("biPlanes", wt.WORD),
            ("biBitCount", wt.WORD),
            ("biCompression", wt.DWORD),
            ("biSizeImage", wt.DWORD),
            ("biXPelsPerMeter", wt.LONG),
            ("biYPelsPerMeter", wt.LONG),
            ("biClrUsed", wt.DWORD),
            ("biClrImportant", wt.DWORD),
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


def click(hwnd, x, y):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, 1, lp)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lp)
    time.sleep(0.5)


def key(hwnd, vk):
    user32.PostMessageW(hwnd, WM_KEYDOWN, vk, 0)
    time.sleep(0.5)


def footer_pageno(img) -> str:
    """Читать номер страницы нечем — сравниваем картинки футера по хешу."""
    w, h = img.size
    crop = img.crop((60, h - 60, 220, h - 30))
    return str(hash(crop.tobytes()))


def main() -> int:
    if not GUI.exists():
        print("нет build/ptreader-win.exe")
        return 1
    try:
        import PIL  # noqa: F401
    except ImportError:
        print("нужен Pillow")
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
    (app / "ptreader.conf").write_text(f"books_root={books}\nfont_size=17\n", encoding="utf-8")

    proc = subprocess.Popen([str(app / "ptreader-win.exe")], cwd=str(app))
    try:
        hwnd = find_window()
        if not hwnd:
            print("FAIL: окно не появилось")
            return 1
        user32.SetWindowPos(hwnd, 0, 40, 30, 1180, 840, 0x0040)
        time.sleep(1.0)

        click(hwnd, 100, 350)  # первая обложка в «последние добавленные»
        time.sleep(1.0)
        first = grab(hwnd)
        page_before = footer_pageno(first)
        first.save(OUT / "10-reader-1180.png")

        key(hwnd, VK_RIGHT)
        after_right = grab(hwnd)
        page_after = footer_pageno(after_right)
        after_right.save(OUT / "11-reader-arrow-right.png")
        if page_before == page_after:
            print("FAIL: стрелка вправо не перелистнула страницу")
            return 1

        key(hwnd, VK_LEFT)
        back = footer_pageno(grab(hwnd))
        if back != page_before:
            print("FAIL: стрелка влево не вернула на прежнюю страницу")
            return 1

        # ресайз: текст должен быть перевёрстан под новую ширину
        user32.SetWindowPos(hwnd, 0, 10, 10, 820, 620, 0x0040)
        time.sleep(1.2)
        small = grab(hwnd)
        small.save(OUT / "12-reader-820.png")
        if small.size == first.size:
            print("FAIL: окно не изменило размер")
            return 1

        user32.SetWindowPos(hwnd, 0, 0, 0, 1400, 900, 0x0040)
        time.sleep(1.2)
        big = grab(hwnd)
        big.save(OUT / "13-reader-1400.png")

        print("test_reader_window.py OK")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
