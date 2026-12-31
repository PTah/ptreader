#Requires -Version 5.1
<#
.SYNOPSIS
  Host build + unit/integration tests for ptreader (Windows).
#>
[CmdletBinding()]
param(
    [switch]$SkipC,
    [switch]$SkipSync,
    [switch]$SkipApps
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

function Find-CCompiler {
    $vcvars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path -LiteralPath $vcvars) { return @{ Kind = 'msvc'; Path = $vcvars } }
    $gccCandidates = @(
        (Get-Command gcc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source),
        "$env:LocalAppData\Microsoft\WinGet\Packages\*\mingw64\bin\gcc.exe",
        "$env:USERPROFILE\Tools\llvm-mingw\*\bin\gcc.exe",
        'C:\mingw64\bin\gcc.exe',
        'C:\winlibs\mingw64\bin\gcc.exe',
        'C:\Program Files\mingw64\bin\gcc.exe'
    )
    foreach ($c in $gccCandidates) {
        if (-not $c) { continue }
        if ($c -match '[\*\?]') {
            $hit = Get-Item $c -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($hit) { return @{ Kind = 'gcc'; Path = $hit.FullName } }
        } elseif (Test-Path -LiteralPath $c) {
            return @{ Kind = 'gcc'; Path = (Resolve-Path -LiteralPath $c).Path }
        }
    }
    $tcc = Get-Item "$env:USERPROFILE\Tools\tcc\tcc\tcc.exe" -ErrorAction SilentlyContinue
    if ($tcc) { return @{ Kind = 'tcc'; Path = $tcc.FullName } }
    return $null
}

$coreSrcs = @(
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
)

Write-Host '=== Python unit tests ===' -ForegroundColor Cyan
python tests/test_author.py
python tests/test_gestures_progress.py
python tests/test_settings_paths.py
python tests/test_fb2_authors.py
python tests/test_layout.py
python tests/test_reader_window.py
python tests/test_home_last.py
python tests/test_win_buttons.py
python tests/test_win_settings_bug.py
python tests/test_android_logic.py
python tests/test_epub_logic.py

if (-not $SkipC) {
    $cc = Find-CCompiler
    if (-not $cc) {
        Write-Warning 'No C compiler (gcc/tcc/MSVC). Skip C smoke.'
    } else {
        Write-Host ("=== C smoke ({0}: {1}) ===" -f $cc.Kind, $cc.Path) -ForegroundColor Cyan
        New-Item -ItemType Directory -Force -Path (Join-Path $Root 'build') | Out-Null
        New-Item -ItemType Directory -Force -Path (Join-Path $Root 'build\Books') | Out-Null
        Copy-Item -Force (Join-Path $Root 'tests\fixtures\sample.fb2') (Join-Path $Root 'build\Books\sample.fb2') -ErrorAction SilentlyContinue
        $out = Join-Path $Root 'build\ptreader-host.exe'
        $inc = Join-Path $Root 'include'
        $srcs = @('src\main.c') + $coreSrcs | ForEach-Object { Join-Path $Root $_ }
        if ($cc.Kind -eq 'msvc') {
            $srcList = ($srcs -join ' ')
            cmd /c "`"$($cc.Path)`" >nul && cl /nologo /W3 /O2 /utf-8 /DPT_HOST=1 /D_CRT_SECURE_NO_WARNINGS /I`"$inc`" /Fe`"$out`" $srcList /link /nologo ws2_32.lib winhttp.lib shell32.lib"
        } elseif ($cc.Kind -eq 'tcc') {
            & $cc.Path -std=c11 -Wall -O2 -DPT_HOST=1 -DPT_SYNC_NOSOCKET "-I$inc" -o $out @srcs
        } else {
            & $cc.Path -std=c11 -Wall -O2 -DPT_HOST=1 "-I$inc" -o $out @srcs -lws2_32 -lwinhttp -lshell32
        }
        if ($LASTEXITCODE -ne 0) { throw "C build failed: $LASTEXITCODE" }
        & $out
        if ($LASTEXITCODE -ne 0) { throw "C smoke failed: $LASTEXITCODE" }

        if (-not $SkipApps) {
            Write-Host '=== PocketBook host stub ===' -ForegroundColor Cyan
            $pb = Join-Path $Root 'build\ptreader-pb-host.exe'
            $pbSrcs = @('apps\pocketbook\ptreader_pb.c') + $coreSrcs | ForEach-Object { Join-Path $Root $_ }
            if ($cc.Kind -eq 'msvc') {
                $srcList = ($pbSrcs -join ' ')
                cmd /c "`"$($cc.Path)`" >nul && cl /nologo /W3 /O2 /utf-8 /DPT_HOST=1 /D_CRT_SECURE_NO_WARNINGS /I`"$inc`" /Fe`"$pb`" $srcList /link /nologo ws2_32.lib winhttp.lib shell32.lib"
            } elseif ($cc.Kind -eq 'tcc') {
                & $cc.Path -std=c11 -Wall -O2 -DPT_HOST=1 -DPT_SYNC_NOSOCKET "-I$inc" -o $pb @pbSrcs
            } else {
                & $cc.Path -std=c11 -Wall -O2 -DPT_HOST=1 "-I$inc" -o $pb @pbSrcs -lws2_32 -lwinhttp -lshell32
            }
            if ($LASTEXITCODE -ne 0) { throw "PB host build failed" }
            & $pb
            if ($LASTEXITCODE -ne 0) { throw "PB host stub failed" }

            Write-Host '=== Windows GUI ===' -ForegroundColor Cyan
            $win = Join-Path $Root 'build\ptreader-win.exe'
            $winSrcs = @('apps\windows\ptreader_win.c') + $coreSrcs | ForEach-Object { Join-Path $Root $_ }
            if ($cc.Kind -eq 'msvc') {
                $srcList = ($winSrcs -join ' ')
                cmd /c "`"$($cc.Path)`" >nul && cl /nologo /W3 /O2 /utf-8 /MT /DPT_HOST=1 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /I`"$inc`" /Fe`"$win`" $srcList /link /nologo /SUBSYSTEM:WINDOWS user32.lib gdi32.lib comctl32.lib ws2_32.lib winhttp.lib shell32.lib ole32.lib oleaut32.lib uuid.lib"
            } elseif ($cc.Kind -ne 'tcc') {
                & $cc.Path -std=c11 -Wall -O2 -DPT_HOST=1 -DUNICODE -D_UNICODE "-I$inc" -o $win @winSrcs -mwindows -luser32 -lgdi32 -lcomctl32 -lws2_32 -lwinhttp -lshell32 -lole32 -loleaut32 -luuid
            }
            if ($cc.Kind -ne 'tcc') {
                if ($LASTEXITCODE -ne 0) { throw "Windows GUI build failed" }
                python tests/test_book_formats.py
                if ($LASTEXITCODE -ne 0) { throw "book formats test failed" }
                python tests/test_win_sync_settings.py
                if ($LASTEXITCODE -ne 0) { throw "windows sync settings test failed" }
            }
        }
    }
}

if (-not $SkipSync) {
    Write-Host '=== ptsync integration ===' -ForegroundColor Cyan
    python tests/test_ptsync_integration.py
    python tests/test_ptsync_books.py
}

Write-Host 'ALL HOST TESTS OK' -ForegroundColor Green
