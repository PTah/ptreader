#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Показать релизы Gitea и проверить, не потерялась ли кириллица в теле."""
from __future__ import annotations

import base64
import json
import sys
import urllib.request
from pathlib import Path

CONF = Path.home() / "CursorRules" / "local" / "jdoe-gitea.conf"


def conf_val(text: str, key: str) -> str:
    for line in text.splitlines():
        line = line.strip()
        if line.startswith(key) and "=" in line:
            return line.split("=", 1)[1].strip().strip('"').strip("'")
    return ""


def main() -> int:
    text = CONF.read_text(encoding="utf-8", errors="replace")
    api = conf_val(text, "GiteaApiUrl").rstrip("/")
    user = conf_val(text, "GiteaApiUser")
    password = conf_val(text, "GiteaApiPassword")
    auth = base64.b64encode(f"{user}:{password}".encode()).decode()

    req = urllib.request.Request(
        f"{api}/api/v1/repos/jdoe/ptreader/releases?limit=20",
        headers={"Authorization": f"Basic {auth}"},
    )
    with urllib.request.urlopen(req, timeout=15) as resp:
        releases = json.loads(resp.read().decode("utf-8"))

    for r in releases:
        body = r.get("body") or ""
        bad = body.count("?")
        cyr = sum(1 for ch in body if "\u0400" <= ch <= "\u04FF")
        print(f"{r['tag_name']:<8} id={r['id']:<4} name={r['name']!r}")
        print(f"         '?'={bad}  кириллицы={cyr}  assets={len(r.get('assets') or [])}")
        if bad and cyr == 0:
            print("         ПОВРЕЖДЕНО: тело без кириллицы, только '?'")
    return 0


if __name__ == "__main__":
    sys.exit(main())
