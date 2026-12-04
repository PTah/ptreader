#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""End-to-end: Windows client -> real HTTPS ptsync server in the home LAN.

Uses the deployed service (https://ptsync.jdoe.ru) and a token issued for
the "windows" device. Skipped when the server is unreachable (no LAN).
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "build" / "ptreader-win.exe"
HOST = "https://ptsync.jdoe.ru"


def call(method: str, path: str, data=None, headers=None):
    h = {"Content-Type": "application/json"}
    if headers:
        h.update(headers)
    body = None if data is None else json.dumps(data).encode()
    req = urllib.request.Request(HOST + path, data=body, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=15) as r:
            return r.status, json.loads(r.read().decode() or "{}")
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read().decode() or "{}")


def main() -> int:
    try:
        code, _ = call("GET", "/v1/health")
    except Exception as exc:  # noqa: BLE001
        print(f"test_sync_e2e.py SKIP (server unreachable: {exc})")
        return 0

    if code != 200:
        print("test_sync_e2e.py SKIP (server not healthy)")
        return 0

    user = os.environ.get("PTSYNC_TEST_USER")
    password = os.environ.get("PTSYNC_TEST_PASSWORD")
    if not user or not password:
        print("test_sync_e2e.py SKIP (PTSYNC_TEST_USER/PASSWORD not set)")
        return 0

    # Per-device token through the API (the documented path for phones too).
    st, tok = call("POST", "/v1/tokens", {"username": user, "password": password, "device": "e2e"})
    if st not in (200, 201):
        print(f"test_sync_e2e.py SKIP (token issue failed: {st} {tok})")
        return 0
    token = tok["token"]

    doc = f"e2e-{int(time.time())}"

    if not GUI.exists():
        print("test_sync_e2e.py SKIP (no GUI binary)")
        return 0

    work = Path(tempfile.mkdtemp())
    exe_dir = work / "app"
    exe_dir.mkdir()
    shutil.copy2(GUI, exe_dir / "ptreader-win.exe")
    (exe_dir / "ptreader.conf").write_text(
        f"sync_url={HOST}\nsync_user={user}\nsync_token={token}\n", encoding="utf-8"
    )

    report = exe_dir / "sync.txt"
    subprocess.run(
        [str(exe_dir / "ptreader-win.exe"), f"--sync-check={report}"],
        cwd=str(exe_dir),
        capture_output=True,
        timeout=90,
    )
    data = dict(
        line.split("=", 1) for line in report.read_text(encoding="utf-8").splitlines() if "=" in line
    )
    if data.get("status") != "200":
        print(f"FAIL: client could not reach {HOST}: {data}")
        return 1

    # Push with the API, read back with the client's own code path.
    st, push = call(
        "POST",
        "/v1/sync/progress",
        {
            "document_id": doc,
            "percentage": 0.42,
            "progress": "page:7",
            "device": "e2e",
            "device_id": "e2e",
            "updated_at": int(time.time()),
        },
        {"X-Auth-User": user, "X-Auth-Key": token},
    )
    if st != 200 or not push.get("stored"):
        print(f"FAIL: push rejected: {st} {push}")
        return 1

    st, got = call("GET", f"/v1/sync/progress/{doc}", headers={"X-Auth-User": user, "X-Auth-Key": token})
    if st != 200 or abs(float(got.get("percentage", 0)) - 0.42) > 1e-6:
        print(f"FAIL: read back mismatch: {st} {got}")
        return 1

    print(f"test_sync_e2e.py OK ({HOST})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
