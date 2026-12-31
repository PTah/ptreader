#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Кнопки Windows-версии должны открывать свой экран.

Координаты берутся из самого приложения (--ui-report), поэтому тест не
зависит от вёрстки: если кнопка переехала, тест продолжит попадать точно в неё.

Проверяется:
  * «Настройки» открывает настройки, а не последнюю книгу;
  * «Библиотека» открывает библиотеку и переключает все виды;
  * клик по строке библиотеки открывает книгу.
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

MODES = ["all", "authors", "series", "recent", "unread"]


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


def click(hwnd, x, y, wait=0.9):
    lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, 0x0201, 1, lp)
    user32.PostMessageW(hwnd, 0x0202, 0, lp)
    time.sleep(wait)


def read_report(path: Path) -> dict[str, str]:
    data: dict[str, str] = {}
    if not path.exists():
        return data
    for line in path.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            data[k.strip()] = v.strip()
    return data


def center(rect: str) -> tuple[int, int]:
    x1, y1, x2, y2 = (int(v) for v in rect.split(","))
    return (x1 + x2) // 2, (y1 + y2) // 2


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
    conf = app / "ptreader.conf"
    conf.write_text(f"books_root={books}\nfont_size=17\n", encoding="utf-8")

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
        time.sleep(1.6)

        if not read_report(report):
            print("FAIL: приложение не пишет ui-report")
            return 1

        # 1. Открываем книгу из карточки «последняя», возвращаемся — так у
        #    пользователя появляется последняя книга, и проверяем «Настройки».
        ui = read_report(report)
        click(hwnd, -1, -1, wait=0.1)  # прогрев
        img = grab(hwnd)
        # карточка последней книги: если книг нет, кликнем первую строку ниже
        rect = ui.get("home.last", "0,0,0,0")
        if rect != "0,0,0,0":
            click(hwnd, *center(rect))
            time.sleep(1.2)
            # вернуться: «Библиотека» в шапке чтения не нужна, жмём Esc
            user32.PostMessageW(hwnd, 0x0100, 0x1B, 0)  # VK_ESCAPE
            time.sleep(1.0)

        ui = read_report(report)
        if ui.get("view") != "0":
            print(f"FAIL: не вернулись на главный экран (view={ui.get('view')})")
            return 1

        # 2. «Настройки» — по координатам из отчёта
        sx, sy = center(ui["home.settings"])
        click(hwnd, sx, sy, wait=1.2)
        ui = read_report(report)
        grab(hwnd).save(OUT / "91-win-settings.png")
        if ui.get("view") != "2":
            print(f"FAIL: «Настройки» ({sx},{sy}) дали view={ui.get('view')}, ожидалось 2")
            return 1

        # назад на главный
        # назад на главный: Esc
        user32.PostMessageW(hwnd, 0x0100, 0x1B, 0)
        time.sleep(1.2)
        ui = read_report(report)
        if ui.get("view") != "0":
            print("FAIL: не вернулись из настроек")
            return 1

        # 3. «Библиотека»
        lx, ly = center(ui["home.library"])
        click(hwnd, lx, ly, wait=1.2)
        ui = read_report(report)
        grab(hwnd).save(OUT / "92-win-library-all.png")
        if ui.get("view") != "3":
            print(f"FAIL: «Библиотека» ({lx},{ly}) дала view={ui.get('view')}, ожидалось 3")
            return 1
        if int(ui.get("books", "0")) < 1:
            print("FAIL: библиотека пуста")
            return 1

        # 4. Все виды
        for mode in MODES:
            key = f"library.tab.{mode}"
            if key not in ui:
                print(f"FAIL: нет вкладки {mode}")
                return 1
            click(hwnd, *center(ui[key]), wait=1.0)
            ui = read_report(report)
            got = ui.get("mode")
            if got != str(MODES.index(mode)):
                print(f"FAIL: вкладка {mode} дала mode={got}")
                return 1
            grab(hwnd).save(OUT / f"93-win-library-{mode}.png")
            if int(ui.get("rows", "0")) < 1:
                print(f"FAIL: вкладка {mode} не показала книг")
                return 1

        # 5. Клик по первой строке открывает книгу
        click(hwnd, *center(ui["library.row0"]), wait=1.5)
        ui = read_report(report)
        grep = grab(hwnd)
        grep.save(OUT / "94-win-reader.png")
        if ui.get("view") != "1":
            print(f"FAIL: строка библиотеки не открыла книгу (view={ui.get('view')})")
            return 1

        print("test_win_buttons.py OK (настройки, библиотека, все виды, открытие книги)")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
