#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""The sync transport must use TLS and must refuse cleartext by default.

Checks against the real GUI binary (headless --sync-check mode):
  1. https:// with a self-signed certificate reaches the server and returns 0.
  2. http:// is refused while sync_allow_plain_http=0 (the default).
  3. http:// works once sync_allow_plain_http=1 is set explicitly.
"""
from __future__ import annotations

import http.server
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "build" / "ptreader-win.exe"


def fail(msg: str) -> None:
    print(f"FAIL: {msg}", file=sys.stderr)
    raise SystemExit(1)


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):  # noqa: N802
        body = json.dumps({"ok": True, "service": "ptsync"}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def make_cert(work: Path) -> tuple[Path, Path] | None:
    """Self-signed cert for 127.0.0.1; generated in-process, no openssl needed."""
    try:
        import datetime

        from cryptography import x509
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        from cryptography.x509.oid import NameOID
    except ImportError:
        return None

    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "127.0.0.1")])
    cert = (
        x509.CertificateBuilder()
        .subject_name(name)
        .issuer_name(name)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(datetime.datetime.now(datetime.UTC) - datetime.timedelta(minutes=5))
        .not_valid_after(datetime.datetime.now(datetime.UTC) + datetime.timedelta(days=1))
        .add_extension(
            x509.SubjectAlternativeName([x509.IPAddress(__import__("ipaddress").ip_address("127.0.0.1"))]),
            critical=False,
        )
        .sign(key, hashes.SHA256())
    )
    cert_path = work / "cert.pem"
    key_path = work / "key.pem"
    cert_path.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    key_path.write_bytes(
        key.private_bytes(
            serialization.Encoding.PEM,
            serialization.PrivateFormat.TraditionalOpenSSL,
            serialization.NoEncryption(),
        )
    )
    return cert_path, key_path


def start_server(tls: bool, cert: Path | None, key: Path | None):
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    if tls:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(str(cert), str(key))
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    port = srv.socket.getsockname()[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    time.sleep(0.3)
    return srv, port


def sync_check(exe_dir: Path, conf: str, tag: str, allow_insecure: bool = False) -> dict[str, str]:
    (exe_dir / "ptreader.conf").write_text(conf, encoding="utf-8")
    report = exe_dir / f"sync-{tag}.txt"
    if report.exists():
        report.unlink()
    env = dict(os.environ)
    env.pop("PTREADER_TLS_INSECURE", None)
    if allow_insecure:
        env["PTREADER_TLS_INSECURE"] = "1"
    proc = subprocess.run(
        [str(exe_dir / "ptreader-win.exe"), f"--sync-check={report}"],
        cwd=str(exe_dir),
        env=env,
        capture_output=True,
        text=True,
        timeout=90,
    )
    if not report.exists():
        fail(f"no sync report for {tag} (rc={proc.returncode})")
    data = {}
    for line in report.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            data[k.strip()] = v.strip()
    data["_rc"] = str(proc.returncode)
    return data


def main() -> int:
    if not GUI.exists():
        print("test_tls_sync.py SKIP (no GUI binary)")
        return 0

    work = Path(tempfile.mkdtemp())
    pair = make_cert(work)
    if not pair:
        print("test_tls_sync.py SKIP (openssl unavailable)")
        return 0
    cert, key = pair

    exe_dir = work / "app"
    exe_dir.mkdir()
    shutil.copy2(GUI, exe_dir / "ptreader-win.exe")

    tls_srv, tls_port = start_server(True, cert, key)
    plain_srv, plain_port = start_server(False, None, None)
    try:
        creds = "sync_user=u\nsync_token=t\n"

        # 1. A self-signed certificate must be rejected: that proves the
        #    client really verifies the chain instead of skipping TLS checks.
        r = sync_check(exe_dir, f"sync_url=https://127.0.0.1:{tls_port}\n{creds}", "tls-selfsigned")
        if r.get("status") == "200":
            fail(f"self-signed certificate was accepted - verification is off: {r}")
        if r.get("tls") != "1":
            fail(f"https URL was not routed through TLS: {r}")

        # 2. With verification relaxed (test-only switch) the same server must
        #    answer, proving the TLS handshake itself works end to end.
        r = sync_check(
            exe_dir,
            f"sync_url=https://127.0.0.1:{tls_port}\n{creds}",
            "tls-insecure",
            allow_insecure=True,
        )
        if r.get("status") != "200":
            fail(f"TLS handshake did not complete: {r}")

        # 2. Plain HTTP must be refused by default.
        r = sync_check(exe_dir, f"sync_url=http://127.0.0.1:{plain_port}\n{creds}", "plain")
        if r.get("status") == "200":
            fail(f"plain http was accepted while sync_allow_plain_http=0: {r}")
        if r.get("tls") == "1":
            fail(f"plain http URL was parsed as TLS: {r}")

        # 3. ...but allowed when explicitly opted in (LAN fallback).
        r = sync_check(
            exe_dir,
            f"sync_allow_plain_http=1\nsync_url=http://127.0.0.1:{plain_port}\n{creds}",
            "plain-ok",
        )
        if r.get("status") != "200":
            fail(f"plain http rejected even when allowed: {r}")

        print("test_tls_sync.py OK")
        return 0
    finally:
        tls_srv.shutdown()
        plain_srv.shutdown()


if __name__ == "__main__":
    raise SystemExit(main())
