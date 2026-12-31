#Requires -Version 5.1
<#
.SYNOPSIS
  Build portable Windows GUI + host smoke + PocketBook host stub.
  MSVC uses /MT (static CRT) so the EXE runs without VC++ redistributable.
#>
[CmdletBinding()]
param(
    [switch]$SkipGui,
    [switch]$SkipDist
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root
New-Item -ItemType Directory -Force -Path (Join-Path $Root 'build') | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $Root 'Books') | Out-Null

$sample = Join-Path $Root 'tests\fixtures\sample.fb2'
$booksSample = Join-Path $Root 'Books\sample.fb2'
if ((Test-Path -LiteralPath $sample) -and -not (Test-Path -LiteralPath $booksSample)) {
    Copy-Item -LiteralPath $sample -Destination $booksSample -Force
}

function Find-CCompiler {
    $vcvars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path -LiteralPath $vcvars) { return @{ Kind = 'msvc'; Path = $vcvars } }
    $gcc = Get-Command gcc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if ($gcc) { return @{ Kind = 'gcc'; Path = $gcc } }
    $tcc = Get-Item "$env:USERPROFILE\Tools\tcc\tcc\tcc.exe" -ErrorAction SilentlyContinue
    if ($tcc) { return @{ Kind = 'tcc'; Path = $tcc.FullName } }
    throw 'No C compiler (MSVC/gcc/tcc)'
}

$core = @(
    'src\authors\pt_author.c',
    'src\reader\pt_gestures.c',
    'src\reader\pt_pager.c',
    'src\sync\pt_progress.c',
    'src\sync\pt_docid.c',
    'src\sync\pt_http.c',
    'src\sync\pt_sync_client.c',
    'src\fs\pt_fs.c',
    'src\formats\pt_fb2_meta.c',
    'src\formats\pt_fb2_text.c',
    'src\formats\pt_cover.c',
    'src\formats\pt_codec.c',
    'src\formats\pt_zip.c',
    'src\formats\pt_book.c',
    'src\reader\pt_layout.c',
    'src\library\pt_library.c',
    'src\config\pt_settings.c',
    'src\update\pt_update.c'
) | ForEach-Object { Join-Path $Root $_ }

$inc = Join-Path $Root 'include'
$cc = Find-CCompiler
Write-Host ("Compiler: {0} ({1})" -f $cc.Kind, $cc.Path) -ForegroundColor Cyan

function Build-One {
    param(
        [string]$OutName,
        [string[]]$ExtraSrc,
        [string[]]$Defines,
        [string[]]$Libs,
        [switch]$WindowsSubsystem
    )
    $out = Join-Path $Root "build\$OutName"
    $srcs = @($ExtraSrc) + $core
    $defs = @('/DPT_HOST=1', '/D_CRT_SECURE_NO_WARNINGS') + $Defines
    if ($cc.Kind -eq 'msvc') {
        $srcList = ($srcs -join ' ')
        $defList = ($defs -join ' ')
        $libList = ($Libs | ForEach-Object { $_ }) -join ' '
        $sub = if ($WindowsSubsystem) { '/SUBSYSTEM:WINDOWS' } else { '/SUBSYSTEM:CONSOLE' }
        $resArg = ''
        if ($WindowsSubsystem) {
            $rcFile = Join-Path $Root 'apps\windows\ptreader.rc'
            $resFile = Join-Path $Root 'build\ptreader.res'
            $rcCmd = "`"$($cc.Path)`" >nul && cd /d `"$(Join-Path $Root 'apps\windows')`" && rc /nologo /fo `"$resFile`" ptreader.rc"
            $rcOut = cmd /c $rcCmd 2>&1
            $rcOut | ForEach-Object { Write-Host $_ }
            if ($LASTEXITCODE -ne 0) { throw "MSVC resource build failed: $OutName" }
            $resArg = "`"$resFile`""
        }
        # /MT = static CRT: no vcruntime/msvcp DLLs on target PCs
        $cmd = "`"$($cc.Path)`" >nul && cl /nologo /W3 /O2 /utf-8 /MT $defList /I`"$inc`" /Fe`"$out`" $srcList $resArg /link /nologo $sub $libList"
        $clOut = cmd /c $cmd 2>&1
        $clOut | ForEach-Object { Write-Host $_ }
        if ($LASTEXITCODE -ne 0) { throw "MSVC build failed: $OutName" }
    } elseif ($cc.Kind -eq 'tcc') {
        $args = @('-std=c11', '-Wall', '-O2', '-DPT_HOST=1', '-DPT_SYNC_NOSOCKET', "-I$inc", '-o', $out) + $srcs
        foreach ($d in $Defines) {
            if ($d -match '^/D(.+)$') { $args = @("-D$($Matches[1])") + $args }
        }
        if ($WindowsSubsystem) {
            Write-Warning "tcc: skip GUI $OutName (use MSVC/gcc)"
            return $null
        }
        & $cc.Path @args
        if ($LASTEXITCODE -ne 0) { throw "tcc build failed: $OutName" }
    } else {
        # MinGW: prefer static libgcc/libstdc++ where applicable
        $args = @('-std=c11', '-Wall', '-O2', '-DPT_HOST=1', '-static', "-I$inc", '-o', $out) + $srcs
        foreach ($d in $Defines) {
            if ($d -match '^/D(.+)$') { $args = @("-D$($Matches[1])") + $args }
        }
        if ($WindowsSubsystem) {
            $args += @('-mwindows', '-luser32', '-lgdi32', '-lcomctl32', '-lws2_32')
        } else {
            $args += @('-lws2_32')
        }
        if ($WindowsSubsystem) {
            $windres = Get-Command windres -ErrorAction SilentlyContinue
            if (-not $windres) { throw 'windres not found; needed to embed the Windows icon' }
            $resObj = Join-Path $Root 'build\ptreader_res.o'
            & $windres.Source @('-I', (Join-Path $Root 'apps\windows'), (Join-Path $Root 'apps\windows\ptreader.rc'), '-O', 'coff', '-o', $resObj)
            if ($LASTEXITCODE -ne 0) { throw "windres failed: $OutName" }
            $args += $resObj
        }
        & $cc.Path @args
        if ($LASTEXITCODE -ne 0) { throw "gcc build failed: $OutName" }
    }
    Write-Host "OK $out" -ForegroundColor Green
    , $out
}

function Test-PortablePe {
    param([string]$ExePath)
    if ($cc.Kind -ne 'msvc') { return }
    $vcvars = $cc.Path
    $cmd = "`"$vcvars`" >nul && dumpbin /dependents `"$ExePath`""
    $out = cmd /c $cmd 2>&1 | Out-String
    Write-Host $out
    $bad = @('VCRUNTIME', 'MSVCP', 'MSVCR', 'api-ms-win-crt')
    foreach ($b in $bad) {
        if ($out -match $b) {
            # ucrtbase via api-ms-win-crt is OK on Win10+; VCRUNTIME140 is not OK for /MT portable
            if ($b -eq 'api-ms-win-crt') { continue }
            throw "Non-portable dependency ($b) in $ExePath — expected /MT static CRT"
        }
    }
}

$hostOut = Build-One -OutName 'ptreader-host.exe' -ExtraSrc @(Join-Path $Root 'src\main.c') -Libs @('ws2_32.lib', 'winhttp.lib', 'shell32.lib')

& $hostOut
if ($LASTEXITCODE -ne 0) { throw 'host smoke failed' }

$pbOut = Build-One -OutName 'ptreader-pb-host.exe' -ExtraSrc @(Join-Path $Root 'apps\pocketbook\ptreader_pb.c') -Libs @('ws2_32.lib', 'winhttp.lib', 'shell32.lib')
& $pbOut
if ($LASTEXITCODE -ne 0) { throw 'pb host stub failed' }

$winOut = $null
if (-not $SkipGui) {
    $winOut = Build-One -OutName 'ptreader-win.exe' `
        -ExtraSrc @(Join-Path $Root 'apps\windows\ptreader_win.c') `
        -Defines @('/DUNICODE', '/D_UNICODE') `
        -Libs @('user32.lib', 'gdi32.lib', 'comctl32.lib', 'ws2_32.lib', 'winhttp.lib', 'shell32.lib', 'ole32.lib') `
        -WindowsSubsystem
    if ($winOut) { Test-PortablePe -ExePath $winOut }
}

if (-not $SkipDist -and $winOut) {
    $dist = Join-Path $Root 'dist\ptreader-win'
    New-Item -ItemType Directory -Force -Path $dist | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $dist 'Books') | Out-Null
    Copy-Item -Force $winOut (Join-Path $dist 'ptreader-win.exe')
    Copy-Item -Force (Join-Path $Root 'ptreader.conf.example') (Join-Path $dist 'ptreader.conf.example')
    if (Test-Path $booksSample) {
        Copy-Item -Force $booksSample (Join-Path $dist 'Books\sample.fb2')
    }
    Set-Content -Path (Join-Path $dist 'README.txt') -Encoding UTF8 -Value @(
        'ptreader for Windows (portable)'
        '1. Put FB2, .fb2.zip and EPUB files into Books\'
        '2. Optional: copy ptreader.conf.example to ptreader.conf'
        '3. Run ptreader-win.exe; sync login and token are in Settings'
        '4. The app checks GitHub releases and can update itself from Settings'
        'No extra runtimes required (static CRT). Uses only OS DLLs (user32/gdi32/ws2_32/...).'
    )
    $ver = (Get-Content -LiteralPath (Join-Path $Root 'VERSION') -Raw).Trim()
    $zip = Join-Path $Root "dist\ptreader-win-$ver.zip"
    $sha = Join-Path $Root "dist\ptreader-win-$ver.zip.sha256"
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
    Compress-Archive -Path (Join-Path $dist '*') -DestinationPath $zip -Force
    $hash = (Get-FileHash -LiteralPath (Join-Path $dist 'ptreader-win.exe') -Algorithm SHA256).Hash.ToLowerInvariant()
    $utf8 = New-Object System.Text.UTF8Encoding $false
    [System.IO.File]::WriteAllText($sha, "$hash  ptreader-win.exe`n", $utf8)
    Write-Host "DIST OK: $dist" -ForegroundColor Green
    Write-Host "ZIP  OK: $zip" -ForegroundColor Green
    Write-Host "SHA  OK: $sha" -ForegroundColor Green
}

Write-Host 'BUILD OK' -ForegroundColor Green
Write-Host 'GUI: build\ptreader-win.exe  (Books\ for FB2)'
Write-Host 'Portable dist: dist\ptreader-win\'
Write-Host 'PB stub host: build\ptreader-pb-host.exe'
