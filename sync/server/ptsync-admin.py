#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ptsync-admin — выдача и отзыв токенов устройств.

Примеры:

    # создать пользователя
    python3 ptsync-admin.py user-add reader

    # задать новый пароль, если старый забыт
    python3 ptsync-admin.py user-passwd --user reader

    # выдать токен для PocketBook (пароль спросит интерактивно)
    python3 ptsync-admin.py token-add --user reader --device pocketbook

    # список токенов
    python3 ptsync-admin.py token-list --user reader

    # отозвать токен конкретного устройства (например, потерян телефон)
    python3 ptsync-admin.py token-revoke --user reader --device phone

Работает напрямую с базой ptsync, поэтому запускается на сервере под тем же
пользователем, что и служба.
"""
from __future__ import annotations

import argparse
import getpass
import os
import secrets
import sqlite3
import sys
import time
from pathlib import Path

DEFAULT_DB = Path(os.environ.get("PTSYNC_DB") or Path("/var/lib/ptsync/ptsync.sqlite3"))


def open_db(path: Path) -> sqlite3.Connection:
    if not path.exists():
        print(f"нет базы {path} — сервис ещё не запускался?", file=sys.stderr)
        raise SystemExit(1)
    conn = sqlite3.connect(path)
    conn.row_factory = sqlite3.Row
    return conn


def hash_password(password: str) -> str:
    import hashlib

    salt = secrets.token_bytes(16)
    rounds = 200_000
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, rounds)
    return f"pbkdf2_sha256${rounds}${salt.hex()}${digest.hex()}"


def hash_token(token: str) -> str:
    import hashlib

    return hashlib.sha256(token.encode("utf-8")).hexdigest()


def cmd_user_add(args: argparse.Namespace) -> int:
    conn = open_db(args.db)
    password = args.password or getpass.getpass("пароль: ")
    try:
        conn.execute(
            "INSERT INTO users(username, password_hash) VALUES(?,?)",
            (args.user, hash_password(password)),
        )
        conn.commit()
    except sqlite3.IntegrityError:
        print(f"пользователь {args.user} уже существует", file=sys.stderr)
        return 1
    print(f"пользователь {args.user} создан")
    return 0


def cmd_user_passwd(args: argparse.Namespace) -> int:
    conn = open_db(args.db)
    if not conn.execute("SELECT 1 FROM users WHERE username=?", (args.user,)).fetchone():
        print(f"нет пользователя {args.user}", file=sys.stderr)
        return 1
    password = args.password or getpass.getpass("новый пароль: ")
    if not password:
        print("пароль пустой", file=sys.stderr)
        return 1
    conn.execute(
        "UPDATE users SET password_hash=? WHERE username=?",
        (hash_password(password), args.user),
    )
    conn.commit()
    print(f"пароль пользователя {args.user} обновлён")
    return 0


def cmd_token_add(args: argparse.Namespace) -> int:
    conn = open_db(args.db)
    if not conn.execute("SELECT 1 FROM users WHERE username=?", (args.user,)).fetchone():
        print(f"нет пользователя {args.user}", file=sys.stderr)
        return 1
    token = secrets.token_urlsafe(32)
    conn.execute(
        "INSERT INTO tokens(token_hash, username, device, created_at) VALUES(?,?,?,?)",
        (hash_token(token), args.user, args.device, int(time.time())),
    )
    conn.commit()
    print(token)
    print(f"\nлогин:   {args.user}", file=sys.stderr)
    print(f"устройство: {args.device}", file=sys.stderr)
    print("внесите token в sync_token соответствующего ptreader.conf", file=sys.stderr)
    return 0


def cmd_token_list(args: argparse.Namespace) -> int:
    conn = open_db(args.db)
    rows = conn.execute(
        "SELECT device, created_at, last_used_at FROM tokens WHERE username=? ORDER BY created_at",
        (args.user,),
    ).fetchall()
    if not rows:
        print("токенов нет")
        return 0
    for r in rows:
        created = time.strftime("%Y-%m-%d %H:%M", time.localtime(r["created_at"]))
        used = (
            time.strftime("%Y-%m-%d %H:%M", time.localtime(r["last_used_at"]))
            if r["last_used_at"]
            else "никогда"
        )
        print(f"{r['device']:<16} создан {created}  последний вход {used}")
    return 0


def cmd_token_revoke(args: argparse.Namespace) -> int:
    conn = open_db(args.db)
    cur = conn.execute(
        "DELETE FROM tokens WHERE username=? AND device=?", (args.user, args.device)
    )
    conn.commit()
    print(f"отозвано токенов: {cur.rowcount}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="управление пользователями и токенами ptsync")
    ap.add_argument("--db", type=Path, default=DEFAULT_DB)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("user-add", help="создать пользователя")
    p.add_argument("--user", required=True)
    p.add_argument("--password", default="")
    p.set_defaults(func=cmd_user_add)

    p = sub.add_parser("user-passwd", help="задать новый пароль пользователю")
    p.add_argument("--user", required=True)
    p.add_argument("--password", default="")
    p.set_defaults(func=cmd_user_passwd)

    p = sub.add_parser("token-add", help="выдать токен устройству")
    p.add_argument("--user", required=True)
    p.add_argument("--device", required=True)
    p.set_defaults(func=cmd_token_add)

    p = sub.add_parser("token-list", help="список токенов")
    p.add_argument("--user", required=True)
    p.set_defaults(func=cmd_token_list)

    p = sub.add_parser("token-revoke", help="отозвать токен устройства")
    p.add_argument("--user", required=True)
    p.add_argument("--device", required=True)
    p.set_defaults(func=cmd_token_revoke)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
