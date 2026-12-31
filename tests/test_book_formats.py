#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Windows/C ядро открывает FB2, .fb2.zip и EPUB так же, как Android."""
from __future__ import annotations

import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "build" / "ptreader-host.exe"
SAMPLE = ROOT / "tests" / "fixtures" / "sample.fb2"


def build_epub(path: Path) -> None:
    container = """<?xml version="1.0"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles>
    <rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>
  </rootfiles>
</container>
"""
    opf = """<?xml version="1.0"?>
<package xmlns="http://www.idpf.org/2007/opf" unique-identifier="id" version="2.0">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:title>EPUB проверка</dc:title>
    <dc:creator>Атаманов Михаил</dc:creator>
  </metadata>
  <manifest>
    <item id="c1" href="chapter.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine>
    <itemref idref="c1"/>
  </spine>
</package>
"""
    chapter = """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body>
<p>Первая глава EPUB для Windows.</p>
</body></html>
"""
    with zipfile.ZipFile(path, "w") as zf:
        zf.writestr("mimetype", "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        zf.writestr("META-INF/container.xml", container)
        zf.writestr("OEBPS/content.opf", opf)
        zf.writestr("OEBPS/chapter.xhtml", chapter)


def main() -> int:
    if not HOST.exists():
        print("skip: нет", HOST)
        return 0
    sample = SAMPLE.read_bytes()
    with tempfile.TemporaryDirectory() as tmp:
        books = Path(tmp)
        (books / "plain.fb2").write_bytes(sample)
        with zipfile.ZipFile(books / "книга.fb2.zip", "w", compression=zipfile.ZIP_DEFLATED) as zf:
            zf.writestr("книга.fb2", sample)
        (books / "story.fbz").write_bytes((books / "книга.fb2.zip").read_bytes())
        build_epub(books / "story.epub")
        report = books / "scan.txt"
        exe = ROOT / "build" / "ptreader-win.exe"
        if not exe.exists():
            print("skip: нет", exe)
            return 0
        env_books = str(books)
        subprocess.run(
            [str(exe), f"--scan-report={report}"],
            check=False,
            cwd=str(ROOT),
            env={**dict(**{k: v for k, v in __import__("os").environ.items()}), "PTREADER_BOOKS": env_books},
            timeout=120,
        )
        text = report.read_text(encoding="utf-8", errors="replace") if report.exists() else ""
        if "count=" not in text:
            print(text)
            raise SystemExit("скан не записал отчёт")
        count_line = [ln for ln in text.splitlines() if ln.startswith("count=")]
        count = int(count_line[0].split("=", 1)[1]) if count_line else 0
        if count < 4:
            print(text)
            raise SystemExit("ожидались fb2, fb2.zip, fbz и epub")
        if "EPUB проверка" not in text:
            print(text)
            raise SystemExit("EPUB не разобрался")
        if "Тестовая книга" not in text:
            print(text)
            raise SystemExit("FB2.zip не разобрался")
    print("test_book_formats.py OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
