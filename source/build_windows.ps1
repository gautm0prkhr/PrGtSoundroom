# File: build_windows.ps1
# Purpose: One-click Windows x64 Release builder producing dist/PrGtSoundroom.exe
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot

Write-Host "=== PrGt Soundroom v0.5.0 Windows Builder ===" -ForegroundColor Cyan

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Write-Error "CMake 3.25+ is required. Install from https://cmake.org/download/ or via 'winget install Kitware.CMake'."
}
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    Write-Error "Git is required for FetchContent dependencies. Install via 'winget install Git.Git'."
}

Write-Host "[1/4] Configuring CMake (Visual Studio 17 2022 x64)..." -ForegroundColor Yellow
cmake -B build -G "Visual Studio 17 2022" -A x64 -DPRGT_BUILD_TESTS=ON
if ($LASTEXITCODE) { exit $LASTEXITCODE }

Write-Host "[2/4] Building Release binary..." -ForegroundColor Yellow
cmake --build build --config Release --parallel
if ($LASTEXITCODE) { exit $LASTEXITCODE }

Write-Host "[3/4] Running Catch2 unit tests..." -ForegroundColor Yellow
ctest --test-dir build -C Release --output-on-failure
if ($LASTEXITCODE) { exit $LASTEXITCODE }

Write-Host "[4/4] Packaging dist\PrGtSoundroom.exe..." -ForegroundColor Yellow
New-Item -ItemType Directory -Force -Path dist | Out-Null
Copy-Item "build\Release\PrGtSoundroom.exe" "dist\PrGtSoundroom.exe" -Force
Copy-Item "LICENSE" "dist\LICENSE" -Force
Copy-Item "NOTICE" "dist\NOTICE" -Force
Copy-Item "THIRD_PARTY_NOTICES.md" "dist\THIRD_PARTY_NOTICES.md" -Force

Write-Host "SUCCESS! Launch your app at: dist\PrGtSoundroom.exe" -ForegroundColor Green
