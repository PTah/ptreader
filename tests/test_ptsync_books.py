#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Библиотека ptsync: загрузка, список, скачивание, document_id, веб-статика."""
from __future__ import annotations

import io
import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import zipfile
from pathlib import Path
from urllib.parse import quote

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "sync" / "server" / "ptsync_server.py"
FIXTURE = ROOT / "tests" / "fixtures" / "sample.fb2"
PORT = 8791
BASE = f"http://127.0.0.1:{PORT}"

sys.path.insert(0, str(ROOT / "tests"))
from test_android_logic import doc_id  # noqa: E402


def call(method: str, path: str, data=None, headers=None, raw=False):
    h = dict(headers or {})
    body = None
    if data is not None and not raw:
        h.setdefault("Content-Type", "application/json")
        body = json.dumps(data).encode("utf-8")
    elif raw:
        body = data
    req = urllib.request.Request(BASE + path, data=body, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            payload = resp.read()
            ctype = resp.headers.get("Content-Type", "")
            if "json" in ctype:
                return resp.status, json.loads(payload.decode("utf-8"))
            return resp.status, payload
    except urllib.error.HTTPError as exc:
        payload = exc.read()
        try:
            return exc.code, json.loads(payload.decode("utf-8") or "{}")
        except json.JSONDecodeError:
            return exc.code, payload


def wait_health(timeout=8.0) -> None:
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        try:
            code, payload = call("GET", "/v1/health")
            if code == 200 and payload.get("ok"):
                return
        except Exception as exc:  # noqa: BLE001
            last = exc
            time.sleep(0.15)
    raise RuntimeError(f"ptsync not healthy: {last}")


def main() -> int:
    tmp = Path(tempfile.mkdtemp(prefix="ptsync-books-"))
    env = os.environ.copy()
    env["PTSYNC_HOST"] = "127.0.0.1"
    env["PTSYNC_PORT"] = str(PORT)
    env["PTSYNC_DB"] = str(tmp / "ptsync.sqlite3")
    env["PTSYNC_BOOKS"] = str(tmp / "books")
    env["PTSYNC_WEB"] = str(ROOT / "apps" / "web")
    proc = subprocess.Popen(
        [sys.executable, str(SERVER)],
        cwd=str(SERVER.parent),
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        wait_health()
        code, html = call("GET", "/")
        assert code == 200 and b"ptreader" in html, (code, html[:80])
        call("POST", "/v1/users/register", {"username": "reader", "password": "pw"})
        _, login = call("POST", "/v1/auth/login", {"username": "reader", "password": "pw", "device": "web"})
        auth = {"X-Auth-User": "reader", "X-Auth-Key": login["token"]}
        data = FIXTURE.read_bytes()
        expected = doc_id(FIXTURE)
        code, stored = call(
            "PUT",
            "/v1/books",
            data,
            headers={**auth, "X-Filename": "sample.fb2", "Content-Type": "application/octet-stream"},
            raw=True,
        )
        assert code == 201, stored
        assert stored["document_id"] == expected, (stored["document_id"], expected)
        code, listing = call("GET", "/v1/books", headers=auth)
        assert code == 200 and listing["books"][0]["document_id"] == expected, listing
        assert listing["books"][0]["title"] == "Тестовая книга", listing
        assert listing["books"][0]["lang"] == "ru", listing
        assert listing["books"][0]["genre"] == "sf", listing
        code, html_books = call("GET", "/books")
        assert code == 200 and b"ptreader" in html_books, (code, html_books[:80])
        code, cover = call("GET", f"/v1/books/{expected}/cover", headers=auth)
        assert code == 404, cover
        code, fav = call(
            "POST",
            f"/v1/books/{expected}/favorite",
            {"favorite": True},
            headers=auth,
        )
        assert code == 200 and fav["favorite"] is True, fav
        code, blob = call("GET", f"/v1/books/{expected}", headers=auth)
        assert code == 200 and blob == data
        cyr_name = quote("Каюта тест.fb2", safe="")
        code, cyr = call(
            "PUT",
            "/v1/books",
            data,
            headers={**auth, "X-Filename": cyr_name, "Content-Type": "application/octet-stream"},
            raw=True,
        )
        assert code == 201, cyr
        code, cyr_blob = call("GET", f"/v1/books/{cyr['document_id']}", headers=auth)
        assert code == 200 and cyr_blob == data, code
        packed = io.BytesIO()
        with zipfile.ZipFile(packed, "w") as archive:
            archive.writestr("sample.fb2", data)
        zip_bytes = packed.getvalue()
        code, zipped = call(
            "PUT",
            "/v1/books",
            zip_bytes,
            headers={**auth, "X-Filename": "sample.fb2.zip", "Content-Type": "application/octet-stream"},
            raw=True,
        )
        assert code == 201, zipped
        assert zipped["title"] == "Тестовая книга", zipped
        assert zipped["author"].startswith("Михаил"), zipped
        assert zipped["format"] == "fb2.zip", zipped
        zip_id = zipped["document_id"]
        code, unpacked = call("GET", f"/v1/books/{zip_id}/fb2", headers=auth)
        assert code == 200 and unpacked == data, (code, unpacked[:40] if isinstance(unpacked, (bytes, bytearray)) else unpacked)
        code, zip_blob = call("GET", f"/v1/books/{zip_id}", headers=auth)
        assert code == 200 and zip_blob == zip_bytes
        call(
            "POST",
            "/v1/sync/progress",
            {
                "document_id": expected,
                "percentage": 0.42,
                "progress": "pct:0.420000",
                "device": "web",
                "device_id": "web",
                "updated_at": 1733200300,
            },
            headers=auth,
        )
        _, listing = call("GET", "/v1/books", headers=auth)
        plain = next(item for item in listing["books"] if item["document_id"] == expected)
        assert abs(plain["percentage"] - 0.42) < 1e-6, listing
        assert plain["opened_at"] == 1733200300, listing
        assert plain["favorite"] is True, listing
        assert plain["finished"] is False, listing
        call(
            "POST",
            "/v1/sync/progress",
            {
                "document_id": expected,
                "percentage": 1,
                "progress": "pct:1.000000",
                "device": "web",
                "device_id": "web",
                "updated_at": 1733200400,
                "finished": True,
            },
            headers=auth,
        )
        _, listing = call("GET", "/v1/books", headers=auth)
        plain = next(item for item in listing["books"] if item["document_id"] == expected)
        assert plain["finished"] is True, listing
        call(
            "POST",
            "/v1/sync/progress",
            {
                "document_id": expected,
                "percentage": 0.2,
                "progress": "pct:0.200000",
                "device": "web",
                "device_id": "web",
                "updated_at": 1733200500,
            },
            headers=auth,
        )
        code, remote = call("GET", f"/v1/sync/progress/{expected}", headers=auth)
        assert code == 200 and remote["finished"] is True, remote
        assert abs(remote["percentage"] - 0.2) < 1e-6, remote
        code, deleted = call("DELETE", f"/v1/books/{expected}", headers=auth)
        assert code == 200 and deleted["deleted"] is True, deleted
        code, deleted = call("DELETE", f"/v1/books/{zip_id}", headers=auth)
        assert code == 200 and deleted["deleted"] is True, deleted
        code, deleted = call("DELETE", f"/v1/books/{cyr['document_id']}", headers=auth)
        assert code == 200 and deleted["deleted"] is True, deleted
        _, listing = call("GET", "/v1/books", headers=auth)
        assert listing["books"] == [], listing
        print("test_ptsync_books.py OK")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:  # noqa: BLE001
        print("test_ptsync_books.py failed:", exc, file=sys.stderr)
        raise SystemExit(1)
