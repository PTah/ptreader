# ptsync — домашняя синхронизация прогресса

## Зачем

Читать на ПК → продолжить на PocketBook → дочитать в телефоне. Без чужого облака, в домашней LAN.

## Компоненты

| Компонент | Где крутится | Роль |
|-----------|--------------|------|
| `ptsync` server | NAS / home-сервер / ПК дома | SQLite + HTTP API |
| ptreader (PB) | InkPad 3 | push/pull прогресса |
| ptreader-desktop / CLI | Windows/Linux | то же API |
| mobile (позже) | Android | то же API |

## Деплой (целевой)

Сервис крутится на отдельной VM **ptsync** (10.0.0.1:8787), снаружи и из
LAN — `https://ptsync.jdoe.ru` через HAProxy на haproxy-home.
Полная инструкция: [deploy-ptsync.md](deploy-ptsync.md).
Новый сервер: `sudo bash scripts/install-ptsync.sh`.

Регистрация одного домашнего пользователя (или семейных учёток). Пароль — только hash на сервере.

## Идентификация книги

1. Посчитать `partial_md5` (первые/средние/хвостовые блоки файла) → `document_id`.
2. Если файл недоступен целиком — fallback `sha1(basename_normalized + ":" + size)`.

Клиенты должны использовать **один алгоритм**, иначе прогресс не сматчится.

## Конфликты

- По умолчанию: новее по `updated_at` побеждает.
- В UI: «На PB740 дальше (47%) — перейти?» при открытии, если remote > local.

## API

| Метод | Путь | Назначение |
|-------|------|------------|
| GET | `/v1/health` | liveness, без авторизации |
| POST | `/v1/users/register` | создать учётку |
| POST | `/v1/auth/login` | получить token |
| POST | `/v1/sync/progress` | загрузить прогресс; `finished: true` или `percentage >= 0.99` ставит отметку «прочитанная» |
| PUT | `/v1/sync/progress` | то же для curl и сторонних клиентов |
| GET | `/v1/sync/progress/{document_id}` | получить прогресс и отметку `finished` |
| GET | `/v1/books` | список общей библиотеки |
| PUT/POST | `/v1/books` | загрузить книгу |
| GET | `/v1/books/{document_id}` | скачать книгу |
| GET | `/v1/books/{document_id}/cover` | обложка FB2 |
| POST | `/v1/books/{document_id}/favorite` | избранное |
| DELETE | `/v1/books/{document_id}` | удалить книгу с сервера |
| GET | `/v1/opds` | OPDS-каталог |

Веб-читалка открывается на том же адресе, что и API: `https://ptsync.jdoe.ru/`.

Авторизация — заголовки `X-Auth-User` и `X-Auth-Key`.

## Безопасность LAN

- В чистой домашней сети HTTP допустим.
- При доступе извне: Tailscale/WireGuard + HTTPS или только VPN.
- Токен сессии после login; без token — только `/v1/health`.
- Клиент пока умеет только `http://` — `https://` в `sync_url` не сработает,
  подробности в [deploy-ptsync.md](deploy-ptsync.md).

## Совместимость с KOReader

Протокол ptsync вдохновлён kosync (document + percentage + progress + device).  
Полная совместимость с `sync.koreader.rocks` — опциональный адаптер позже, не блокер v1.
