# Учётные записи, токены и как их прописать на устройствах

Сервер `ptsync` знает три вещи: **пользователей**, **токены устройств** и
**прогресс чтения**. Пароль пользователя нужен только для входа и для выдачи
токенов; сами устройства работают по токену.

## Где что хранится

| Что | Где | Формат |
|-----|-----|--------|
| Пользователи | база ptsync, таблица `users` | пароль — `pbkdf2_sha256$200000$соль$хеш` |
| Токены устройств | база ptsync, таблица `tokens` | хранится только `sha256(токен)`; отозвать можно по устройству |
| Логин + токен устройства | `ptreader.conf` на самом устройстве | `sync_user`, `sync_token` |
| Секреты сервера | `/etc/ptsync/ptsync.env` (права 600) | `PTSYNC_BOOTSTRAP_TOKEN`, путь к базе |

Пароли и токены **не** лежат в репозитории и не попадают в git: конфиг с
токеном живёт на устройстве, база — в `/var/lib/ptsync`.

## Схема

```text
пароль  ──(один раз)──►  ptsync-admin.py / /v1/tokens  ──►  токен устройства
                                                              │
                                                   ptreader.conf: sync_user + sync_token
```

Токен — это не пароль: он даёт доступ только к прогрессу своего пользователя,
его можно отозвать, не меняя пароль на остальных устройствах.

## Сервер: первый пользователь и токены

На `netlynx-home` (там живёт сервис):

```bash
# 1. Пользователь. Пароль спросят интерактивно.
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-add --user reader

# 2. Токен для каждого устройства — свой.
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user reader --device pocketbook
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user reader --device windows
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user reader --device phone
```

Команда `token-add` печатает токен один раз — сервер хранит только его хеш,
восстановить напечатанное значение потом нельзя. Потеряли — отзовите и выдайте
новый:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-list --user reader
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-revoke --user reader --device phone
```

Тот же токен можно получить по HTTP, если удобнее с телефона:

```bash
curl -s -X POST https://ptsync.jdoe.ru/v1/tokens \
  -H 'Content-Type: application/json' \
  -d '{"username":"reader","password":"<пароль>","device":"phone"}'
# {"username":"reader","token":"...","device":"phone"}
```

`POST /v1/auth/login` делает то же самое (логин + пароль → токен) и оставлен для
совместимости.

## PocketBook

Файл: `/mnt/ext1/system/ptreader.conf` (правьте с ридера или через USB из
`system/`).

```ini
sync_url=https://ptsync.jdoe.ru
sync_user=reader
sync_token=<токен для pocketbook>
```

Применяется при следующем запуске приложения. Проверить, что связь есть: открыть
книгу и перелистнуть страницу — прогресс уйдёт на сервер, а строка состояния в
библиотеке покажет число книг (значит конфиг прочитан).

## Windows

Файл `ptreader.conf` **рядом с `ptreader-win.exe`** (приложение ищет конфиг в
своём каталоге, поэтому запускать можно откуда угодно — с ярлыка, с другого диска).

```ini
sync_url=https://ptsync.jdoe.ru
sync_user=reader
sync_token=<токен для windows>
books_root=D:\books
```

`books_root` принимает и `Books` (папка рядом с EXE), и `D:\books`, и сетевой
путь `\\nas\share\books`.

## Смартфон

Отдельного приложения пока нет; синхронизация идёт по тому же HTTP API, поэтому
токен выдаётся так же — с `--device phone`. Подставить его нужно в настройках
клиента: `sync_user` = логин, `sync_token` = токен, адрес —
`https://ptsync.jdoe.ru`.

Для проверки с телефона достаточно браузера или `curl`:

```bash
curl -s https://ptsync.jdoe.ru/v1/health
# {"ok": true, "service": "ptsync"}
```

## Почему только HTTPS

Клиент отказывается работать по `http://`, если явно не разрешено обратное:
`pt_http_parse_url()` возвращает ошибку, и запрос не уходит.

- **Windows** — WinHTTP, проверка сертификата по хранилищу системы.
- **PocketBook** — `libcurl` прошивки (OpenSSL 1.0.2), проверка цепочки включена.

Проверено тестом `tests/test_tls_sync.py`: самоподписанный сертификат
**отклоняется**, а `http://` не принимается при `sync_allow_plain_http=0`.

Отдельный ключ `sync_allow_plain_http=1` существует только для отладки в
локальной сети — на устройствах его лучше не включать.

## Если токен утёк

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-revoke --user reader --device phone
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user reader --device phone
```

Отзыв действует сразу: следующий запрос со старым токеном получит `401`.
