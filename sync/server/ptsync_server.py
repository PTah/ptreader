#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ptsync — сервер прогресса чтения ptreader (только стандартная библиотека).

Учётные записи и токены:
  * пароль пользователя хранится как PBKDF2-HMAC-SHA256 (соль на пользователя);
  * каждое устройство получает собственный токен (`/v1/auth/login` либо
    `POST /v1/tokens`), токен хранится хешем и может быть отозван отдельно;
  * токен передаётся в заголовке `X-Auth-Key`, логин — в `X-Auth-User`.

Переменные окружения:
  PTSYNC_HOST             адрес прослушивания (по умолчанию 0.0.0.0)
  PTSYNC_PORT             порт (по умолчанию 8787)
  PTSYNC_DB               путь к SQLite
  PTSYNC_ALLOW_REGISTER   0 — запретить саморегистрацию
  PTSYNC_BOOTSTRAP_TOKEN  если задан, `/v1/tokens` принимает его для создания
                          первого токена до появления пароля
"""
from __future__ import annotations

import hashlib
import hmac
import json
import os
import secrets
import sqlite3
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import unquote

DB_PATH = Path(os.environ.get("PTSYNC_DB") or Path(__file__).with_name("ptsync.sqlite3"))
HOST = os.environ.get("PTSYNC_HOST", "0.0.0.0")
PORT = int(os.environ.get("PTSYNC_PORT", "8787"))
ALLOW_REGISTER = os.environ.get("PTSYNC_ALLOW_REGISTER", "1") != "0"
BOOTSTRAP_TOKEN = os.environ.get("PTSYNC_BOOTSTRAP_TOKEN", "")

PBKDF2_ROUNDS = 200_000


def db() -> sqlite3.Connection:
    conn = sqlite3.connect(DB_PATH)
    conn.row_factory = sqlite3.Row
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS users (
            username TEXT PRIMARY KEY,
            password_hash TEXT NOT NULL
        )
        """
    )
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS tokens (
            token_hash TEXT PRIMARY KEY,
            username TEXT NOT NULL,
            device TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            last_used_at INTEGER
        )
        """
    )
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS progress (
            username TEXT NOT NULL,
            document_id TEXT NOT NULL,
            percentage REAL NOT NULL,
            progress TEXT NOT NULL,
            device TEXT NOT NULL,
            device_id TEXT NOT NULL,
            updated_at INTEGER NOT NULL,
            PRIMARY KEY (username, document_id)
        )
        """
    )
    conn.commit()
    return conn


def hash_password(password: str, salt: bytes | None = None) -> str:
    """PBKDF2-HMAC-SHA256, format: pbkdf2_sha256$rounds$salt_hex$hash_hex."""
    salt = salt or secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, PBKDF2_ROUNDS)
    return f"pbkdf2_sha256${PBKDF2_ROUNDS}${salt.hex()}${digest.hex()}"


def verify_password(password: str, stored: str) -> bool:
    try:
        algo, rounds, salt_hex, hash_hex = stored.split("$")
        if algo != "pbkdf2_sha256":
            return False
        digest = hashlib.pbkdf2_hmac(
            "sha256", password.encode("utf-8"), bytes.fromhex(salt_hex), int(rounds)
        )
        return hmac.compare_digest(digest.hex(), hash_hex)
    except (ValueError, AttributeError):
        # Совместимость со старыми записями: голый sha256.
        return hmac.compare_digest(hashlib.sha256(password.encode()).hexdigest(), stored)


def hash_token(token: str) -> str:
    return hashlib.sha256(token.encode("utf-8")).hexdigest()


def issue_token(conn: sqlite3.Connection, username: str, device: str) -> str:
    token = secrets.token_urlsafe(32)
    conn.execute(
        "INSERT INTO tokens(token_hash, username, device, created_at) VALUES(?,?,?,?)",
        (hash_token(token), username, device or "unknown", int(time.time())),
    )
    conn.commit()
    return token


class Handler(BaseHTTPRequestHandler):
    server_version = "ptsync/0.2"

    def _json(self, code: int, payload: dict[str, Any]) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _read_json(self) -> dict[str, Any]:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length else b"{}"
        try:
            return json.loads(raw.decode("utf-8") or "{}")
        except json.JSONDecodeError:
            return {}

    def _auth_user(self) -> str | None:
        user = self.headers.get("X-Auth-User")
        key = self.headers.get("X-Auth-Key")
        if not user or not key:
            return None
        with db() as conn:
            row = conn.execute(
                "SELECT password_hash FROM users WHERE username=?", (user,)
            ).fetchone()
            if row and verify_password(key, row["password_hash"]):
                return user  # прямой пароль (совместимость)
            tok = conn.execute(
                "SELECT username FROM tokens WHERE token_hash=?", (hash_token(key),)
            ).fetchone()
            if tok and tok["username"] == user:
                conn.execute(
                    "UPDATE tokens SET last_used_at=? WHERE token_hash=?",
                    (int(time.time()), hash_token(key)),
                )
                conn.commit()
                return user
        return None

    def do_GET(self) -> None:  # noqa: N802
        if self.path == "/v1/health":
            self._json(200, {"ok": True, "service": "ptsync"})
            return
        if self.path.startswith("/v1/sync/progress/"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = unquote(self.path[len("/v1/sync/progress/") :])
            with db() as conn:
                row = conn.execute(
                    "SELECT * FROM progress WHERE username=? AND document_id=?",
                    (user, doc),
                ).fetchone()
            if not row:
                self._json(404, {"error": "not_found"})
                return
            self._json(
                200,
                {
                    "document_id": row["document_id"],
                    "percentage": row["percentage"],
                    "progress": row["progress"],
                    "device": row["device"],
                    "device_id": row["device_id"],
                    "updated_at": row["updated_at"],
                },
            )
            return
        if self.path == "/v1/tokens":
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            with db() as conn:
                rows = conn.execute(
                    "SELECT device, created_at, last_used_at FROM tokens WHERE username=?",
                    (user,),
                ).fetchall()
            self._json(
                200,
                {
                    "tokens": [
                        {
                            "device": r["device"],
                            "created_at": r["created_at"],
                            "last_used_at": r["last_used_at"],
                        }
                        for r in rows
                    ]
                },
            )
            return
        self._json(404, {"error": "not_found"})

    def _store_progress(self) -> None:
        user = self._auth_user()
        if not user:
            self._json(401, {"error": "unauthorized"})
            return
        data = self._read_json()
        doc = data.get("document_id")
        if not doc:
            self._json(400, {"error": "document_id_required"})
            return
        percentage = float(data.get("percentage") or 0.0)
        progress = str(data.get("progress") or "")
        device = str(data.get("device") or "unknown")
        device_id = str(data.get("device_id") or "unknown")
        updated_at = int(data.get("updated_at") or time.time())
        with db() as conn:
            existing = conn.execute(
                "SELECT updated_at FROM progress WHERE username=? AND document_id=?",
                (user, doc),
            ).fetchone()
            if existing and existing["updated_at"] > updated_at:
                self._json(200, {"stored": False, "reason": "older"})
                return
            conn.execute(
                """
                INSERT INTO progress(username, document_id, percentage, progress,
                                     device, device_id, updated_at)
                VALUES(?,?,?,?,?,?,?)
                ON CONFLICT(username, document_id) DO UPDATE SET
                    percentage=excluded.percentage,
                    progress=excluded.progress,
                    device=excluded.device,
                    device_id=excluded.device_id,
                    updated_at=excluded.updated_at
                """,
                (user, doc, percentage, progress, device, device_id, updated_at),
            )
            conn.commit()
        self._json(200, {"stored": True})

    def do_POST(self) -> None:  # noqa: N802
        if self.path == "/v1/sync/progress":
            self._store_progress()
            return
        if self.path == "/v1/users/register":
            if not ALLOW_REGISTER:
                self._json(403, {"error": "registration_disabled"})
                return
            data = self._read_json()
            username = (data.get("username") or "").strip()
            password = data.get("password") or ""
            if not username or not password:
                self._json(400, {"error": "username_password_required"})
                return
            try:
                with db() as conn:
                    conn.execute(
                        "INSERT INTO users(username, password_hash) VALUES(?, ?)",
                        (username, hash_password(password)),
                    )
                    conn.commit()
            except sqlite3.IntegrityError:
                self._json(409, {"error": "exists"})
                return
            self._json(201, {"username": username})
            return
        if self.path == "/v1/auth/login":
            data = self._read_json()
            username = (data.get("username") or "").strip()
            password = data.get("password") or ""
            device = str(data.get("device") or "unknown")
            with db() as conn:
                row = conn.execute(
                    "SELECT password_hash FROM users WHERE username=?", (username,)
                ).fetchone()
                if not row or not verify_password(password, row["password_hash"]):
                    self._json(401, {"error": "bad_credentials"})
                    return
                token = issue_token(conn, username, device)
            self._json(200, {"username": username, "token": token, "device": device})
            return
        if self.path == "/v1/tokens":
            # Создание отдельного токена на устройство:
            #  - с логином/паролем (обычный путь),
            #  - либо с bootstrap-токеном сервера (первый запуск, когда пароля ещё нет).
            data = self._read_json()
            username = (data.get("username") or "").strip()
            password = data.get("password") or ""
            device = str(data.get("device") or "unknown")
            bootstrap = self.headers.get("X-Bootstrap-Token") or data.get("bootstrap") or ""
            with db() as conn:
                row = conn.execute(
                    "SELECT password_hash FROM users WHERE username=?", (username,)
                ).fetchone()
                ok = bool(row) and bool(password) and verify_password(password, row["password_hash"])
                if not ok and BOOTSTRAP_TOKEN and hmac.compare_digest(bootstrap, BOOTSTRAP_TOKEN):
                    if not row:
                        conn.execute(
                            "INSERT INTO users(username, password_hash) VALUES(?,?)",
                            (username, hash_password(password or secrets.token_urlsafe(24))),
                        )
                        conn.commit()
                        row = conn.execute(
                            "SELECT password_hash FROM users WHERE username=?", (username,)
                        ).fetchone()
                    ok = True
                if not ok:
                    self._json(401, {"error": "unauthorized"})
                    return
                token = issue_token(conn, username, device)
            self._json(201, {"username": username, "token": token, "device": device})
            return
        self._json(404, {"error": "not_found"})

    def do_PUT(self) -> None:  # noqa: N802
        if self.path != "/v1/sync/progress":
            self._json(404, {"error": "not_found"})
            return
        self._store_progress()

    def do_DELETE(self) -> None:  # noqa: N802
        # Отзыв токена устройства: DELETE /v1/tokens?device=PB740
        if self.path.split("?")[0] != "/v1/tokens":
            self._json(404, {"error": "not_found"})
            return
        user = self._auth_user()
        if not user:
            self._json(401, {"error": "unauthorized"})
            return
        query = self.path.split("?", 1)[1] if "?" in self.path else ""
        device = ""
        for part in query.split("&"):
            if part.startswith("device="):
                device = unquote(part[len("device=") :])
        with db() as conn:
            if device:
                cur = conn.execute(
                    "DELETE FROM tokens WHERE username=? AND device=?", (user, device)
                )
            else:
                cur = conn.execute("DELETE FROM tokens WHERE username=?", (user,))
            conn.commit()
            removed = cur.rowcount
        self._json(200, {"revoked": removed, "device": device})

    def log_message(self, fmt: str, *args: Any) -> None:
        print("[%s] %s" % (self.log_date_time_string(), fmt % args))


def main() -> None:
    db().close()
    httpd = ThreadingHTTPServer((HOST, PORT), Handler)
    print(f"ptsync listening on http://{HOST}:{PORT}")
    httpd.serve_forever()


if __name__ == "__main__":
    main()
