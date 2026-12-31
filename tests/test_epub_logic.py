#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Переносимая проверка разбора EPUB без Android.

Логика совпадает с Epub.java: ZIP, META-INF/container.xml, OPF, spine,
HTML глав в простой текст. Тест собирает минимальный EPUB и сверяет
название, авторов, текст и обложку-заглушку.
"""
from __future__ import annotations

import html
import io
import re
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]


def is_book(name: str) -> bool:
    lower = name.lower()
    return lower.endswith(".fb2") or lower.endswith(".epub")


def html_to_plain(raw: str) -> str:
    inner = re.sub(r"<(script|style)[^>]*>.*?</\1>", "", raw, flags=re.I | re.S)
    inner = re.sub(r"<br\s*/?>", "\n", inner, flags=re.I)
    inner = re.sub(
        r"</(p|div|h1|h2|h3|h4|h5|h6|li|tr|section|article|blockquote)>",
        "\n",
        inner,
        flags=re.I,
    )
    inner = re.sub(r"<[^>]+>", "", inner)
    inner = html.unescape(inner).replace("\u00a0", " ")
    lines = []
    pending_blank = False
    out = []
    for line in inner.split("\n"):
        trimmed = re.sub(r"[ \t]{2,}", " ", line.replace("\u00a0", " ").strip())
        if not trimmed:
            pending_blank = bool(out)
            continue
        if pending_blank:
            out.append("")
            pending_blank = False
        out.append(trimmed)
    return "\n".join(out)


def _local(tag: str) -> str:
    return tag.rsplit("}", 1)[-1]


def parse_epub(data: bytes) -> dict:
    with zipfile.ZipFile(io.BytesIO(data)) as zf:
        names = {n.replace("\\", "/"): n for n in zf.namelist()}

        def read(path: str) -> bytes:
            key = path.replace("\\", "/").lstrip("./")
            if key in names:
                return zf.read(names[key])
            for stored, original in names.items():
                if stored.lower() == key.lower():
                    return zf.read(original)
            raise FileNotFoundError(path)

        container = ET.fromstring(read("META-INF/container.xml"))
        rootfile = None
        for node in container.iter():
            if _local(node.tag) == "rootfile":
                rootfile = node.attrib.get("full-path")
                break
        if not rootfile:
            raise ValueError("нет rootfile")
        opf_bytes = read(rootfile)
        opf = ET.fromstring(opf_bytes)
        opf_dir = rootfile.rsplit("/", 1)[0] + "/" if "/" in rootfile else ""

        title = ""
        authors: list[str] = []
        for node in opf.iter():
            name = _local(node.tag)
            text = "".join(node.itertext()).strip()
            if name == "title" and text and not title:
                title = text
            if name == "creator" and text and text not in authors:
                authors.append(text)

        manifest = {}
        cover_href = None
        cover_id = ""
        for node in opf.iter():
            if _local(node.tag) == "meta" and node.attrib.get("name") == "cover":
                cover_id = node.attrib.get("content", "")
        for node in opf.iter():
            if _local(node.tag) != "item":
                continue
            item_id = node.attrib.get("id", "")
            href = node.attrib.get("href", "")
            props = node.attrib.get("properties", "")
            if item_id and href:
                manifest[item_id] = href
            if "cover-image" in props and href:
                cover_href = href
            elif cover_id and item_id == cover_id and href and cover_href is None:
                cover_href = href

        chunks = []
        for node in opf.iter():
            if _local(node.tag) != "itemref":
                continue
            href = manifest.get(node.attrib.get("idref", ""))
            if not href:
                continue
            chapter = read(opf_dir + href.split("#", 1)[0])
            text = html_to_plain(chapter.decode("utf-8"))
            if text:
                chunks.append(text)
        cover = None
        if cover_href:
            cover = read(opf_dir + cover_href)
        return {
            "title": title,
            "authors": authors,
            "text": "\n\n".join(chunks),
            "cover": cover,
        }


def build_sample() -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as zf:
        zf.writestr("mimetype", "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        zf.writestr(
            "META-INF/container.xml",
            """<?xml version="1.0"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles>
    <rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>
  </rootfiles>
</container>
""",
        )
        zf.writestr(
            "OEBPS/content.opf",
            """<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" unique-identifier="id" version="2.0">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:title>Тестовая книга</dc:title>
    <dc:creator>Иван Петров</dc:creator>
    <meta name="cover" content="cover-img"/>
  </metadata>
  <manifest>
    <item id="cover-img" href="cover.png" media-type="image/png" properties="cover-image"/>
    <item id="ch1" href="ch1.xhtml" media-type="application/xhtml+xml"/>
    <item id="ch2" href="ch2.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine>
    <itemref idref="ch1"/>
    <itemref idref="ch2"/>
  </spine>
</package>
""",
        )
        zf.writestr(
            "OEBPS/ch1.xhtml",
            """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body>
<h1>Глава 1</h1>
<p>Первый абзац &mdash; с тире.</p>
<p>Второй абзац.</p>
</body></html>
""",
        )
        zf.writestr(
            "OEBPS/ch2.xhtml",
            """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body>
<p>Третий абзац из второй главы.</p>
</body></html>
""",
        )
        zf.writestr("OEBPS/cover.png", b"\x89PNG\r\n\x1a\nfake-cover")
        zf.writestr("../escape.txt", "nope")
    return buf.getvalue()


def main() -> int:
    if not is_book("Novel.EPUB") or not is_book("book.fb2") or is_book("notes.txt"):
        print("FAIL: фильтр расширений книг", file=sys.stderr)
        return 1

    parsed = parse_epub(build_sample())
    if parsed["title"] != "Тестовая книга":
        print(f"FAIL: название {parsed['title']!r}", file=sys.stderr)
        return 1
    if parsed["authors"] != ["Иван Петров"]:
        print(f"FAIL: авторы {parsed['authors']!r}", file=sys.stderr)
        return 1
    text = parsed["text"]
    for needle in ("Глава 1", "Первый абзац", "Второй абзац.", "Третий абзац"):
        if needle not in text:
            print(f"FAIL: в тексте нет {needle!r}: {text!r}", file=sys.stderr)
            return 1
    if "<p>" in text or "xmlns" in text:
        print(f"FAIL: в тексте осталась разметка: {text!r}", file=sys.stderr)
        return 1
    if parsed["cover"] is None or not parsed["cover"].startswith(b"\x89PNG"):
        print("FAIL: обложка не прочитана", file=sys.stderr)
        return 1

    print("test_epub_logic.py OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
