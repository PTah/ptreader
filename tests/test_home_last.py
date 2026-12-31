#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Главный экран: после чтения книги она показывается как «последняя открытая».

Проверяем реальный сценарий: открыть книгу, выйти, запустить снова —
на главном экране должен быть блок с обложкой, названием и автором,
а не заглушка «Откройте любую книгу».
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
user32.SetProcessDPIAware()


def find_window(title="ptreader", timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("PtReaderWin", title)
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def click(hwnd, x, y):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, 0x0201, 1, lp)
    user32.PostMessageW(hwnd, 0x0202, 0, lp)
    time.sleep(0.5)


def key(hwnd, vk):
    user32.PostMessageW(hwnd, 0x0100, vk, 0)
    time.sleep(0.4)


def grab(hwnd):
    """Снимок окна через PrintWindow (не зависит от видимости рабочего стола)."""
    from PIL import Image  # noqa: PLC0415

    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    hdc = user32.GetWindowDC(hwnd)
    mdc = ctypes.windll.gdi32.CreateCompatibleDC(hdc)
    bmp = ctypes.windll.gdi32.CreateCompatibleBitmap(hdc, w, h)
    ctypes.windll.gdi32.SelectObject(mdc, bmp)
    if not user32.PrintWindow(hwnd, mdc, 2):
        ctypes.windll.gdi32.BitBlt(mdc, 0, 0, w, h, hdc, 0, 0, 0x00CC0020)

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
    ctypes.windll.gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB")
    ctypes.windll.gdi32.DeleteObject(bmp)
    ctypes.windll.gdi32.DeleteDC(mdc)
    user32.ReleaseDC(hwnd, hdc)
    return img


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
    for name in ("cover.fb2", "cover2.fb2"):
        shutil.copy2(ROOT / "tests" / "fixtures" / name, books / name)
    conf = app / "ptreader.conf"
    conf.write_text(f"books_root={books}\nfont_size=17\n", encoding="utf-8")

    # 1. первый запуск: читаем книгу
    proc = subprocess.Popen([str(app / "ptreader-win.exe")], cwd=str(app))
    try:
        hwnd = find_window()
        if not hwnd:
            print("FAIL: окно не появилось")
            return 1
        user32.SetWindowPos(hwnd, 0, 40, 30, 1180, 840, 0x0040)
        time.sleep(1.0)
        click(hwnd, 100, 350)  # первая книга в «последние добавленные»
        time.sleep(1.0)
        key(hwnd, 0x1B)  # ESC — назад на главный
        time.sleep(0.8)
        # В той же сессии после возврата должна появиться карточка последней книги
        # (раньше g.last_book не обновлялся до рестарта).
        shot_same = grab(hwnd)
        shot_same.save(OUT / "20-home-last-book-same-session.png")
        top_same = shot_same.crop((60, 100, shot_same.size[0] - 60, 340))
        colors_same = top_same.getcolors(maxcolors=200000) or []
        if len(colors_same) < 40:
            print(f"FAIL: после возврата из книги блок пуст (цветов {len(colors_same)})")
            return 1
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()

    saved = conf.read_text(encoding="utf-8")
    if "last_book=" not in saved or not saved.split("last_book=")[1].split("\n")[0].strip():
        print(f"FAIL: last_book не сохранён в конфиг:\n{saved}")
        return 1

    # 2. второй запуск: главный экран должен показать последнюю книгу
    proc = subprocess.Popen([str(app / "ptreader-win.exe")], cwd=str(app))
    try:
        hwnd = find_window()
        if not hwnd:
            print("FAIL: окно не появилось при втором запуске")
            return 1
        user32.SetWindowPos(hwnd, 0, 40, 30, 1180, 840, 0x0040)
        time.sleep(1.2)
        shot = grab(hwnd)
        shot.save(OUT / "20-home-last-book.png")

        # Блок последней книги занимает верхнюю треть. Если бы он был заглушкой,
        # там был бы однотонный фон: проверяем, что он «насыщен» (обложка+текст).
        top = shot.crop((60, 100, shot.size[0] - 60, 340))
        colors = top.getcolors(maxcolors=200000) or []
        if len(colors) < 40:
            print(f"FAIL: блок последней книги пуст (цветов {len(colors)})")
            return 1
        print(
            "test_home_last.py OK "
            f"(same-session={len(colors_same)} цветов, restart={len(colors)} цветов)"
        )
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
