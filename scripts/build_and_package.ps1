#Requires -Version 5.1
Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
Push-Location $Root

Write-Host "=== [1/4] Configuring PrGt Soundroom v3.0.0 Studio Apex Edition ===" -ForegroundColor Cyan
cmake -B build -G "Visual Studio 17 2022" -A x64 -DPRGT_BUILD_UI=ON -DPRGT_BUILD_TESTS=ON

Write-Host "=== [2/4] Building Release x64 Binaries (with Embedded App Icon) ===" -ForegroundColor Cyan
cmake --build build --config Release --parallel

Write-Host "=== [3/4] Running Catch2 Automated Test Suite ===" -ForegroundColor Cyan
ctest --test-dir build -C Release --output-on-failure

Write-Host "=== [4/4] Packaging Windows Installer ===" -ForegroundColor Cyan
$iscc = @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
    "${env:LOCALAPPDATA}\Programs\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1

if ($iscc) {
    Write-Host "Found Inno Setup 6 at $iscc - building PrGtSoundroom-Setup-3.0.0.exe..." -ForegroundColor Green
    & $iscc "installer\PrGtSoundroom.iss"
    Write-Host "Installer ready in: $Root\dist\PrGtSoundroom-Setup-3.0.0.exe" -ForegroundColor Green
} else {
    Write-Host "Inno Setup 6 not found. Falling back to CPack (NSIS / ZIP)..." -ForegroundColor Yellow
    New-Item -ItemType Directory -Force -Path "$Root\dist" | Out-Null
    Push-Location build
    cpack -C Release -G ZIP -B "$Root\dist"
    if (Get-Command makensis -ErrorAction SilentlyContinue) {
        cpack -C Release -G NSIS -B "$Root\dist"
    }
    Pop-Location
    Write-Host "Package ready in: $Root\dist\" -ForegroundColor Green
}

Pop-Location
