#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Start ptsync, register, push/pull progress, stop."""
from __future__ import annotations

import json
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "sync" / "server" / "ptsync_server.py"
DB = ROOT / "sync" / "server" / "ptsync.sqlite3"
BASE = "http://127.0.0.1:8787"


def call(method: str, path: str, data=None, headers=None):
    h = {"Content-Type": "application/json"}
    if headers:
        h.update(headers)
    body = None if data is None else json.dumps(data).encode("utf-8")
    req = urllib.request.Request(BASE + path, data=body, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.status, json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        return exc.code, json.loads(exc.read().decode("utf-8") or "{}")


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
    if DB.exists():
        DB.unlink()
    proc = subprocess.Popen(
        [sys.executable, str(SERVER)],
        cwd=str(SERVER.parent),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        wait_health()
        call("POST", "/v1/users/register", {"username": "hosttest", "password": "pw"})
        _, login = call("POST", "/v1/auth/login", {"username": "hosttest", "password": "pw"})
        token = login["token"]
        auth = {"X-Auth-User": "hosttest", "X-Auth-Key": token}

        # Устройство получает собственный токен; он должен работать отдельно
        # и отзываться без затрагивания остальных.
        _, dev = call(
            "POST",
            "/v1/tokens",
            {"username": "hosttest", "password": "pw", "device": "PB740"},
        )
        dev_auth = {"X-Auth-User": "hosttest", "X-Auth-Key": dev["token"]}
        _, got_dev = call("GET", "/v1/sync/progress/none", headers=dev_auth)
        assert got_dev.get("error") == "not_found", got_dev
        # Ядро ptreader шлёт POST — проверяем именно его.
        call(
            "POST",
            "/v1/sync/progress",
            {
                "document_id": "book-md5-1",
                "percentage": 0.33,
                "progress": "fb2:/section[2]",
                "device": "host-test",
                "device_id": "host-1",
                "updated_at": 1733200100,
            },
            headers=auth,
        )
        # older write must not overwrite
        call(
            "PUT",
            "/v1/sync/progress",
            {
                "document_id": "book-md5-1",
                "percentage": 0.10,
                "progress": "old",
                "device": "old",
                "device_id": "old",
                "updated_at": 1733200000,
            },
            headers=auth,
        )
        _, got = call("GET", "/v1/sync/progress/book-md5-1", headers=auth)
        assert got["percentage"] == 0.33, got
        assert got["progress"] == "fb2:/section[2]", got
        # newer wins
        call(
            "PUT",
            "/v1/sync/progress",
            {
                "document_id": "book-md5-1",
                "percentage": 0.55,
                "progress": "fb2:/section[5]",
                "device": "PB740",
                "device_id": "pb1",
                "updated_at": 1733200200,
            },
            headers=auth,
        )
        _, got2 = call("GET", "/v1/sync/progress/book-md5-1", headers=auth)
        assert got2["percentage"] == 0.55, got2
        assert got2["device"] == "PB740", got2
        print("test_ptsync_integration.py OK")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
        if DB.exists():
            DB.unlink()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except urllib.error.URLError as exc:
        print("ptsync integration failed:", exc, file=sys.stderr)
        raise SystemExit(1)
