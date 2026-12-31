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

## Как добавить нового пользователя

Все команды выполняются на VM `ptsync` (10.0.0.1). Логин придумываете сами:
латиница без пробелов, например `reader` или `wife`.

1. Создать учётку. Пароль команда спросит скрытым вводом; в базу попадёт только хеш.

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-add --user wife
```

Либо сразу с паролем в командной строке, если так удобнее:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-add --user wife --password 'новый-пароль'
```

2. Запомнить: **логин** и **пароль** нужны для входа в веб
`https://ptsync.jdoe.ru` и для выпуска токенов. На устройства пароль не
вписывают.

3. Выдать токен каждому устройству этого человека. Имя `--device` любое, лишь бы
потом было понятно, чей это аппарат.

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user wife --device wife-phone
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user wife --device wife-windows
```

`token-add` печатает токен один раз. Сервер хранит только хеш, повторно
показать токен нельзя. Потеряли — отзовите и выдайте новый.

4. Прописать доступ:
   - веб — логин и пароль на странице входа;
   - Android — Настройки → Синхронизация: адрес, логин, токен этого телефона;
   - Windows — **Настройки**: адрес, логин и токен этого компьютера;
   - PocketBook — те же ключи в `/mnt/ext1/system/ptreader.conf`.

5. Проверить список токенов пользователя:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-list --user wife
```

Сменить забытый пароль: `user-passwd`. Отозвать устройство: `token-revoke`.
Саморегистрация на сервере закрыта (`PTSYNC_ALLOW_REGISTER=0`), учётки создаёт
только администратор.

## Сервер: первый пользователь и токены

На VM `ptsync` (10.0.0.1, там живёт сервис):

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

В приложении: **Настройки**. Впишите адрес, логин и токен этого компьютера,
нажмите **Сохранить**, затем **Проверить**. Значения пишутся в `ptreader.conf`
рядом с `ptreader-win.exe`, поэтому запуск с ярлыка или с другого диска ничего
не ломает. Тот же файл можно править вручную и перезапустить программу.

```ini
sync_url=https://ptsync.jdoe.ru
sync_user=reader
sync_token=<токен для windows>
books_root=D:\books
```

`books_root` принимает и `Books` (папка рядом с EXE), и `D:\books`, и сетевой
путь `\\nas\share\books`. В библиотеке открываются FB2, `.fb2.zip`, `.fbz` и EPUB.

## Android

В приложении: **Настройки → Синхронизация**.

| Поле | Что вписать |
|------|-------------|
| адрес сервера | `https://ptsync.jdoe.ru` |
| пользователь | логин на `ptsync`, например `reader` |
| токен устройства | токен именно этого телефона, не пароль |

Сохранить и нажать **Проверить**. Токен для телефона:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user reader --device phone
```

У каждого телефона свой токен. Если телефон жены ходит в ту же учётку, выдайте
отдельный `--device wife-phone`. Если у жены должна быть своя библиотека и свой
прогресс — сначала создайте отдельного пользователя.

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

## Несколько читателей

Один пользователь `ptsync` — одна общая библиотека и один прогресс на все его
устройства. Ваша читалка, ваш телефон и веб с логином `reader` видят одни и те
же книги и одно и то же место чтения.

Жене, если она читает своё, нужна отдельная учётка:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-add --user wife
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py token-add --user wife --device wife-phone
```

На её Android: пользователь `wife` и этот токен. В веб она входит логином
`wife` и своим паролем. Книги и позиция `reader` ей не видны, и наоборот.

Если оба читают одну семейную полку и продолжают с того же места, можно
оставить одну учётку `reader` и выдать каждому устройству свой токен.

## Если забыли пароль входа

Пароль на сервере хранится только как хеш, восстановить исходную строку нельзя.
Можно задать новый пароль на VM `ptsync`:

```bash
sudo -u ptsync python3 /opt/ptsync/ptsync-admin.py user-passwd --user reader
```

Команда спросит новый пароль и сразу запишет новый хеш. Уже выданные токены
устройств продолжают работать: Windows, PocketBook и телефон ходят по
`sync_token`, а не по паролю. В веб после смены пароля нужно войти заново.
