# ptreader

Ридер электронных книг с библиотекой, жестами и синхронизацией прогресса через домашний сервер.

Репозиторий: [github.com/PTah/ptreader](https://github.com/PTah/ptreader)

## Цель

Целевые клиенты новой версии: **Android** (ОНИКС БУКС Кон-Тики 5), **Windows**, **Mac** и **веб**. Одна веб-читалка, домашний сервер и тонкие оболочки. Подробности: [docs/TZ.md](docs/TZ.md).

Сейчас в репозитории ещё работают клиенты Windows Win32, PocketBook InkView и Java-Android. Веб-читалка и общая библиотека уже на домашнем `ptsync`.

- ТЗ: [docs/TZ.md](docs/TZ.md)
- Конфиг: [docs/config.md](docs/config.md)
- Android: [apps/android/README.md](apps/android/README.md)
- Токены и учётки: [docs/tokens.md](docs/tokens.md)
- Sync: [docs/sync.md](docs/sync.md), развёртывание: [docs/deploy-ptsync.md](docs/deploy-ptsync.md)
- Новый сервер ptsync: `sudo bash scripts/install-ptsync.sh`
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

`0.9.19` — при обновлении библиотеки Windows показывает ход работы и на это время гасит кнопки «Обновить», «Библиотека» и «Настройки».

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
Книги: FB2, `.fb2.zip`, `.fbz` и EPUB в папке `Books` или в выбранной «Папка…».  
Синхронизация: **Настройки** — адрес, логин и токен устройства, затем «Сохранить» и «Проверить».  
Обновление: после запуска программа тихо сверяет версию с [релизами GitHub](https://github.com/PTah/ptreader/releases/latest). Вручную — **Настройки → Обновления**. Подмена `ptreader-win.exe` идёт тем же файлом с `--apply-update`, без PowerShell.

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
# http://0.0.0.0:8787  веб-читалка и /v1/health

# новый Ubuntu/Debian-сервер
sudo bash scripts/install-ptsync.sh
```

Рабочий сервис: **https://ptsync.jdoe.ru** (VM ptsync + HAProxy).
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

ОНИКС БУКС Кон-Тики 5: Android 11, E Ink Carta 1300, 7,8″, 1872×1404, 300 ppi.

Предыдущее устройство: PocketBook InkPad 3 (`PB740` / `U740`).
