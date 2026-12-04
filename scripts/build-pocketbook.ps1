#Requires -Version 5.1
<#
.SYNOPSIS
  Build ptreader.app for PocketBook B288 via WSL (Bootlin gcc + inkview 608).
#>
[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

$installSh = '/mnt/c/Users/papat/Projects/ptreader/scripts/wsl-install-arm-toolchain.sh'
$buildSh = '/mnt/c/Users/papat/Projects/ptreader/scripts/wsl-build-pocketbook.sh'

# Ensure LF scripts are executable enough for bash
foreach ($rel in @('scripts\wsl-install-arm-toolchain.sh', 'scripts\wsl-build-pocketbook.sh')) {
    $p = Join-Path $Root $rel
    $t = [IO.File]::ReadAllText($p) -replace "`r`n", "`n" -replace "`r", "`n"
    [IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding $false))
}

Write-Host 'Ensuring Bootlin ARM toolchain in WSL...' -ForegroundColor Cyan
wsl -e bash $installSh
if ($LASTEXITCODE -ne 0) { throw "toolchain install failed: $LASTEXITCODE" }

Write-Host 'Cross-compiling ptreader.app...' -ForegroundColor Cyan
wsl -e bash $buildSh
if ($LASTEXITCODE -ne 0) { throw "pb build failed: $LASTEXITCODE" }

$app = Join-Path $Root 'build\ptreader.app'
if (-not (Test-Path $app)) { throw "missing $app" }
Get-Item $app | Format-List FullName, Length
Write-Host 'OK — copy dist\ptreader-pb\ptreader.app to /mnt/ext1/applications/' -ForegroundColor Green
