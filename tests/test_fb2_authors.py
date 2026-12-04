#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Автор не должен дублироваться из-за <document-info>.

В реальных FB2 <author> встречается дважды: в <title-info> (кто написал) и в
<document-info> (кто подготовил файл). Раньше парсер читал оба, и в списке
появлялось «Иванов; Иванов».
"""
from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "build" / "ptreader-win.exe"

FB2_TEMPLATE = """<?xml version="1.0" encoding="utf-8"?>
<FictionBook xmlns="http://www.gribuser.ru/xml/fictionbook/2.0">
  <description>
    <title-info>
      <author><first-name>{given}</first-name><last-name>{family}</last-name></author>
      {extra_authors}
      <book-title>{title}</book-title>
    </title-info>
    <document-info>
      <author><first-name>{given}</first-name><last-name>{family}</last-name></author>
    </document-info>
  </description>
  <body><section><p>Текст.</p></section></body>
</FictionBook>
"""


def fail(msg: str) -> None:
    print(f"FAIL: {msg}", file=sys.stderr)
    raise SystemExit(1)


def scan(books: Path, exe_dir: Path) -> dict[str, str]:
    (exe_dir / "ptreader.conf").write_text(f"books_root={books}\n", encoding="utf-8")
    report = exe_dir / "report.txt"
    if report.exists():
        report.unlink()
    subprocess.run(
        [str(exe_dir / "ptreader-win.exe"), f"--scan-report={report}"],
        cwd=str(exe_dir),
        capture_output=True,
        timeout=90,
    )
    if not report.exists():
        fail("нет отчёта сканирования")
    out: dict[str, str] = {}
    for line in report.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def main() -> int:
    if not GUI.exists():
        print("test_fb2_authors.py SKIP (no GUI binary)")
        return 0

    work = Path(tempfile.mkdtemp())
    exe_dir = work / "app"
    exe_dir.mkdir()
    shutil.copy2(GUI, exe_dir / "ptreader-win.exe")

    books = work / "books"
    books.mkdir()

    # 1. Один автор; тот же человек продублирован в document-info.
    (books / "one.fb2").write_text(
        FB2_TEMPLATE.format(
            given="Андрей", family="Васильев", title="Грани сумерек", extra_authors=""
        ),
        encoding="utf-8",
    )

    # 2. Два разных соавтора в title-info + третий автор в document-info.
    (books / "two.fb2").write_text(
        FB2_TEMPLATE.format(
            given="Андрей",
            family="Васильев",
            title="Соавторы",
            extra_authors="<author><first-name>Пётр</first-name><last-name>Жгулёв</last-name></author>",
        ),
        encoding="utf-8",
    )

    data = scan(books, exe_dir)
    if data.get("count") != "2":
        fail(f"ожидалось 2 книги, получено {data.get('count')}")

    entries = {k: v for k, v in data.items() if k.startswith("book")}
    by_title = {}
    for value in entries.values():
        parts = value.split("|")
        title = parts[0]
        authors_n = int(parts[1].split("=")[1])
        names = parts[2] if len(parts) > 2 else ""
        by_title[title] = (authors_n, names)

    one = by_title.get("Грани сумерек")
    if not one:
        fail(f"книга не найдена в отчёте: {by_title}")
    if one[0] != 1:
        fail(f"у 'Грани сумерек' {one[0]} авторов, ожидался 1: {one[1]}")
    if ";" in one[1]:
        fail(f"дубль автора в строке: {one[1]}")

    two = by_title.get("Соавторы")
    if not two:
        fail(f"вторая книга не найдена: {by_title}")
    if two[0] != 2:
        fail(f"у 'Соавторы' {two[0]} авторов, ожидалось 2: {two[1]}")

    print("test_fb2_authors.py OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
