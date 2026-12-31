#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Генерирует FB2 с настоящими JPEG-обложками для проверки UI."""
from __future__ import annotations

import base64
import io
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
FIX = ROOT / "tests" / "fixtures"


def make_cover(name: str, title: str, author: str, rgb: tuple[int, int, int]) -> None:
    img = Image.new("RGB", (400, 600), rgb)
    d = ImageDraw.Draw(img)
    d.rectangle([20, 20, 380, 580], outline=(255, 255, 255), width=4)
    d.text((40, 60), title, fill=(255, 255, 255))
    d.text((40, 560), author, fill=(235, 235, 235))
    buf = io.BytesIO()
    img.save(buf, format="JPEG", quality=85)
    b64 = base64.b64encode(buf.getvalue()).decode("ascii")

    body = (
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<FictionBook xmlns=\"http://www.gribuser.ru/xml/fictionbook/2.0\""
        " xmlns:l=\"http://www.w3.org/1999/xlink\">\n"
        "  <description>\n"
        "    <title-info>\n"
        f"      <author><first-name>{author}</first-name><last-name>Тестов</last-name></author>\n"
        f"      <book-title>{title}</book-title>\n"
        "      <coverpage><image l:href=\"#cover.jpg\"/></coverpage>\n"
        "    </title-info>\n"
        "    <document-info><author><first-name>Составитель</first-name>"
        "<last-name>Файлов</last-name></author></document-info>\n"
        "  </description>\n"
        "  <body>\n"
    )
    for i in range(1, 60):
        body += (
            f"    <section><title><p>Глава {i}</p></title>\n"
            f"      <p>Это тестовый абзац номер {i}. Он нужен, чтобы проверить, как "
            "вёрстка переносит длинные строки по ширине окна и где заканчивается "
            "страница. Слова здесь идут подряд, без ручных переносов, ровно так, "
            "как в настоящей книге.</p>\n"
            "    </section>\n"
        )
    body += "  </body>\n"
    body += (
        f"  <binary id=\"cover.jpg\" content-type=\"image/jpeg\">{b64}</binary>\n"
        "</FictionBook>\n"
    )
    (FIX / name).write_text(body, encoding="utf-8")
    print(f"{name}: {len(body)} байт")


def main() -> int:
    make_cover("cover.fb2", "Грани сумерек", "Андрей Васильев", (196, 96, 58))
    make_cover("cover2.fb2", "Два огня", "Андрей Васильев", (58, 120, 180))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
