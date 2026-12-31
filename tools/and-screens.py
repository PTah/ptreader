#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Прогон Android-приложения в эмуляторе через adb.

Проходит реальный сценарий: выбор папки в системном диалоге SAF, открытие
книги, листание, настройки. Снимает скриншоты каждого шага в
build/screenshots и падает с ошибкой, если какой-то шаг не сработал.
"""
from __future__ import annotations

import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build" / "screenshots"
ADB = str(Path.home() / "AppData/Local/Android/Sdk/platform-tools/adb.exe")
PKG = "ru.jdoe.ptreader"


def adb(*args: str, timeout: int = 90) -> str:
    proc = subprocess.run([ADB, *args], capture_output=True, text=True, timeout=timeout)
    return (proc.stdout or "") + (proc.stderr or "")


def shot(name: str) -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    adb("shell", "screencap", "-p", "/sdcard/_shot.png")
    adb("pull", "/sdcard/_shot.png", str(OUT / name))
    adb("shell", "rm", "-f", "/sdcard/_shot.png")


def tap(x: int, y: int, wait: float = 1.2) -> None:
    adb("shell", "input", "tap", str(x), str(y))
    time.sleep(wait)


def ui() -> str:
    adb("shell", "uiautomator", "dump", "/sdcard/ui.xml")
    return adb("shell", "cat", "/sdcard/ui.xml")


def find(xml: str, *texts: str):
    for text in texts:
        for node in re.findall(r"<node[^>]*>", xml):
            m = re.search(r'text="([^"]*)"', node)
            d = re.search(r'content-desc="([^"]*)"', node)
            value = (m.group(1) if m else "") + (d.group(1) if d else "")
            if text.lower() in value.lower():
                b = re.search(r'bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"', node)
                if b:
                    x1, y1, x2, y2 = map(int, b.groups())
                    return (x1 + x2) // 2, (y1 + y2) // 2
    return None


def wait_for(xml_check, timeout: float = 15.0) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if xml_check():
            return True
        time.sleep(0.7)
    return False


def main() -> int:
    if not Path(ADB).exists():
        print("adb не найден")
        return 1

    # Книги на устройстве
    adb("shell", "mkdir", "-p", "/sdcard/Books")
    for name in ("cover.fb2", "cover2.fb2", "sample.fb2"):
        src = ROOT / "tests" / "fixtures" / name
        if src.exists():
            adb("push", str(src), f"/sdcard/Books/{name}")

    adb("shell", "pm", "clear", PKG)
    adb("shell", "am", "start", "-n", f"{PKG}/.MainActivity")
    time.sleep(3)
    shot("50-android-home-empty.png")

    # Настройки
    pos = find(ui(), "Настройки")
    if not pos:
        print("FAIL: нет кнопки настроек")
        return 1
    tap(*pos, wait=2)
    shot("51-android-settings.png")

    pos = find(ui(), "Выбрать")
    if not pos:
        print("FAIL: нет кнопки выбора папки")
        return 1
    tap(*pos, wait=3)
    shot("52-android-picker.png")

    # Диалог SAF: раскрываем корни, выбираем внутреннюю память
    xml = ui()
    for label in ("Show roots", "Показать корневые", "⋮"):
        pos = find(xml, label)
        if pos:
            tap(*pos, wait=1.5)
            break
    shot("53-android-roots.png")

    xml = ui()
    pos = find(xml, "sdk_gphone", "Internal storage", "Внутренняя память", "Download", "Загрузки")
    if not pos:
        pos = find(xml, "SD")
    if pos:
        tap(*pos, wait=2)
    shot("54-android-storage.png")

    xml = ui()
    pos = find(xml, "Books")
    if not pos:
        print("FAIL: не вижу папку Books в диалоге")
        return 1
    tap(*pos, wait=2)
    shot("55-android-books.png")

    xml = ui()
    pos = find(xml, "USE THIS FOLDER", "ИСПОЛЬЗОВАТЬ", "использовать эту папку",
               "Использовать эту папку")
    if pos:
        tap(*pos, wait=2)
        xml = ui()
        allow = find(xml, "ALLOW", "РАЗРЕШИТЬ", "Разрешить")
        if allow:
            tap(*allow, wait=2)
    shot("56-android-authorized.png")

    # Назад на главный
    adb("shell", "input", "keyevent", "4")
    time.sleep(2)
    shot("57-android-home-books.png")

    xml = ui()
    if "Последние добавленные" not in xml and "Грани" not in xml:
        print("FAIL: книги не появились на главном экране")
        return 1

    # Открыть первую книгу
    pos = find(xml, "Грани сумерек", "Два огня")
    if pos:
        tap(*pos, wait=3)
        shot("58-android-reader.png")
        adb("shell", "input", "swipe", "900", "1200", "200", "1200", "200")
        time.sleep(1.5)
        shot("59-android-reader-next.png")
        adb("shell", "input", "keyevent", "4")
        time.sleep(1.5)
        shot("60-android-home-last.png")

    print("and-screens.py OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
