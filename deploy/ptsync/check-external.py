#!/usr/bin/env python3
"""Проверка внешней доступности ptsync с удалённого сервера (пароль из logins)."""
from __future__ import annotations

import sys

import paramiko

HOSTS = [
    ("198.51.100.13", "jdoe", "CHANGE_ME"),
    ("198.51.100.14", "jdoe", "CHANGE_ME"),
]
CMD = (
    "curl -s -o /dev/null -w 'code=%{http_code} tls=%{ssl_verify_result} time=%{time_total}\\n' "
    "--max-time 15 https://ptsync.jdoe.ru/v1/health; "
    "curl -s --max-time 15 https://ptsync.jdoe.ru/v1/health; echo"
)


def main() -> int:
    ok_any = False
    for host, user, password in HOSTS:
        print(f"=== {host} ===")
        try:
            cli = paramiko.SSHClient()
            cli.set_missing_host_key_policy(paramiko.AutoAddPolicy())
            cli.connect(host, username=user, password=password, timeout=15, banner_timeout=20)
            _, out, err = cli.exec_command(CMD, timeout=40)
            text = out.read().decode(errors="replace").strip()
            errtxt = err.read().decode(errors="replace").strip()
            print(text or "(no output)")
            if errtxt:
                print("stderr:", errtxt[:200])
            if "code=200" in text and '"ok"' in text:
                ok_any = True
            cli.close()
        except Exception as exc:  # noqa: BLE001
            print(f"ssh failed: {exc}")
    return 0 if ok_any else 1


if __name__ == "__main__":
    sys.exit(main())
