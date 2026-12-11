#Requires -Version 5.1
Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Invoke-Checked($program, [string[]]$arguments) {
    & $program @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$program failed with exit code $LASTEXITCODE"
    }
}

Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    Invoke-Checked cmake @('-S', '.', '-B', 'build', '-G', 'Visual Studio 17 2022', '-A', 'x64', '-DPRGT_BUILD_UI=ON', '-DPRGT_BUILD_TESTS=ON')
    Invoke-Checked cmake @('--build', 'build', '--config', 'Release', '--parallel')
    Invoke-Checked ctest @('--test-dir', 'build', '-C', 'Release', '--output-on-failure')

    $iscc = @(
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
    ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if ($iscc) {
        Invoke-Checked $iscc @('installer\PrGtSoundroom.iss')
    } else {
        Invoke-Checked cpack @('--config', 'build/CPackConfig.cmake', '-C', 'Release', '-G', 'ZIP', '-B', 'dist')
        if (Get-Command makensis -ErrorAction SilentlyContinue) {
            Invoke-Checked cpack @('--config', 'build/CPackConfig.cmake', '-C', 'Release', '-G', 'NSIS', '-B', 'dist')
        }
    }
    Write-Host "Package ready in dist"
} finally {
    Pop-Location
}
