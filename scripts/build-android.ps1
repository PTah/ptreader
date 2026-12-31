#Requires -Version 5.1
<#
.SYNOPSIS
  Собирает ptreader.apk напрямую инструментами Android SDK (aapt2 + javac + d8 + apksigner).

.DESCRIPTION
  Gradle для одного модуля без зависимостей — лишние мегабайты и время, поэтому
  сборка идёт тем же набором утилит, что использует сам Android Studio.
  Требует: Android SDK (platform android-35/36, build-tools), JDK 21 из Android Studio.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File .\scripts\build-android.ps1
#>
[CmdletBinding()]
param(
    [switch]$SkipSign,
    [string]$MinSdk = '26',
    [string]$TargetSdk = '35'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$AppDir = Join-Path $Root 'apps\android\app'
$Out = Join-Path $Root 'build\android'
$Dist = Join-Path $Root 'dist\ptreader-android'

function Find-Sdk {
    $candidates = @(
        $env:ANDROID_HOME,
        $env:ANDROID_SDK_ROOT,
        (Join-Path $env:LOCALAPPDATA 'Android\Sdk'),
        'C:\Android\Sdk'
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-Path (Join-Path $c 'build-tools'))) { return $c }
    }
    throw 'Android SDK не найден (нет build-tools)'
}

function Find-Jdk {
    $candidates = @(
        'C:\Program Files\Android\Android Studio\jbr',
        $env:JAVA_HOME
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-Path (Join-Path $c 'bin\javac.exe'))) { return $c }
    }
    throw 'JDK не найден (нужен javac)'
}

$sdk = Find-Sdk
$jdk = Find-Jdk
# d8.bat и apksigner.bat запускают java из PATH; там может оказаться старый JRE.
$env:JAVA_HOME = $jdk
$env:PATH = (Join-Path $jdk 'bin') + ';' + $env:PATH
$buildTools = Get-ChildItem (Join-Path $sdk 'build-tools') -Directory |
    Sort-Object { [int]($_.Name.Split('.')[0]) } -Descending | Select-Object -First 1
$platform = Get-ChildItem (Join-Path $sdk 'platforms') -Directory |
    Where-Object { $_.Name -match '^android-\d+$' } |
    Sort-Object { [int]($_.Name -replace 'android-', '') } | Select-Object -Last 1

if (-not $buildTools) { throw 'нет build-tools' }
if (-not $platform) { throw 'нет platforms' }

$androidJar = Join-Path $platform.FullName 'android.jar'
$lightLib = Join-Path $Root 'apps\android\third_party\hiddenapibypass-6.1.jar'
if (-not (Test-Path -LiteralPath $lightLib)) { throw "нет $lightLib" }
$aapt2 = Join-Path $buildTools.FullName 'aapt2.exe'
$d8 = Join-Path $buildTools.FullName 'd8.bat'
$zipalign = Join-Path $buildTools.FullName 'zipalign.exe'
$apksigner = Join-Path $buildTools.FullName 'apksigner.bat'
$javac = Join-Path $jdk 'bin\javac.exe'
$keytool = Join-Path $jdk 'bin\keytool.exe'
$jar = Join-Path $jdk 'bin\jar.exe'

Write-Host ("SDK: {0}" -f $sdk) -ForegroundColor Cyan
Write-Host ("build-tools: {0}, platform: {1}" -f $buildTools.Name, $platform.Name) -ForegroundColor Cyan

if (Test-Path $Out) { Remove-Item $Out -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
New-Item -ItemType Directory -Force -Path $Dist | Out-Null

$resDir = Join-Path $AppDir 'src\main\res'
$manifest = Join-Path $AppDir 'src\main\AndroidManifest.xml'
$srcDir = Join-Path $AppDir 'src\main\java'
$resZip = Join-Path $Out 'resources.zip'
$genDir = Join-Path $Out 'gen'
$classesDir = Join-Path $Out 'classes'
$dexDir = Join-Path $Out 'dex'
$unsigned = Join-Path $Out 'app-unsigned.apk'
$aligned = Join-Path $Out 'app-aligned.apk'
$signed = Join-Path $Out 'ptreader.apk'

foreach ($d in @($genDir, $classesDir, $dexDir)) {
    New-Item -ItemType Directory -Force -Path $d | Out-Null
}

# 1. ресурсы
Write-Host 'aapt2 compile...' -ForegroundColor Cyan
$flatDir = Join-Path $Out 'flat'
New-Item -ItemType Directory -Force -Path $flatDir | Out-Null
if (Test-Path $resDir) {
    $resItems = Get-ChildItem $resDir -Recurse -File | ForEach-Object { $_.FullName }
    if ($resItems.Count -gt 0) {
        & $aapt2 compile --dir $resDir -o $flatDir
        if ($LASTEXITCODE -ne 0) { throw 'aapt2 compile failed' }
    }
}

Write-Host 'aapt2 link...' -ForegroundColor Cyan
$flatFiles = @(Get-ChildItem $flatDir -Recurse -File -Filter '*.flat' | ForEach-Object { $_.FullName })
$linkArgs = @(
    'link',
    '-o', $resZip,
    '--manifest', $manifest,
    '-I', $androidJar,
    '--java', $genDir,
    '--min-sdk-version', $MinSdk,
    '--target-sdk-version', $TargetSdk,
    '--auto-add-overlay'
)
if ($flatFiles.Count -gt 0) { $linkArgs += $flatFiles }
& $aapt2 @linkArgs
if ($LASTEXITCODE -ne 0) { throw 'aapt2 link failed' }

# 2. компиляция Java
Write-Host 'javac...' -ForegroundColor Cyan
$sources = @(Get-ChildItem $srcDir -Recurse -File -Filter '*.java' | ForEach-Object { $_.FullName })
$genSources = @()
if (Test-Path $genDir) {
    $genSources = @(Get-ChildItem $genDir -Recurse -File -Filter '*.java' -ErrorAction SilentlyContinue |
        ForEach-Object { $_.FullName })
}
if ($sources.Count -eq 0) { throw 'нет исходников .java' }

$javacArgs = @(
    '--release', '17',
    '-encoding', 'UTF-8',
    '-classpath', "$androidJar;$lightLib",
    '-d', $classesDir,
    '-nowarn'
) + $sources + $genSources
& $javac @javacArgs
if ($LASTEXITCODE -ne 0) { throw 'javac failed' }

# 3. dex
Write-Host 'd8...' -ForegroundColor Cyan
$classFiles = @(Get-ChildItem $classesDir -Recurse -File -Filter '*.class' | ForEach-Object { $_.FullName })
$d8Args = @('--lib', $androidJar, '--min-api', $MinSdk, '--output', $dexDir) + $classFiles + @($lightLib)
& $d8 @d8Args
if ($LASTEXITCODE -ne 0) { throw 'd8 failed' }

# 4. упаковка
Write-Host 'упаковка apk...' -ForegroundColor Cyan
Copy-Item $resZip $unsigned -Force
& $jar uf $unsigned -C $dexDir 'classes.dex'
if ($LASTEXITCODE -ne 0) { throw 'jar uf failed' }

& $zipalign -f 4 $unsigned $aligned
if ($LASTEXITCODE -ne 0) { throw 'zipalign failed' }

# 5. подпись
if (-not $SkipSign) {
    $keystore = Join-Path $Root 'local\ptreader-release.jks'
    $storePass = 'ptreader-local'
    if (-not (Test-Path $keystore)) {
        New-Item -ItemType Directory -Force -Path (Split-Path $keystore) | Out-Null
        Write-Host 'создаю локальный ключ подписи...' -ForegroundColor Cyan
        & $keytool -genkeypair -v -keystore $keystore -alias ptreader -keyalg RSA `
            -keysize 2048 -validity 10000 -storepass $storePass -keypass $storePass `
            -dname 'CN=ptreader, O=jdoe, C=RU'
        if ($LASTEXITCODE -ne 0) { throw 'keytool failed' }
    }
    & $apksigner sign --ks $keystore --ks-key-alias ptreader `
        --ks-pass "pass:$storePass" --key-pass "pass:$storePass" `
        --out $signed $aligned
    if ($LASTEXITCODE -ne 0) { throw 'apksigner failed' }
    & $apksigner verify --print-certs $signed | Select-Object -First 3
} else {
    Copy-Item $aligned $signed -Force
}

Copy-Item $signed (Join-Path $Dist 'ptreader.apk') -Force
Get-Item $signed | Format-List FullName, Length
Write-Host ("APK OK: {0}" -f (Join-Path $Dist 'ptreader.apk')) -ForegroundColor Green
