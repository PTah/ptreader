#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Кодировки FB2 и архивы .fb2.zip для Android-клиента.

Повторяет TextCodec.decodeMarkup и Fb2Zip.unwrap: иначе часть русской
библиотеки открывается кракозябрами, а архивы пропадают из списка.
"""
from __future__ import annotations

import io
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def is_book(name: str) -> bool:
    lower = name.lower()
    return (
        lower.endswith(".fb2")
        or lower.endswith(".epub")
        or lower.endswith(".fb2.zip")
        or lower.endswith(".fbz")
    )


def declared_charset(data: bytes) -> str | None:
    head = data[:280].decode("latin-1", errors="replace")
    import re

    xml = re.search(r"""encoding\s*=\s*["']([^"']+)["']""", head, re.I)
    if xml:
        return xml.group(1).strip()
    html = re.search(r"""charset\s*=\s*["']?([\w\-]+)""", head, re.I)
    if html:
        return html.group(1).strip()
    return None


def decode_markup(data: bytes) -> str:
    if data.startswith(b"\xef\xbb\xbf"):
        return data[3:].decode("utf-8")
    declared = declared_charset(data)
    if declared:
        name = declared.lower().replace("_", "-")
        if name in {"windows-1251", "cp1251", "cp-1251"}:
            return data.decode("cp1251")
        if name in {"utf-8", "utf8"}:
            try:
                return data.decode("utf-8")
            except UnicodeDecodeError:
                return data.decode("cp1251")
        return data.decode(declared)
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode("cp1251")


def unwrap_fb2(data: bytes) -> bytes:
    if not data.startswith(b"PK"):
        return data
    with zipfile.ZipFile(io.BytesIO(data)) as zf:
        for name in zf.namelist():
            if name.lower().endswith(".fb2") and ".." not in name:
                return zf.read(name)
    raise ValueError("в архиве нет FB2")


def main() -> int:
    utf = (
        '<?xml version="1.0" encoding="utf-8"?>'
        "<FictionBook><book-title>Война и мир</book-title></FictionBook>"
    ).encode("utf-8")
    cp = (
        '<?xml version="1.0" encoding="windows-1251"?>'
        "<FictionBook><book-title>Преступление и наказание</book-title></FictionBook>"
    ).encode("cp1251")
    lying = (
        '<?xml version="1.0" encoding="utf-8"?>'
        "<FictionBook><book-title>Мастер и Маргарита</book-title></FictionBook>"
    ).encode("cp1251")

    if "Война и мир" not in decode_markup(utf):
        print("FAIL: UTF-8 FB2", file=sys.stderr)
        return 1
    if "Преступление и наказание" not in decode_markup(cp):
        print("FAIL: windows-1251 FB2", file=sys.stderr)
        return 1
    if "Мастер и Маргарита" not in decode_markup(lying):
        print("FAIL: ложный utf-8 при теле в cp1251", file=sys.stderr)
        return 1
    if "Война" in decode_markup(cp):
        print("FAIL: cp1251 прочитан как UTF-8", file=sys.stderr)
        return 1

    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as zf:
        zf.writestr("book.fb2", utf)
    inner = unwrap_fb2(buf.getvalue())
    if inner != utf:
        print("FAIL: unwrap fb2.zip", file=sys.stderr)
        return 1

    for name in ("a.fb2", "b.FB2.ZIP", "c.fbz", "d.epub"):
        if not is_book(name):
            print(f"FAIL: книга не распознана: {name}", file=sys.stderr)
            return 1
    if is_book("notes.pdf") or is_book("pack.zip"):
        print("FAIL: лишнее расширение принято за книгу", file=sys.stderr)
        return 1

    fixture = ROOT / "tests" / "fixtures" / "sample.fb2"
    if fixture.exists() and "FictionBook" not in decode_markup(fixture.read_bytes()):
        print("FAIL: sample.fb2", file=sys.stderr)
        return 1

    print("test_android_encoding.py OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
