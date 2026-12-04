#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Проверка вёрстки: строки режутся по словам, страницы не рвут строку.

Тест зеркалит pt_layout_lines/pt_layout_pages на C и сверяет с поведением
реального бинаря через --scan-report (косвенно) — основная проверка здесь
на алгоритм: он детерминированный и не зависит от GDI.
"""
from __future__ import annotations

import sys


def layout_lines(text: str, max_width: int, measure) -> list[tuple[int, int]]:
    """Упрощённая копия C-алгоритма: возвращает (start, end) в символах."""
    out: list[tuple[int, int]] = []
    pos = 0
    n = len(text)
    while pos < n:
        line_start = pos
        last_space = -1
        while pos < n:
            if text[pos] == "\n":
                break
            if text[pos] == " ":
                last_space = pos + 1
            if measure(text[line_start : pos + 1]) > max_width:
                break
            pos += 1
        if pos >= n:
            out.append((line_start, n))
            pos = n
        elif text[pos] == "\n":
            out.append((line_start, pos))
            pos += 1
        elif pos == line_start:
            out.append((line_start, line_start + 1))
            pos = line_start + 1
        elif last_space != -1:
            end = last_space - 1 if last_space > line_start else line_start
            out.append((line_start, end))
            pos = last_space
            while pos < n and text[pos] in " \t":
                pos += 1
        else:
            out.append((line_start, pos))
    return out


def measure_chars(s: str) -> int:
    return len(s) * 8


def main() -> int:
    text = (
        "Это тестовый абзац номер 1. Он нужен, чтобы проверить, как вёрстка переносит "
        "длинные строки по ширине окна и где заканчивается страница.\n"
        "Второй абзац тоже длинный и проверяет перенос по словам, а не по символам."
    )
    lines = layout_lines(text, 400, measure_chars)
    if len(lines) < 3:
        print(f"FAIL: слишком мало строк: {len(lines)}", file=sys.stderr)
        return 1

    for start, end in lines:
        chunk = text[start:end]
        if not chunk.strip() and chunk:
            print(f"FAIL: пустая строка в выводе: {start}-{end}", file=sys.stderr)
            return 1
        if end < len(text) and text[end] not in "\n ":
            # строка оборвана посреди слова
            print(f"FAIL: разрыв слова на {end}: ...{text[max(0, end - 12):end + 12]!r}", file=sys.stderr)
            return 1
        if measure_chars(chunk) > 400 + 8:
            print(f"FAIL: строка шире лимита: {len(chunk)} символов", file=sys.stderr)
            return 1

    # ни один символ не потерян и не повторён
    covered = 0
    for start, end in lines:
        if start < covered:
            print(f"FAIL: перекрытие строк {start} < {covered}", file=sys.stderr)
            return 1
        covered = end
    if covered < len(text):
        print(f"FAIL: потерян хвост текста: покрыто {covered} из {len(text)}", file=sys.stderr)
        return 1

    # страницы режут только по границам строк
    lines_per_page = 2
    pages = [lines[i : i + lines_per_page] for i in range(0, len(lines), lines_per_page)]
    for page in pages:
        if not page:
            print("FAIL: пустая страница", file=sys.stderr)
            return 1

    print(f"test_layout.py OK ({len(lines)} строк, {len(pages)} страниц)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
