#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Скриншоты экранов ptreader-win.exe для визуальной проверки.

Копирует EXE и книгу с обложкой во временный каталог, запускает приложение,
снимает окно и переключает экраны через клавиши/клики.
"""
from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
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

SW_RESTORE = 9


def find_window(title: str, timeout: float = 20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("PtReaderWin", title)
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def screenshot(hwnd, path: Path) -> None:
    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    if w <= 0 or h <= 0:
        raise RuntimeError("окно нулевого размера")

    hdc = user32.GetWindowDC(hwnd)
    mdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(mdc, bmp)
    ok = user32.PrintWindow(hwnd, mdc, 2)  # PW_RENDERFULLCONTENT
    if not ok:
        gdi32.BitBlt(mdc, 0, 0, w, h, hdc, 0, 0, 0x00CC0020)

    class BITMAPINFOHEADER(ctypes.Structure):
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

    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth = w
    bi.biHeight = -h
    bi.biPlanes = 1
    bi.biBitCount = 32
    bi.biCompression = 0

    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    from PIL import Image  # noqa: PLC0415

    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1)
    img.convert("RGB").save(path)

    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(hwnd, hdc)


def click(hwnd, x: int, y: int) -> None:
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, 0x0201, 1, lp)  # WM_LBUTTONDOWN
    user32.PostMessageW(hwnd, 0x0202, 0, lp)  # WM_LBUTTONUP
    time.sleep(0.4)


def main() -> int:
    if not GUI.exists():
        print("нет build/ptreader-win.exe")
        return 1
    try:
        import PIL  # noqa: F401
    except ImportError:
        print("нужен Pillow: pip install pillow")
        return 1

    OUT.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp())
    app = work / "app"
    app.mkdir()
    import shutil

    shutil.copy2(GUI, app / "ptreader-win.exe")
    books = work / "Books"
    books.mkdir()
    for name in ("sample.fb2", "cover.fb2", "cover2.fb2"):
        src = ROOT / "tests" / "fixtures" / name
        if src.exists():
            shutil.copy2(src, books / name)
    (app / "ptreader.conf").write_text(f"books_root={books}\nfont_size=17\n", encoding="utf-8")

    proc = subprocess.Popen([str(app / "ptreader-win.exe")], cwd=str(app))
    try:
        hwnd = find_window("ptreader")
        if not hwnd:
            print("окно не появилось")
            return 1
        user32.ShowWindow(hwnd, SW_RESTORE)
        user32.SetWindowPos(hwnd, 0, 60, 40, 1200, 860, 0x0040)
        time.sleep(1.0)
        screenshot(hwnd, OUT / "01-home-empty.png")

        # открыть первую книгу из блока «последние добавленные»
        click(hwnd, 100, 350)
        time.sleep(1.2)
        screenshot(hwnd, OUT / "02-reader.png")

        # следующая страница стрелкой
        user32.PostMessageW(hwnd, 0x0100, 0x27, 0)  # WM_KEYDOWN VK_RIGHT
        time.sleep(0.6)
        screenshot(hwnd, OUT / "03-reader-page2.png")

        # назад в библиотеку
        user32.PostMessageW(hwnd, 0x0100, 0x1B, 0)  # VK_ESCAPE
        time.sleep(0.8)
        screenshot(hwnd, OUT / "04-home-last.png")

        # настройки: клик по левому верхнему углу под заголовком не нужен —
        # экран настроек открывается кнопкой в меню; используем клавишу F1-подобного нет,
        # поэтому кликаем по иконке-строке «Чтение без лишнего» не требуется.
        print("screenshots:", ", ".join(p.name for p in sorted(OUT.glob("*.png"))))
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
