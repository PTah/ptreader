#Requires -Version 5.1
<#
.SYNOPSIS
  Скачивает и распаковывает системный образ Android для эмулятора.

.DESCRIPTION
  sdkmanager в этом SDK устарел и падает, пытаясь скачать новый CLI, поэтому
  образ берётся напрямую из репозитория Google по URL из sys-img2-3.xml.
  Загрузка идёт с докачкой: при обрыве повтор продолжает с места разрыва.
#>
[CmdletBinding()]
param(
    [string]$Api = '35',
    [string]$Variant = 'google_apis',
    [string]$Abi = 'x86_64'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk'
$pkgPath = "system-images;android-$Api;$Variant;$Abi"
$target = Join-Path $sdk ($pkgPath -replace ';', '\')
$zipDir = Join-Path $sdk '_downloads'
$zip = Join-Path $zipDir "sysimg-$Api-$Variant-$Abi.zip"

if (Test-Path (Join-Path $target 'x86_64\system.img')) {
    Write-Host "образ уже установлен: $target" -ForegroundColor Green
    exit 0
}

Write-Host 'получаю список образов...' -ForegroundColor Cyan
$indexUrl = "https://dl.google.com/android/repository/sys-img/$Variant/sys-img2-3.xml"
$xml = (Invoke-WebRequest -Uri $indexUrl -UseBasicParsing -TimeoutSec 30).Content

$block = ($xml -split '<remotePackage') |
    Where-Object { $_ -match [regex]::Escape($pkgPath) } |
    Select-Object -First 1
if (-not $block) { throw "образ $pkgPath не найден в репозитории" }

$archive = ($block -split '<archive>')[1]
$urlPart = ([regex]::Match($archive, '<url>([^<]+)</url>')).Groups[1].Value
$sizePart = ([regex]::Match($archive, '<size>(\d+)</size>')).Groups[1].Value
if (-not $urlPart) { throw 'не удалось найти URL образа' }

$url = "https://dl.google.com/android/repository/sys-img/$Variant/$urlPart"
Write-Host ("скачиваю {0} ({1:N0} МБ)" -f $url, ([int64]$sizePart / 1MB)) -ForegroundColor Cyan

New-Item -ItemType Directory -Force -Path $zipDir | Out-Null
$expected = [int64]$sizePart

for ($attempt = 1; $attempt -le 8; $attempt++) {
    $have = 0
    if (Test-Path $zip) { $have = (Get-Item $zip).Length }
    if ($have -ge $expected) { break }
    Write-Host ("попытка {0}: уже {1:N0} МБ из {2:N0} МБ" -f $attempt, ($have / 1MB), ($expected / 1MB)) -ForegroundColor DarkGray
    try {
        # curl.exe поддерживает докачку, в отличие от Invoke-WebRequest
        & curl.exe -L --fail --retry 5 --retry-delay 3 -C - -o $zip $url
    } catch {
        Start-Sleep -Seconds 3
    }
}

$final = (Get-Item $zip).Length
if ($final -lt $expected) {
    throw ("загрузка не завершена: {0:N0} из {1:N0} байт" -f $final, $expected)
}

Write-Host 'распаковываю...' -ForegroundColor Cyan
$tmp = Join-Path $zipDir 'unpack'
if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
Expand-Archive -LiteralPath $zip -DestinationPath $tmp -Force

# внутри архива каталог x86_64 (иногда с вложенностью) — переносим в target
$img = Get-ChildItem $tmp -Recurse -Filter 'system.img' -File | Select-Object -First 1
if (-not $img) { throw 'в архиве нет system.img' }
$srcDir = $img.Directory.FullName
New-Item -ItemType Directory -Force -Path $target | Out-Null
Copy-Item (Join-Path $srcDir '*') $target -Recurse -Force

# package.xml нужен эмулятору, чтобы понимать, что образ установлен
$packageXml = @"
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<ns2:repository xmlns:ns2="http://schemas.android.com/repository/android/common/02" xmlns:ns3="http://schemas.android.com/repository/android/sys-img/google_apis/02" xmlns:ns4="http://schemas.android.com/repository/android/generic/02">
  <localPackage path="$pkgPath" obsolete="false">
    <type-details xsi:type="ns3:sysImgDetailsType" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
      <api-level>$Api</api-level>
      <tag><id>$Variant</id><display>Google APIs</display></tag>
      <abi>$Abi</abi>
    </type-details>
    <revision><major>0</major></revision>
    <display-name>Android $Api Google APIs $Abi</display-name>
  </localPackage>
</ns2:repository>
"@
[IO.File]::WriteAllText((Join-Path $target 'package.xml'), $packageXml,
    (New-Object System.Text.UTF8Encoding $false))

Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
Write-Host "образ установлен: $target" -ForegroundColor Green
Get-ChildItem $target -File | Select-Object Name, @{n = 'MB'; e = { [math]::Round($_.Length / 1MB, 1) } }
