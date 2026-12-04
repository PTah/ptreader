#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Создание и правка релизов Gitea с гарантированной кодировкой UTF-8.

PowerShell отправляет тело запроса в кодировке консоли, из-за чего кириллица
превращается в '?'. Этот скрипт всегда шлёт UTF-8 и проверяет результат.

Примеры:

    python tools/gitea-release.py --repo jdoe/ptreader update v0.5.1 \
        --notes-file docs/release-notes/v0.5.1.md

    python tools/gitea-release.py --repo jdoe/ptreader show v0.5.1
"""
from __future__ import annotations

import argparse
import base64
import json
import sys
import urllib.error
import urllib.request
from pathlib import Path

CONF = Path.home() / "CursorRules" / "local" / "jdoe-gitea.conf"


def conf_val(text: str, key: str) -> str:
    for line in text.splitlines():
        line = line.strip()
        if line.startswith(key) and "=" in line:
            return line.split("=", 1)[1].strip().strip('"').strip("'")
    return ""


def api_context(conf: Path) -> tuple[str, dict[str, str]]:
    text = conf.read_text(encoding="utf-8", errors="replace")
    api = conf_val(text, "GiteaApiUrl").rstrip("/")
    user = conf_val(text, "GiteaApiUser")
    password = conf_val(text, "GiteaApiPassword")
    if not api or not user:
        raise SystemExit(f"не прочитать {conf}")
    token = base64.b64encode(f"{user}:{password}".encode()).decode()
    return api, {"Authorization": f"Basic {token}"}


def request(method: str, url: str, headers: dict[str, str], payload: object | None = None):
    data = None
    hdrs = dict(headers)
    if payload is not None:
        # ensure_ascii=False + encode("utf-8") — ключевой момент
        data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        hdrs["Content-Type"] = "application/json; charset=utf-8"
    req = urllib.request.Request(url, data=data, headers=hdrs, method=method)
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            raw = resp.read()
            return resp.status, json.loads(raw.decode("utf-8")) if raw else {}
    except urllib.error.HTTPError as exc:
        body = exc.read().decode("utf-8", errors="replace")
        return exc.code, {"error": body}


def find_release(api: str, headers: dict[str, str], repo: str, tag: str):
    st, rel = request("GET", f"{api}/api/v1/repos/{repo}/releases/tags/{tag}", headers)
    return rel if st == 200 else None


def cmd_show(args) -> int:
    api, headers = api_context(args.conf)
    rel = find_release(api, headers, args.repo, args.tag)
    if not rel:
        print(f"релиз {args.tag} не найден", file=sys.stderr)
        return 1
    print(f"tag={rel['tag_name']} name={rel['name']} assets={len(rel.get('assets') or [])}")
    print(f"url={rel['html_url']}")
    body = rel.get("body") or ""
    cyr = sum(1 for ch in body if "\u0400" <= ch <= "\u04FF")
    print(f"кириллицы в теле: {cyr}, символов '?': {body.count('?')}")
    print("--- body ---")
    print(body)
    return 0


def cmd_update(args) -> int:
    api, headers = api_context(args.conf)
    rel = find_release(api, headers, args.repo, args.tag)
    if not rel:
        print(f"релиз {args.tag} не найден", file=sys.stderr)
        return 1
    body = Path(args.notes_file).read_text(encoding="utf-8")
    st, out = request(
        "PATCH", f"{api}/api/v1/repos/{args.repo}/releases/{rel['id']}", headers, {"body": body}
    )
    if st != 200:
        print(f"PATCH не прошёл: {st} {out}", file=sys.stderr)
        return 1
    # Перечитываем и проверяем, что кириллица дошла
    check = find_release(api, headers, args.repo, args.tag)
    got = check.get("body") or ""
    cyr = sum(1 for ch in got if "\u0400" <= ch <= "\u04FF")
    if cyr == 0:
        print("ВНИМАНИЕ: после обновления кириллицы нет — проверьте кодировку", file=sys.stderr)
        return 1
    print(f"обновлено: {check['html_url']} (кириллицы: {cyr})")
    return 0


def list_releases(api: str, headers: dict[str, str], repo: str) -> list:
    out = []
    page = 1
    while True:
        st, data = request(
            "GET", f"{api}/api/v1/repos/{repo}/releases?limit=50&page={page}", headers
        )
        if st != 200 or not isinstance(data, list):
            raise SystemExit(f"list releases failed: {st} {data}")
        if not data:
            break
        out.extend(data)
        if len(data) < 50:
            break
        page += 1
    return out


def prune_releases(api: str, headers: dict[str, str], repo: str, keep: int) -> int:
    """Оставить только keep самых новых релизов. Возвращает число удалённых."""
    if keep < 1:
        return 0
    rels = list_releases(api, headers, repo)
    rels.sort(key=lambda r: r.get("created_at") or "", reverse=True)
    dropped = 0
    for r in rels[keep:]:
        rid = r["id"]
        tag = r.get("tag_name") or "?"
        st, out = request("DELETE", f"{api}/api/v1/repos/{repo}/releases/{rid}", headers)
        if st not in (200, 204, 404):
            print(f"не удалось удалить {tag}: {st} {out}", file=sys.stderr)
            continue
        print(f"удалён старый релиз {tag}")
        dropped += 1
    return dropped


def cmd_prune(args) -> int:
    api, headers = api_context(args.conf)
    rels = list_releases(api, headers, args.repo)
    rels.sort(key=lambda r: r.get("created_at") or "", reverse=True)
    print(f"релизов: {len(rels)}, оставляем: {args.keep}")
    for i, r in enumerate(rels):
        mark = "KEEP" if i < args.keep else "DROP"
        print(f"  [{mark}] {r.get('tag_name')}  {r.get('created_at')}")
    if args.dry_run:
        return 0
    n = prune_releases(api, headers, args.repo, args.keep)
    print(f"удалено: {n}")
    return 0


def cmd_create(args) -> int:
    api, headers = api_context(args.conf)
    body = Path(args.notes_file).read_text(encoding="utf-8")
    payload = {
        "tag_name": args.tag,
        "target_commitish": args.target,
        "name": args.name or f"ptreader {args.tag.lstrip('v')}",
        "body": body,
        "draft": False,
        "prerelease": False,
    }
    st, out = request("POST", f"{api}/api/v1/repos/{args.repo}/releases", headers, payload)
    if st >= 300:
        print(f"создание не прошло: {st} {out}", file=sys.stderr)
        return 1
    print(f"создан: {out.get('html_url')}")
    # На home держим только keep последних релизов.
    keep = getattr(args, "keep", 3)
    if keep > 0:
        n = prune_releases(api, headers, args.repo, keep)
        if n:
            print(f"очистка: удалено старых релизов: {n} (keep={keep})")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="релизы Gitea с UTF-8")
    ap.add_argument("--conf", type=Path, default=CONF)
    ap.add_argument("--repo", required=True, help="например jdoe/ptreader")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("show")
    p.add_argument("tag")
    p.set_defaults(func=cmd_show)

    p = sub.add_parser("update")
    p.add_argument("tag")
    p.add_argument("--notes-file", required=True)
    p.set_defaults(func=cmd_update)

    p = sub.add_parser("create")
    p.add_argument("tag")
    p.add_argument("--notes-file", required=True)
    p.add_argument("--name", default="")
    p.add_argument("--target", default="main")
    p.add_argument("--keep", type=int, default=3, help="сколько релизов оставить (0 = не чистить)")
    p.set_defaults(func=cmd_create)

    p = sub.add_parser("prune", help="оставить только N последних релизов")
    p.add_argument("--keep", type=int, default=3)
    p.add_argument("--dry-run", action="store_true")
    p.set_defaults(func=cmd_prune)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
