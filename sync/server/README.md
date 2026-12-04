# ptsync

Лёгкий LAN-сервер прогресса чтения для ptreader. Только стандартная библиотека
Python 3.8+, внешних зависимостей нет.

```bash
python3 ptsync_server.py
```

Слушает `0.0.0.0:8787`.

## Переменные окружения

| Переменная | По умолчанию | Назначение |
|------------|--------------|------------|
| `PTSYNC_HOST` | `0.0.0.0` | адрес прослушивания |
| `PTSYNC_PORT` | `8787` | порт |
| `PTSYNC_DB` | `ptsync.sqlite3` рядом со скриптом | путь к базе |
| `PTSYNC_ALLOW_REGISTER` | `1` | `0` — закрыть `/v1/users/register` после создания учётки |

## API

| Метод | Путь | Назначение |
|-------|------|------------|
| GET | `/v1/health` | проверка живости, без авторизации |
| POST | `/v1/users/register` | `{"username","password"}` |
| POST | `/v1/auth/login` | `{"username","password"}` → `token` |
| POST | `/v1/sync/progress` | загрузка прогресса (клиент ptreader) |
| PUT | `/v1/sync/progress` | то же, для curl и сторонних клиентов |
| GET | `/v1/sync/progress/{document_id}` | чтение прогресса |

Заголовки авторизации: `X-Auth-User`, `X-Auth-Key`.

Слияние — last-write-wins по `updated_at`; запись с меньшим `updated_at`
отклоняется с `{"stored": false, "reason": "older"}`.

БД: `ptsync.sqlite3` (в `.gitignore`).

Развёртывание на домашнем сервере, TLS и публикация наружу:
[docs/deploy-ptsync.md](../../docs/deploy-ptsync.md).
