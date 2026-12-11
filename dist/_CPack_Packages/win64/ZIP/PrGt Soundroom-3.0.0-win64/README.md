# PrGt Soundroom v3.0.0 — Studio Apex Edition

Native Windows C++20 Digital Audio Workstation built with Win32, DirectX 11, Dear ImGui, WASAPI Exclusive/Shared, ASIO, WinMM MIDI, Binary VST3 Hosting, and Catch2.

## Highlights
- **Custom Studio Icon**: Multi-resolution Obsidian/Amber/Cyan icon embedded in `PrGtSoundroom.exe`, taskbar, `.prgt` files, and the Windows installer (`assets/prgt_soundroom.ico`).
- **15 Native PrGt Instruments**: Sampler (+ WAV loader), 3xOsc, Flex, Bassline, Sytrus Engine, Keys, Harmor, SliceX, Sakura, Sawer, Morphine, FPC (16-pad drum machine), Granulizer, **Kepler**, **Ogun**.
- **25 Native PrGt DSP Effects**: Parametric EQ 2, Limiter, Reverb 2, Delay 3, Soft Clipper, WaveShaper, Chorus, Love Filter, Gross Time, Maximus, Soundgoodizer, Vocodex, Pitcher, Transient Processor, Convolver, Stereo Shaper, Phaser, Flanger, Bitcrusher, Frequency Shifter, **LuxeVerb**, **Pressure**, **Emphasizer**, **Effector**, **PitchHiker**.
- **2026-Class Studio Workflow**: `PrGt Copilot` offline natural-language assistant, `PrGt Audio Logger` 60-second retrospective Master capture, `PrGt Stem Splitter` 4-stem separator, `PrGt Loop Starter` (7 genres), Voice-Led Chord Generator, `PrGt Edison`, `PrGt Wave Candy` (FFT/LUFS/Vectorscope), Executable `Signal Loom` DAG, Binary VST3 COM Host (`IPlugView` + `IBStream`), Sidechain Ducking, SMF `.mid` I/O, MIDI Learn, and 24-bit Multi-Stem Export.
- Project notes and the UI mockup are in [docs](docs/).

## Build on Windows

Install Visual Studio 2022 or its Build Tools with Desktop development with C++, a Windows SDK, and CMake 3.22 or newer. From PowerShell at the repository root, run:

```powershell
.\scripts\build_and_package.ps1
```

The script builds the x64 Release application, runs the Catch2 suite, and writes packages to `dist/`. With Inno Setup 6 installed it produces a setup executable. Otherwise it produces a ZIP and, when NSIS is available, an NSIS installer. The Windows build workflow makes these packages available as a downloadable artifact on successful runs.

CMake downloads checksum-verified ImGui v1.91.6 and Catch2 v3.7.1 sources on first configuration. For an offline build with those sources already extracted, first run:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DFETCHCONTENT_SOURCE_DIR_IMGUI=C:/deps/imgui -DFETCHCONTENT_SOURCE_DIR_CATCH2=C:/deps/Catch2
```

Use the actual source directories on your machine, then run the packaging script above.
