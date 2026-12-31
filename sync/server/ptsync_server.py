#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ptsync — сервер прогресса чтения и домашней библиотеки ptreader.

Учётные записи и токены:
  * пароль пользователя хранится как PBKDF2-HMAC-SHA256 (соль на пользователя);
  * каждое устройство получает собственный токен (`/v1/auth/login` либо
    `POST /v1/tokens`), токен хранится хешем и может быть отозван отдельно;
  * токен передаётся в заголовке `X-Auth-Key`, логин — в `X-Auth-User`.

Переменные окружения:
  PTSYNC_HOST             адрес прослушивания (по умолчанию 0.0.0.0)
  PTSYNC_PORT             порт (по умолчанию 8787)
  PTSYNC_DB               путь к SQLite
  PTSYNC_BOOKS            каталог файлов книг
  PTSYNC_WEB              каталог веб-читалки
  PTSYNC_ALLOW_REGISTER   0 — запретить саморегистрацию
  PTSYNC_BOOTSTRAP_TOKEN  если задан, `/v1/tokens` принимает его для создания
                          первого токена до появления пароля
  PTSYNC_MAX_BOOK_BYTES   лимит одного файла (по умолчанию 50 МиБ)
"""
from __future__ import annotations

import hashlib
import hmac
import io
import json
import os
import re
import secrets
import sqlite3
import time
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import quote, unquote, urlparse

HERE = Path(__file__).resolve().parent
DB_PATH = Path(os.environ.get("PTSYNC_DB") or HERE / "ptsync.sqlite3")
BOOKS_DIR = Path(os.environ.get("PTSYNC_BOOKS") or DB_PATH.parent / "books")
HOST = os.environ.get("PTSYNC_HOST", "0.0.0.0")
PORT = int(os.environ.get("PTSYNC_PORT", "8787"))
ALLOW_REGISTER = os.environ.get("PTSYNC_ALLOW_REGISTER", "1") != "0"
BOOTSTRAP_TOKEN = os.environ.get("PTSYNC_BOOTSTRAP_TOKEN", "")
MAX_BOOK_BYTES = int(os.environ.get("PTSYNC_MAX_BOOK_BYTES") or 50 * 1024 * 1024)

PBKDF2_ROUNDS = 200_000
FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211
FNV_MASK = (1 << 64) - 1
FNV_SAMPLE = 4096
SAFE_NAME = re.compile(r"[^A-Za-z0-9._\-]+")
MIME = {
    ".html": "text/html; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml",
    ".png": "image/png",
    ".ico": "image/x-icon",
    ".json": "application/json; charset=utf-8",
    ".webmanifest": "application/manifest+json",
    ".fb2": "application/x-fictionbook+xml",
    ".epub": "application/epub+zip",
    ".pdf": "application/pdf",
    ".txt": "text/plain; charset=utf-8",
}


def web_root() -> Path | None:
    env = os.environ.get("PTSYNC_WEB")
    candidates = [Path(env)] if env else []
    candidates.extend((HERE / "web", HERE.parent.parent / "apps" / "web"))
    for path in candidates:
        if path and (path / "index.html").is_file():
            return path
    return None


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
            finished INTEGER NOT NULL DEFAULT 0,
            PRIMARY KEY (username, document_id)
        )
        """
    )
    progress_cols = {r[1] for r in conn.execute("PRAGMA table_info(progress)").fetchall()}
    if "finished" not in progress_cols:
        conn.execute("ALTER TABLE progress ADD COLUMN finished INTEGER NOT NULL DEFAULT 0")
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS books (
            username TEXT NOT NULL,
            document_id TEXT NOT NULL,
            filename TEXT NOT NULL,
            stored_name TEXT NOT NULL,
            title TEXT NOT NULL,
            author TEXT NOT NULL,
            format TEXT NOT NULL,
            size INTEGER NOT NULL,
            added_at INTEGER NOT NULL,
            lang TEXT NOT NULL DEFAULT '',
            genre TEXT NOT NULL DEFAULT '',
            series TEXT NOT NULL DEFAULT '',
            favorite INTEGER NOT NULL DEFAULT 0,
            opened_at INTEGER NOT NULL DEFAULT 0,
            PRIMARY KEY (username, document_id)
        )
        """
    )
    cols = {r[1] for r in conn.execute("PRAGMA table_info(books)").fetchall()}
    for name, decl in (
        ("lang", "TEXT NOT NULL DEFAULT ''"),
        ("genre", "TEXT NOT NULL DEFAULT ''"),
        ("series", "TEXT NOT NULL DEFAULT ''"),
        ("favorite", "INTEGER NOT NULL DEFAULT 0"),
        ("opened_at", "INTEGER NOT NULL DEFAULT 0"),
    ):
        if name not in cols:
            conn.execute(f"ALTER TABLE books ADD COLUMN {name} {decl}")
    conn.commit()
    BOOKS_DIR.mkdir(parents=True, exist_ok=True)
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


def fnv_update(h: int, data: bytes) -> int:
    for byte in data:
        h ^= byte
        h = (h * FNV_PRIME) & FNV_MASK
    return h


def document_id_for(data: bytes, filename: str) -> str:
    size = len(data)
    h = FNV_OFFSET
    h = fnv_update(h, data[:FNV_SAMPLE])
    if size > FNV_SAMPLE * 2:
        mid = size // 2
        h = fnv_update(h, data[mid : mid + FNV_SAMPLE])
    if size > FNV_SAMPLE:
        h = fnv_update(h, data[size - FNV_SAMPLE :])
    h = fnv_update(h, filename.encode("utf-8"))
    h ^= size
    return f"fnv1a-{h:016x}"


def safe_filename(name: str) -> str:
    base = Path(name.replace("\\", "/")).name.strip() or "book.fb2"
    cleaned = SAFE_NAME.sub("_", base).strip("._") or "book.fb2"
    return cleaned[:180]


def book_format(filename: str) -> str:
    name = filename.lower()
    if name.endswith(".fb2.zip"):
        return "fb2.zip"
    ext = Path(filename).suffix.lower().lstrip(".")
    return ext or "bin"


def decode_fb2(data: bytes) -> str:
    probe = data[:240].decode("ascii", "ignore")
    match = re.search(r'encoding\s*=\s*["\']([^"\']+)["\']', probe, re.I)
    encoding = (match.group(1) if match else "utf-8").strip() or "utf-8"
    aliases = {"utf8": "utf-8", "windows-1251": "cp1251", "cp-1251": "cp1251"}
    encoding = aliases.get(encoding.lower(), encoding)
    try:
        if encoding.lower() in {"utf-8", "utf8"}:
            return data.decode("utf-8-sig")
        return data.decode(encoding)
    except (LookupError, UnicodeDecodeError):
        return data.decode("utf-8-sig", errors="replace")


def fb2_bytes(data: bytes, filename: str) -> bytes | None:
    name = filename.lower()
    if name.endswith(".fb2"):
        return data
    if not name.endswith(".zip") or data[:2] != b"PK":
        return None
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            members = [
                info
                for info in archive.infolist()
                if not info.is_dir() and info.filename.lower().endswith(".fb2")
            ]
            if not members:
                return None
            chosen = members[0]
            if chosen.file_size > MAX_BOOK_BYTES:
                return None
            return archive.read(chosen)
    except (zipfile.BadZipFile, RuntimeError, OSError):
        return None


def xml_text(block: str) -> str:
    text = re.sub(r"<[^>]+>", "", block)
    return (
        text.replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&quot;", '"')
        .replace("&apos;", "'")
        .replace("&amp;", "&")
        .strip()
    )


def fb2_meta(data: bytes, filename: str) -> dict[str, str]:
    title = Path(filename).stem
    author = ""
    lang = ""
    genre = ""
    series = ""
    xml = decode_fb2(data)
    scope = xml
    info = re.search(r"<title-info[^>]*>(.*?)</title-info>", xml, re.I | re.S)
    if info:
        scope = info.group(1)
    found = re.search(r"<book-title[^>]*>(.*?)</book-title>", scope, re.I | re.S)
    if found:
        title = xml_text(found.group(1)) or title
    names: list[str] = []
    for block in re.finditer(r"<author[^>]*>(.*?)</author>", scope, re.I | re.S):
        piece = block.group(1)
        parts = []
        for tag in ("first-name", "middle-name", "last-name", "nickname"):
            m = re.search(rf"<{tag}[^>]*>(.*?)</{tag}>", piece, re.I | re.S)
            if m:
                value = xml_text(m.group(1))
                if value:
                    parts.append(value)
        name = " ".join(parts).strip()
        if name and name not in names:
            names.append(name)
    author = ", ".join(names)
    lang_m = re.search(r"<lang[^>]*>(.*?)</lang>", scope, re.I | re.S)
    if lang_m:
        lang = xml_text(lang_m.group(1))
    genre_m = re.search(r"<genre[^>]*>(.*?)</genre>", scope, re.I | re.S)
    if genre_m:
        genre = xml_text(genre_m.group(1)).replace("_", " ")
    seq = re.search(r"<sequence\b([^>]*)/?>", scope, re.I)
    if seq:
        attrs = seq.group(1)
        nm = re.search(r'name\s*=\s*"([^"]*)"', attrs, re.I)
        num = re.search(r'number\s*=\s*"([^"]*)"', attrs, re.I)
        if nm:
            series = nm.group(1).strip()
            if num and num.group(1).strip():
                series = f"{series} #{num.group(1).strip()}"
    return {"title": title, "author": author, "lang": lang, "genre": genre, "series": series}


def fb2_cover(data: bytes) -> tuple[bytes, str] | None:
    xml = decode_fb2(data)
    cover_id = None
    page = re.search(r"<coverpage[^>]*>(.*?)</coverpage>", xml, re.I | re.S)
    if page:
        href = re.search(r'href\s*=\s*"#([^"]+)"', page.group(1), re.I)
        if href:
            cover_id = href.group(1)
    chosen = None
    ctype = "image/jpeg"
    for block in re.finditer(
        r"<binary\b([^>]*)>(.*?)</binary>", xml, re.I | re.S
    ):
        attrs, body = block.group(1), block.group(2)
        bid = re.search(r'id\s*=\s*"([^"]+)"', attrs, re.I)
        ctm = re.search(r'content-type\s*=\s*"([^"]+)"', attrs, re.I)
        if cover_id and (not bid or bid.group(1) != cover_id):
            continue
        chosen = body
        if ctm:
            ctype = ctm.group(1)
        if cover_id:
            break
        if chosen:
            break
    if not chosen:
        return None
    import base64

    try:
        raw = base64.b64decode(re.sub(r"\s+", "", chosen))
    except Exception:
        return None
    if not raw:
        return None
    return raw, ctype


def user_books_dir(username: str) -> Path:
    folder = BOOKS_DIR / safe_filename(username)
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def book_meta_from_file(data: bytes, filename: str) -> dict[str, str]:
    payload = fb2_bytes(data, filename)
    if payload:
        return fb2_meta(payload, filename)
    return {"title": Path(filename).stem, "author": "", "lang": "", "genre": "", "series": ""}


def reindex_books() -> None:
    with db() as conn:
        rows = conn.execute(
            "SELECT username, document_id, filename, stored_name FROM books"
        ).fetchall()
        for row in rows:
            stored = user_books_dir(row["username"]) / row["stored_name"]
            if not stored.is_file():
                continue
            data = stored.read_bytes()
            meta = book_meta_from_file(data, row["filename"])
            conn.execute(
                """
                UPDATE books
                   SET title=?, author=?, lang=?, genre=?, series=?, format=?
                 WHERE username=? AND document_id=?
                """,
                (
                    meta["title"],
                    meta["author"],
                    meta["lang"],
                    meta["genre"],
                    meta["series"],
                    book_format(row["filename"]),
                    row["username"],
                    row["document_id"],
                ),
            )
        conn.commit()


class Handler(BaseHTTPRequestHandler):
    server_version = "ptsync/0.3"

    def _json(self, code: int, payload: dict[str, Any]) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _bytes(self, code: int, body: bytes, content_type: str, extra: dict[str, str] | None = None) -> None:
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        if extra:
            for key, value in extra.items():
                # HTTP-заголовки кодируются latin-1; кириллица в имени файла иначе рвёт ответ.
                try:
                    value.encode("latin-1")
                except UnicodeEncodeError:
                    value = quote(value, safe="")
                self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)

    def _read_body(self, limit: int) -> bytes | None:
        length = int(self.headers.get("Content-Length", "0") or 0)
        if length < 0 or length > limit:
            return None
        return self.rfile.read(length) if length else b""

    def _read_json(self) -> dict[str, Any]:
        raw = self._read_body(1024 * 1024)
        if raw is None:
            return {}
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
                return user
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

    def _route_path(self) -> str:
        return unquote(urlparse(self.path).path)

    def _serve_static(self, path: str) -> bool:
        root = web_root()
        if root is None:
            return False
        rel = "index.html" if path in ("", "/") else path.lstrip("/")
        if rel.startswith("v1/"):
            return False
        target = (root / rel).resolve()
        try:
            target.relative_to(root.resolve())
        except ValueError:
            self._json(404, {"error": "not_found"})
            return True
        if target.is_dir():
            target = target / "index.html"
        if not target.is_file():
            if path in ("", "/") or "." not in Path(rel).name:
                index = root / "index.html"
                data = index.read_bytes()
                self._bytes(200, data, MIME[".html"], {"Cache-Control": "no-cache"})
                return True
            return False
        data = target.read_bytes()
        mime = MIME.get(target.suffix.lower(), "application/octet-stream")
        cache = "no-cache" if target.suffix.lower() in {".html", ".js", ".css"} else "public, max-age=3600"
        self._bytes(200, data, mime, {"Cache-Control": cache})
        return True

    def do_HEAD(self) -> None:  # noqa: N802
        self.do_GET()

    def do_GET(self) -> None:  # noqa: N802
        path = self._route_path()
        if path == "/v1/health":
            self._json(200, {"ok": True, "service": "ptsync"})
            return
        if path.startswith("/v1/sync/progress/"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = path[len("/v1/sync/progress/") :]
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
                    "finished": bool(row["finished"]) or float(row["percentage"] or 0) >= 0.99,
                },
            )
            return
        if path == "/v1/tokens":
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
        if path == "/v1/books":
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            with db() as conn:
                rows = conn.execute(
                    """
                    SELECT b.document_id, b.filename, b.title, b.author, b.format, b.size,
                           b.added_at, b.lang, b.genre, b.series, b.favorite, b.opened_at,
                           p.percentage, p.progress, p.device, p.updated_at, p.finished
                    FROM books b
                    LEFT JOIN progress p
                      ON p.username=b.username AND p.document_id=b.document_id
                    WHERE b.username=?
                    ORDER BY b.added_at DESC, b.title
                    """,
                    (user,),
                ).fetchall()
            self._json(
                200,
                {
                    "books": [
                        {
                            "document_id": r["document_id"],
                            "filename": r["filename"],
                            "title": r["title"],
                            "author": r["author"],
                            "format": r["format"],
                            "size": r["size"],
                            "added_at": r["added_at"],
                            "lang": r["lang"] or "",
                            "genre": r["genre"] or "",
                            "series": r["series"] or "",
                            "favorite": bool(r["favorite"]),
                            "opened_at": r["opened_at"] or 0,
                            "percentage": r["percentage"] if r["percentage"] is not None else 0.0,
                            "progress": r["progress"] or "",
                            "device": r["device"] or "",
                            "updated_at": r["updated_at"] or 0,
                            "finished": bool(r["finished"]) or (r["percentage"] or 0) >= 0.99,
                            "has_cover": (r["format"] or "") in {"fb2", "fb2.zip"},
                        }
                        for r in rows
                    ]
                },
            )
            return
        if path.startswith("/v1/books/") and path.endswith("/cover"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = path[len("/v1/books/") : -len("/cover")]
            with db() as conn:
                row = conn.execute(
                    "SELECT filename, stored_name, format FROM books WHERE username=? AND document_id=?",
                    (user, doc),
                ).fetchone()
            if not row:
                self._json(404, {"error": "not_found"})
                return
            stored = user_books_dir(user) / row["stored_name"]
            if not stored.is_file():
                self._json(404, {"error": "no_cover"})
                return
            payload = fb2_bytes(stored.read_bytes(), row["filename"])
            if not payload:
                self._json(404, {"error": "no_cover"})
                return
            cover = fb2_cover(payload)
            if not cover:
                self._json(404, {"error": "no_cover"})
                return
            raw, ctype = cover
            self._bytes(200, raw, ctype, {"Cache-Control": "private, max-age=3600"})
            return
        if path.startswith("/v1/books/") and path.endswith("/fb2"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = path[len("/v1/books/") : -len("/fb2")]
            with db() as conn:
                row = conn.execute(
                    "SELECT filename, stored_name FROM books WHERE username=? AND document_id=?",
                    (user, doc),
                ).fetchone()
            if not row:
                self._json(404, {"error": "not_found"})
                return
            stored = user_books_dir(user) / row["stored_name"]
            if not stored.is_file():
                self._json(404, {"error": "missing_file"})
                return
            payload = fb2_bytes(stored.read_bytes(), row["filename"])
            if not payload:
                self._json(404, {"error": "not_fb2"})
                return
            self._bytes(200, payload, MIME[".fb2"], {"X-Document-Id": doc})
            return
        if path.startswith("/v1/books/"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = path[len("/v1/books/") :]
            with db() as conn:
                row = conn.execute(
                    "SELECT filename, stored_name, format FROM books WHERE username=? AND document_id=?",
                    (user, doc),
                ).fetchone()
            if not row:
                self._json(404, {"error": "not_found"})
                return
            stored = user_books_dir(user) / row["stored_name"]
            if not stored.is_file():
                self._json(404, {"error": "missing_file"})
                return
            data = stored.read_bytes()
            mime = MIME.get("." + row["format"], "application/octet-stream")
            disp = f'attachment; filename="{safe_filename(row["filename"])}"'
            self._bytes(
                200,
                data,
                mime,
                {
                    "Content-Disposition": disp,
                    "X-Document-Id": doc,
                    "X-Filename": quote(row["filename"], safe=""),
                },
            )
            return
        if path == "/v1/opds":
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            with db() as conn:
                rows = conn.execute(
                    "SELECT document_id, filename, title, author, format FROM books WHERE username=? ORDER BY title",
                    (user,),
                ).fetchall()
            entries = []
            for r in rows:
                mime = MIME.get("." + r["format"], "application/octet-stream")
                entries.append(
                    "<entry>"
                    f"<title>{_xml(r['title'] or r['filename'])}</title>"
                    f"<id>urn:ptsync:{_xml(r['document_id'])}</id>"
                    f"<author><name>{_xml(r['author'] or '')}</name></author>"
                    f'<link rel="http://opds-spec.org/acquisition" href="/v1/books/{_xml(r["document_id"])}" type="{mime}"/>'
                    "</entry>"
                )
            feed = (
                '<?xml version="1.0" encoding="UTF-8"?>'
                '<feed xmlns="http://www.w3.org/2005/Atom" xmlns:opds="http://opds-spec.org/2010/catalog">'
                "<title>ptreader</title>"
                "<id>urn:ptsync:library</id>"
                + "".join(entries)
                + "</feed>"
            )
            self._bytes(200, feed.encode("utf-8"), "application/atom+xml; charset=utf-8")
            return
        if self._serve_static(path):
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
        marked = bool(data.get("finished")) or percentage >= 0.99
        with db() as conn:
            existing = conn.execute(
                "SELECT updated_at, percentage, finished FROM progress WHERE username=? AND document_id=?",
                (user, doc),
            ).fetchone()
            if existing and existing["updated_at"] > updated_at:
                self._json(200, {"stored": False, "reason": "older"})
                return
            finished = 1 if marked or (
                existing and (existing["finished"] or float(existing["percentage"] or 0) >= 0.99)
            ) else 0
            conn.execute(
                """
                INSERT INTO progress(username, document_id, percentage, progress,
                                     device, device_id, updated_at, finished)
                VALUES(?,?,?,?,?,?,?,?)
                ON CONFLICT(username, document_id) DO UPDATE SET
                    percentage=excluded.percentage,
                    progress=excluded.progress,
                    device=excluded.device,
                    device_id=excluded.device_id,
                    updated_at=excluded.updated_at,
                    finished=excluded.finished
                """,
                (user, doc, percentage, progress, device, device_id, updated_at, finished),
            )
            conn.execute(
                "UPDATE books SET opened_at=? WHERE username=? AND document_id=?",
                (updated_at, user, doc),
            )
            conn.commit()
        self._json(200, {"stored": True})

    def _store_book(self) -> None:
        user = self._auth_user()
        if not user:
            self._json(401, {"error": "unauthorized"})
            return
        raw_name = self.headers.get("X-Filename") or self.headers.get("X-File-Name") or ""
        filename = Path(unquote(raw_name).replace("\\", "/")).name.strip()
        if not filename:
            self._json(400, {"error": "filename_required"})
            return
        data = self._read_body(MAX_BOOK_BYTES)
        if data is None:
            self._json(413, {"error": "too_large"})
            return
        if not data:
            self._json(400, {"error": "empty_file"})
            return
        doc = document_id_for(data, filename)
        meta = book_meta_from_file(data, filename)
        stored_name = f"{doc}_{safe_filename(filename)}"
        dest = user_books_dir(user) / stored_name
        dest.write_bytes(data)
        now = int(time.time())
        with db() as conn:
            conn.execute(
                """
                INSERT INTO books(username, document_id, filename, stored_name, title, author,
                                  format, size, added_at, lang, genre, series)
                VALUES(?,?,?,?,?,?,?,?,?,?,?,?)
                ON CONFLICT(username, document_id) DO UPDATE SET
                    filename=excluded.filename,
                    stored_name=excluded.stored_name,
                    title=excluded.title,
                    author=excluded.author,
                    format=excluded.format,
                    size=excluded.size,
                    lang=excluded.lang,
                    genre=excluded.genre,
                    series=excluded.series
                """,
                (
                    user,
                    doc,
                    filename,
                    stored_name,
                    meta["title"],
                    meta["author"],
                    book_format(filename),
                    len(data),
                    now,
                    meta["lang"],
                    meta["genre"],
                    meta["series"],
                ),
            )
            conn.commit()
        self._json(
            201,
            {
                "document_id": doc,
                "filename": filename,
                "title": meta["title"],
                "author": meta["author"],
                "format": book_format(filename),
                "size": len(data),
            },
        )

    def do_POST(self) -> None:  # noqa: N802
        path = self._route_path()
        if path == "/v1/sync/progress":
            self._store_progress()
            return
        if path == "/v1/books":
            self._store_book()
            return
        if path.startswith("/v1/books/") and path.endswith("/favorite"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = path[len("/v1/books/") : -len("/favorite")]
            data = self._read_json()
            favorite = 1 if data.get("favorite") else 0
            with db() as conn:
                cur = conn.execute(
                    "UPDATE books SET favorite=? WHERE username=? AND document_id=?",
                    (favorite, user, doc),
                )
                conn.commit()
            if not cur.rowcount:
                self._json(404, {"error": "not_found"})
                return
            self._json(200, {"favorite": bool(favorite)})
            return
        if path == "/v1/users/register":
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
        if path == "/v1/auth/login":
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
        if path == "/v1/tokens":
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
        path = self._route_path()
        if path == "/v1/sync/progress":
            self._store_progress()
            return
        if path == "/v1/books":
            self._store_book()
            return
        self._json(404, {"error": "not_found"})

    def do_DELETE(self) -> None:  # noqa: N802
        path = self._route_path()
        if path.startswith("/v1/books/"):
            user = self._auth_user()
            if not user:
                self._json(401, {"error": "unauthorized"})
                return
            doc = path[len("/v1/books/") :]
            with db() as conn:
                row = conn.execute(
                    "SELECT stored_name FROM books WHERE username=? AND document_id=?",
                    (user, doc),
                ).fetchone()
                if not row:
                    self._json(404, {"error": "not_found"})
                    return
                conn.execute(
                    "DELETE FROM books WHERE username=? AND document_id=?",
                    (user, doc),
                )
                conn.commit()
            stored = user_books_dir(user) / row["stored_name"]
            if stored.is_file():
                stored.unlink()
            self._json(200, {"deleted": True, "document_id": doc})
            return
        if path != "/v1/tokens":
            self._json(404, {"error": "not_found"})
            return
        user = self._auth_user()
        if not user:
            self._json(401, {"error": "unauthorized"})
            return
        query = urlparse(self.path).query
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


def _xml(value: str) -> str:
    return (
        str(value)
        .replace("&", "&amp;")
        .replace("<", "&lt;")
        .replace(">", "&gt;")
        .replace('"', "&quot;")
    )


def main() -> None:
    db().close()
    reindex_books()
    httpd = ThreadingHTTPServer((HOST, PORT), Handler)
    print(f"ptsync listening on http://{HOST}:{PORT}")
    httpd.serve_forever()


if __name__ == "__main__":
    main()
