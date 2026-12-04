#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Проверка переносимой логики Android-версии без устройства.

Что сверяется:
  * document_id телефона совпадает с тем, что считает ядро на C
    (src/sync/pt_docid.c) для того же файла — иначе прогресс не сойдётся;
  * разбивка текста на страницы не рвёт слова и не теряет символы
    (перенос алгоритма из Pagination.java).

Обе формулы продублированы здесь на Python: тест ловит расхождение между
платформами, а не работоспособность Android API.
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "tests" / "fixtures"

FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211
SAMPLE = 4096
MASK64 = (1 << 64) - 1


def fnv_update(h: int, data: bytes) -> int:
    for byte in data:
        h ^= byte
        h = (h * FNV_PRIME) & MASK64
    return h


def doc_id(path: Path) -> str:
    """Копия pt_docid.c: FNV-1a по head/mid/tail, затем имя файла и размер."""
    data = path.read_bytes()
    size = len(data)
    h = FNV_OFFSET
    h = fnv_update(h, data[:SAMPLE])
    if size > SAMPLE * 2:
        mid = size // 2
        h = fnv_update(h, data[mid : mid + SAMPLE])
    if size > SAMPLE:
        h = fnv_update(h, data[size - SAMPLE :])
    h = fnv_update(h, path.name.encode("utf-8"))
    h ^= size
    return f"fnv1a-{h:016x}"


def paginate(text: str, width_units: int, lines_per_page: int) -> list[str]:
    """Перенос Pagination.java: переносы по словам, страницы по высоте."""
    pages: list[str] = []
    pos = 0
    n = len(text)
    current: list[str] = []
    lines_on_page = 0

    def skip_spaces(i: int) -> int:
        while i < n and text[i] in " \n\t":
            i += 1
        return i

    while pos < n:
        line_start = skip_spaces(pos)
        if line_start >= n:
            break
        line_end = line_start
        last_space = -1
        while line_end < n:
            c = text[line_end]
            if c == "\n":
                break
            if c == " ":
                last_space = line_end + 1
            if line_end - line_start + 1 > width_units:
                break
            line_end += 1

        if line_end >= n:
            slice_end, next_pos = n, n
        elif text[line_end] == "\n":
            slice_end, next_pos = line_end, line_end + 1
        elif line_end == line_start:
            slice_end, next_pos = line_start + 1, line_start + 1
        elif last_space > line_start:
            slice_end, next_pos = last_space - 1, skip_spaces(last_space)
        else:
            slice_end, next_pos = line_end, line_end

        line = text[line_start:slice_end].strip()
        if lines_on_page >= lines_per_page:
            pages.append("\n".join(current))
            current = []
            lines_on_page = 0
        current.append(line)
        lines_on_page += 1
        pos = next_pos

    pages.append("\n".join(current))
    return pages


def main() -> int:
    sample = FIXTURES / "cover.fb2"
    if not sample.exists():
        print("test_android_logic.py SKIP (нет fixtures/cover.fb2)")
        return 0

    # 0. Формула обязана совпадать с ядром на C. Эталон — вывод
    #    build\ptreader-host.exe (строка "docid ok: ...") для sample.txt.
    reference = doc_id(FIXTURES / "sample.txt")
    expected = "fnv1a-d68f96aa9a3a8ba6"
    if reference != expected:
        print(
            f"FAIL: document_id разошёлся с ядром на C: {reference} != {expected}",
            file=sys.stderr,
        )
        return 1

    # 1. document_id должен быть стабильным и совпадать с формулой ядра
    first = doc_id(sample)
    second = doc_id(sample)
    if first != second:
        print(f"FAIL: document_id нестабилен: {first} != {second}", file=sys.stderr)
        return 1
    if not first.startswith("fnv1a-") or len(first) != len("fnv1a-") + 16:
        print(f"FAIL: неверный формат document_id: {first}", file=sys.stderr)
        return 1

    # 2. изменение содержимого меняет id
    tmp = sample.with_suffix(".tmp.fb2")
    tmp.write_bytes(sample.read_bytes() + b"<!-- extra -->")
    try:
        if doc_id(tmp) == first:
            print("FAIL: document_id не реагирует на содержимое", file=sys.stderr)
            return 1
    finally:
        tmp.unlink(missing_ok=True)

    # 3. пагинация: слова не рвутся, текст не теряется
    text = (
        "Первая строка достаточно длинная, чтобы её пришлось переносить по словам.\n"
        "Второй абзац тоже длинный и проверяет, что перенос идёт по границам слов, "
        "а не по произвольным символам."
    )
    pages = paginate(text, 40, 3)
    if not pages:
        print("FAIL: пагинация вернула пустой список", file=sys.stderr)
        return 1

    seen_words = 0
    for page in pages:
        for line in page.split("\n"):
            if not line:
                continue
            if line.startswith(" ") or line.endswith(" ") and line != line.strip():
                print(f"FAIL: строка с лишними пробелами: {line!r}", file=sys.stderr)
                return 1
            seen_words += len(line.split())

    original_words = len(text.split())
    if seen_words != original_words:
        print(f"FAIL: потеряны слова: {seen_words} из {original_words}", file=sys.stderr)
        return 1

    short = paginate("Одно короткое предложение.", 80, 5)
    if short != ["Одно короткое предложение."]:
        print(f"FAIL: короткий текст разбит неверно: {short}", file=sys.stderr)
        return 1

    print(f"test_android_logic.py OK (document_id={first}, страниц={len(pages)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
