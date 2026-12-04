# Сборка ptreader для PocketBook (PB740 / B288 / FW 6.8+)

## Установка toolchain

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\Install-PocketBookSdk.ps1
```

| Компонент | Путь | Роль |
|-----------|------|------|
| koreader inkview 608 | `%USERPROFILE%\Tools\pocketbook-inkview\608` | `inkview.h` + `libinkview.so` |
| Bootlin armv7hf gcc | WSL `~/Tools/armv7-eabihf--glibc--stable-2024.02-1` | cross-compile `.app` |
| Official SDK-B288 6.8 | `Tools\pocketbook\SDK-B288-6.8` (опц., ~1.2 GB) | полный `arm-obreey-linux-gnueabi` |

```bash
# в WSL: лёгкий gcc (достаточно для сборки)
bash /mnt/c/Users/papat/Projects/ptreader/scripts/wsl-install-arm-toolchain.sh
```

## Сборка `.app`

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\build-pocketbook.ps1
# или напрямую:
wsl -e bash /mnt/c/Users/papat/Projects/ptreader/scripts/wsl-build-pocketbook.sh
# → build/ptreader.app  и  dist/ptreader-pb/
```

На устройство: `/mnt/ext1/applications/ptreader.app`, книги `/mnt/ext1/Books`.

## Host без SDK

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\build-windows.ps1
.\build\ptreader-pb-host.exe
```

## Windows portable

`dist\ptreader-win\ptreader-win.exe` — `/MT`, без VC++ Redistributable (только USER32/GDI32/COMCTL32/WS2_32/KERNEL32).
