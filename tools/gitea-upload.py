#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Загрузка файлов в релиз Gitea (UTF-8 не нужен, но нужен multipart).

Использование:
    python tools/gitea-upload.py --repo jdoe/ptreader --tag v0.5.3 FILE...
"""
from __future__ import annotations

import argparse
import base64
import json
import mimetypes
import sys
import urllib.error
import urllib.parse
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
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--tag", required=True)
    ap.add_argument("--conf", type=Path, default=CONF)
    ap.add_argument("files", nargs="+")
    args = ap.parse_args()

    text = args.conf.read_text(encoding="utf-8", errors="replace")
    api = conf_val(text, "GiteaApiUrl").rstrip("/")
    auth = base64.b64encode(
        f"{conf_val(text, 'GiteaApiUser')}:{conf_val(text, 'GiteaApiPassword')}".encode()
    ).decode()
    headers = {"Authorization": f"Basic {auth}"}

    req = urllib.request.Request(
        f"{api}/api/v1/repos/{args.repo}/releases/tags/{args.tag}", headers=headers
    )
    with urllib.request.urlopen(req, timeout=20) as resp:
        rel = json.loads(resp.read().decode("utf-8"))
    release_id = rel["id"]
    existing = {a["name"] for a in (rel.get("assets") or [])}

    for name in args.files:
        path = Path(name)
        if not path.is_file():
            print(f"нет файла: {path}", file=sys.stderr)
            continue
        if path.name in existing:
            print(f"уже есть: {path.name}")
            continue
        data = path.read_bytes()
        ctype = mimetypes.guess_type(path.name)[0] or "application/octet-stream"
        upload = urllib.request.Request(
            f"{api}/api/v1/repos/{args.repo}/releases/{release_id}/assets"
            f"?name={urllib.parse.quote(path.name)}",
            data=data,
            headers={**headers, "Content-Type": ctype},
            method="POST",
        )
        try:
            with urllib.request.urlopen(upload, timeout=120) as resp:
                asset = json.loads(resp.read().decode("utf-8"))
            print(f"загружено: {asset['name']} ({asset['size']} байт)")
        except urllib.error.HTTPError as exc:
            print(f"{path.name}: {exc.code} {exc.read().decode('utf-8', 'replace')}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
