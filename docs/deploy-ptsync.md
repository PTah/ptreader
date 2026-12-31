# ptsync: развёртывание

Сервис прогресса чтения и домашней библиотеки. Схема: **ptsync**
(10.0.0.1:8787) держит приложение, **haproxy-home** (10.0.0.1)
терминирует TLS для `https://ptsync.jdoe.ru`.

Токены и учётки: [tokens.md](tokens.md). Параметры клиента: [config.md](config.md).

## Новый сервер

На чистой Ubuntu/Debian из корня клона:

```bash
sudo bash scripts/install-ptsync.sh
```

Скрипт ставит Python при необходимости, пользователя `ptsync`, каталоги
`/opt/ptsync` и `/var/lib/ptsync`, unit systemd, закрывает саморегистрацию и
проверяет `/v1/health` и веб-читалку. Повторный запуск обновляет код и веб,
база и книги остаются.

Первого пользователя после установки:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-add --user reader
```

Либо сразу:

```bash
sudo PTSYNC_ADMIN_USER=reader PTSYNC_ADMIN_PASSWORD='пароль' bash scripts/install-ptsync.sh
```

Скрипт работает только на том хосте, где его запустили. TLS и публикацию
наружу он не трогает: это по-прежнему reverse proxy.

## Что уже развёрнуто

| Компонент | Где | Состояние |
|-----------|-----|-----------|
| `ptsync.service` | VM `ptsync`, `/opt/ptsync/ptsync_server.py` | active, `systemctl status ptsync` |
| База | `/var/lib/ptsync/ptsync.sqlite3` | владелец `ptsync` |
| Книги | `/var/lib/ptsync/books` | общая библиотека |
| Веб | `/opt/ptsync/web` | главная, каталог, карточка, читалка |
| Настройки службы | `/etc/ptsync/ptsync.env` | `PTSYNC_ALLOW_REGISTER=0` |
| Пользователь `reader` | база ptsync | создан |
| Токены устройств | база ptsync | `pocketbook`, `windows`, `phone`, `android` |
| Прокси | haproxy-home, `backend bk_ptsync` | backend `10.0.0.1:8787` |
| Сертификат | `jdoe.pem` | Let's Encrypt, SAN включает `ptsync.jdoe.ru` |
| Статический DHCP | home-router | MAC `BC:24:11:6C:F2:E7` → `10.0.0.1`, имя `ptsync` |
| LAN DNS | home-router, `dnsmasq` | `ptsync.jdoe.ru → 10.0.0.1` |

Проверка:

```bash
curl -s https://ptsync.jdoe.ru/v1/health
# {"ok": true, "service": "ptsync"}
```

## Выбор хоста

| Хост | Ресурсы | Чем занят | Решение |
|------|---------|-----------|---------|
| **ptsync** 10.0.0.1 | Ubuntu 24.04, диск 48 GB | только ptsync | **сервис живёт здесь** |
| haproxy-home 10.0.0.1 | 4 vCPU, 3.9 GB, 15 GB / | TLS-терминатор, ACME, фронты всех домашних хостов | только прокси |
| netlynx-home 10.0.0.1 | 4 vCPU, 3.9 GB, 21 GB / | Docker, `NetLynx.service`, nginx | ptsync снят |
| zabbix-home 10.0.0.1 | — | мониторинг | не подходит |
| home-router 10.0.0.1 | 4 vCPU, 7.8 GB, 98 GB / | dnsmasq, NAT | DHCP и DNS |

HAProxy отделён от приложения намеренно: сертификаты, ACL и автопродление уже
живут в одном месте. Имя `ptsync.jdoe.ru` и снаружи, и изнутри LAN
указывает на HAProxy; сам процесс слушает только LAN `:8787`.

## Устройство службы

`deploy/ptsync/ptsync.service` — systemd-юнит с жёсткой изоляцией
(`ProtectSystem=strict`, `PrivateTmp`, `NoNewPrivileges`, `ReadWritePaths=/var/lib/ptsync`).
Конфигурация читается из `/etc/ptsync/ptsync.env`:

```ini
PTSYNC_HOST=0.0.0.0
PTSYNC_PORT=8787
PTSYNC_DB=/var/lib/ptsync/ptsync.sqlite3
PTSYNC_ALLOW_REGISTER=0
PTSYNC_BOOKS=/var/lib/ptsync/books
PTSYNC_WEB=/opt/ptsync/web
```

`PTSYNC_ALLOW_REGISTER=0` закрывает саморегистрацию: учётки и токены создаются
администратором (`ptsync-admin.py`), а не кем угодно из сети.

## HAProxy

В `fe_http` и `fe_https` добавлено:

```haproxy
acl host_ptsync hdr(host) -i ptsync.jdoe.ru
use_backend bk_ptsync if host_ptsync
```

Backend (`deploy/haproxy/ptsync-backend.cfg`):

```haproxy
backend bk_ptsync
    mode http
    option httpchk
    http-check send meth GET uri /v1/health ver HTTP/1.1 hdr Host ptsync.jdoe.ru
    http-check expect status 200
    server ptsync1 10.0.0.1:8787 check inter 10s rise 2 fall 3
```

Порт 8787 наружу **не публикуется**: сервис работает по plain HTTP и не должен
быть доступен в обход TLS-терминатора.

Применить изменения:

```bash
sudo haproxy -c -f /etc/haproxy/haproxy.cfg
sudo systemctl reload haproxy
```

## Сертификат

`ptsync.jdoe.ru` добавлен в существующий сертификат:

```bash
sudo certbot certonly --webroot -w /var/www/certbot --expand \
  --cert-name jdoe-home \
  -d jdoe.ru -d broker.jdoe.ru -d courser.jdoe.ru \
  -d git.jdoe.ru -d haos.jdoe.ru -d oldbox.jdoe.ru \
  -d photostation.jdoe.ru -d zabbix.jdoe.ru \
  -d ptsync.jdoe.ru
```

Deploy-хук `/etc/letsencrypt/renewal-hooks/deploy/haproxy-jdoe.sh`
собирает PEM, проверяет конфиг и перезагружает HAProxy — руками ничего делать не
нужно ни сейчас, ни при продлении.

## Внешний доступ

`ptsync.jdoe.ru` в публичном DNS указывает на **203.0.113.10**.

Проброс уже настроен на домашнем роутере (`home-router`, Ubuntu + nftables), в
таблице `ip nat`:

```nft
iifname "eth0" fib daddr type local tcp dport 80   dnat to 10.0.0.1:80
iifname "eth0" fib daddr type local tcp dport 443  dnat to 10.0.0.1:443
iifname "eth0" fib daddr type local tcp dport 2222 dnat to 10.0.0.1:2222
iifname "eth0" fib daddr type local tcp dport 3389 dnat to 10.0.0.1:3389
```

То есть весь внешний HTTP/HTTPS идёт на **haproxy-home**, а тот уже раздаёт по
именам хостов — включая `ptsync.jdoe.ru`. Отдельного правила под ptsync не
требуется.

Проверено с внешнего сервера:

```bash
curl -s https://ptsync.jdoe.ru/v1/health
# {"ok": true, "service": "ptsync"}
```

**Важно при диагностике:** изнутри домашней сети запрос на публичный IP дома
может не работать — hairpin-NAT для этого адреса не настроен. Внутри дома DNS
отдаёт `10.0.0.1`, и обращение идёт напрямую в HAProxy. Поэтому проверять
внешний доступ надо снаружи, а не с рабочей машины в LAN.

## Обновление сервиса

На уже установленном хосте достаточно снова запустить
`sudo bash scripts/install-ptsync.sh` из свежего клона. Вручную:

```bash
sudo install -o ptsync -g ptsync -m 0644 ptsync_server.py /opt/ptsync/
sudo install -o ptsync -g ptsync -m 0755 ptsync-admin.py  /opt/ptsync/
sudo mkdir -p /opt/ptsync/web /var/lib/ptsync/books
sudo cp -a apps/web/. /opt/ptsync/web/
sudo chown -R ptsync:ptsync /opt/ptsync/web /var/lib/ptsync/books
sudo systemctl restart ptsync
curl -s http://127.0.0.1:8787/v1/health
```

## Сопровождение

| Что | Как |
|-----|-----|
| Логи | `journalctl -u ptsync -f` |
| Перезапуск | `sudo systemctl restart ptsync` |
| Бэкап базы | `sudo cp /var/lib/ptsync/ptsync.sqlite3 /var/backups/ptsync-$(date +%F).sqlite3` |
| Новый пользователь | `sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-add --user wife` |
| Список токенов | `sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-list --user reader` |
| Отзыв токена | `sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-revoke --user reader --device phone` |
| Как завести логин, пароль и токены | [tokens.md](tokens.md) |

## Проверки в репозитории

| Тест | Что проверяет |
|------|---------------|
| `tests/test_ptsync_integration.py` | API локально: регистрация, вход, POST прогресса, LWW, отдельные токены |
| `tests/test_ptsync_books.py` | библиотека, метаданные, избранное, удаление, SPA `/books` |
| `tests/test_tls_sync.py` | TLS обязателен: самоподписанный сертификат отклоняется, `http://` не принимается без явного разрешения |
| `tests/test_sync_e2e.py` | реальный HTTPS-сервер: выдача токена, запись и чтение прогресса |
| `tests/test_settings_paths.py` | `books_root`: относительный, абсолютный, отсутствующий каталог |

`test_sync_e2e.py` запускается с `PTSYNC_TEST_USER` и `PTSYNC_TEST_PASSWORD`;
без них и без доступа к серверу тест пропускается.
