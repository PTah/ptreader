# ptreader

Лёгкий ридер электронных книг для **PocketBook** (InkView) и **Windows**, с библиотекой «как у стока», жестами и синхронизацией прогресса в домашней LAN.

Репозиторий: [github.com/PTah/ptreader](https://github.com/PTah/ptreader)

## Цель

Быстрый старт, быстрое открытие файлов, привычный главный экран PocketBook, умная группировка авторов, жесты чтения и общий прогресс между ридером / ПК / телефоном.

- ТЗ: [docs/TZ.md](docs/TZ.md)
- Конфиг: [docs/config.md](docs/config.md)
- Android: [apps/android/README.md](apps/android/README.md)
- Токены и учётки: [docs/tokens.md](docs/tokens.md)
- Sync: [docs/sync.md](docs/sync.md), развёртывание: [docs/deploy-ptsync.md](docs/deploy-ptsync.md)
- Сборка PB: [scripts/build-pocketbook.md](scripts/build-pocketbook.md)

## Язык и стек

| Слой | Технология |
|------|------------|
| Ядро | **C11** (авторы, FB2, библиотека, pager, sync-клиент) |
| Windows | Win32 GUI (`apps/windows`) |
| PocketBook | InkView (`apps/pocketbook`; host — `inkview_stub.h`) |
| Android | Java + SDK (`apps/android`), сборка без Gradle |
| Host-тесты | C (`PT_HOST`) + Python |
| Домашний sync | **ptsync** — Python stdlib HTTP + SQLite |

## Статус

`0.8.3` — исправлена кнопка «Настройки» на Windows; поиск и клавиши в библиотеке.

## Быстрый старт (Windows, portable)

```powershell
# SDK для PB740 (опционально, ~1.2 GB) + inkview headers
powershell -ExecutionPolicy Bypass -File .\scripts\Install-PocketBookSdk.ps1

# host + PB-stub + GUI + dist\ptreader-win\
powershell -ExecutionPolicy Bypass -File .\scripts\build-windows.ps1

# тесты
powershell -ExecutionPolicy Bypass -File .\scripts\run-host-tests.ps1

# переносимый каталог (только системные DLL Windows)
.\dist\ptreader-win\ptreader-win.exe
```

Конфиг: скопируйте `ptreader.conf.example` → `ptreader.conf`.  
`PTREADER_BOOKS` переопределяет корень библиотеки. EXE не требует VC++ Redistributable.

Описание всех параметров конфига и того, что программа переопределяет сама:
[docs/config.md](docs/config.md).

## PocketBook

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\build-pocketbook.ps1
# → build\ptreader.app
```

Host-stub без SDK: `build\ptreader-pb-host.exe`.  
Подробности: [scripts/build-pocketbook.md](scripts/build-pocketbook.md).  
Книги: `/mnt/ext1/Books`, конфиг: `/mnt/ext1/system/ptreader.conf`.
HTTPS на устройстве — системный `libcurl` прошивки (OpenSSL), своих библиотек класть не нужно.

## Жесты и клавиши (чтение)

| Жест / клавиша | Действие |
|----------------|----------|
| Свайп справа вверх/вниз | яркость ± (`brightness_step`) |
| Свайп слева вверх/вниз | теплота ± (`brightness_step`) |
| Щипок разведение/сведение (PocketBook) | шрифт ±, нарезка пересчитывается |
| `A+` / `A-`, Ctrl+колесо, `+`/`-` (Windows) | шрифт ± |
| Тап левый/правый низ | страница − / + |
| Аппаратные листалки: коротко | ±1 страница |
| Аппаратные листалки: долго | ±`long_press_pages` (по умолчанию 10) |

Изменения шрифта и папки книг сохраняются в `ptreader.conf` автоматически.

## Sync (HTTPS)

```bash
# локально для разработки
python sync/server/ptsync_server.py
# http://0.0.0.0:8787  /v1/health
```

Рабочий сервис: **https://ptsync.jdoe.ru** (netlynx-home + HAProxy).
TLS обязателен: `http://` отвергается, пока явно не включён `sync_allow_plain_http`.
Токены устройств и учётки: [docs/tokens.md](docs/tokens.md).

## Структура

```text
include/          публичные заголовки ядра
src/              авторы, FB2, library, pager, sync, settings
apps/windows/     Win32 приложение
apps/pocketbook/  InkView приложение
sync/server/      ptsync
tests/            Python + fixtures
```

## Целевое устройство

PocketBook InkPad 3 (`PB740` / `U740`), FW 6.x, Allwinner B288.
