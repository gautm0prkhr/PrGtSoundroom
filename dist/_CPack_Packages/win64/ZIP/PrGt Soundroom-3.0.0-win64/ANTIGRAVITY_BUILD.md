# Antigravity Build & Installer Instructions — PrGt Soundroom v2.0.0 Ultimate Edition

Hand this repository directly to **Antigravity** on Windows 10/11 (Visual Studio 2022 C++ Build Tools + CMake 3.22+).

## Automated One-Command Build, Test & Installer
```powershell
powershell -ExecutionPolicy Bypass -File scripts\build_and_package.ps1
```

## Manual Steps (for Antigravity Agent)
1. **Configure** (auto-fetches Dear ImGui v1.91.6 & Catch2 v3.7.1; zero external SDKs needed for VST3, ASIO, or WinMM MIDI):
   ```powershell
   cmake -B build -G "Visual Studio 17 2022" -A x64 -DPRGT_BUILD_UI=ON -DPRGT_BUILD_TESTS=ON
   ```
2. **Build Release**:
   ```powershell
   cmake --build build --config Release --parallel
   ```
3. **Run Automated Tests**:
   ```powershell
   ctest --test-dir build -C Release --output-on-failure
   ```
4. **Generate Windows Installer**:
   - **Preferred (Inno Setup 6)**:
     ```powershell
     "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\PrGtSoundroom.iss
     ```
     Output: `dist\PrGtSoundroom-Setup-2.0.0.exe` (with `.prgt` association, Start Menu, Desktop icon, and uninstaller).
   - **Fallback (CPack NSIS / Portable ZIP)**:
     ```powershell
     cd build
     cpack -C Release -G NSIS -B ..\dist
     cpack -C Release -G ZIP  -B ..\dist
     ```
