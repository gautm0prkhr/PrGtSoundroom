# PrGt Soundroom (v0.5.0)

**PrGt Soundroom** is a Windows-native, open-source Digital Audio Workstation written in C++20 with a lock-free real-time audio engine, hardware-accelerated DirectX 11 / Dear ImGui interface, VST3 + PrGt Native DSP hosting, modular Signal Loom FX routing, and full `.prgt` / `.wav` persistence.

## Features Included (v0.1 – v0.5 Complete)
- **Core Audio & MIDI (`prgt_engine`):**
  - Windows WASAPI Shared & **WASAPI Exclusive** low-latency playback (MMCSS `Pro Audio`)
  - **WASAPI Audio Input Capture** for live recording directly into Stage Timeline lanes
  - **Windows ASIO Driver Bridge** (registry discovery + COM driver loader)
  - Lock-free SPSC ring buffers, sample-accurate PPQ transport with loop splitting, WinMM MIDI input
  - Built-in zero-dependency **RIFF/WAVE (`.wav`)** 16-bit/24-bit/32-bit float reader & writer
- **Mixer & Modular DSP (`prgt_mixer`):**
  - 65-strip Console Deck (Master + 64 Strips) with cycle-checked DAG routing, sends & Sidechain Key Feeds
  - Per-strip 3-band parametric biquad EQ, external-key sidechain compressor, stereo width, live VU meters
  - **Signal Loom (v0.5):** Modular node-based effects router (Input -> Filter/Drive/Delay/Gain/Parallel Mix -> Output)
- **Plugin Host (`prgt_host`):**
  - Built-in **PrGt SubSynth** (8-voice polyphonic), **PrGt PulseDrum** (procedural Kick/Snare/Hat/Clap), and **PrGt Sampler** (v0.2 polyphonic `.wav` sampler with pitch-shifting, ADSR & lock-free sample swap)
  - **Windows VST3 COM Host (v0.3):** Directory scanner, `IComponent`/`IAudioProcessor`, `IEditController` parameter automation, `IBStream` binary preset serialization, and floating Win32 `HWND` `IPlugView` plugin editor windows
- **Sequencer, Snapshots & Persistence (`prgt_sequencer`):**
  - **Lock-Free 4-Slot Audio Snapshot Swapping (v0.4):** Wait-free audio rendering with zero mutex blocking or dropped audio blocks during UI edits
  - Motifs (Pulse Grid + Note Canvas), Stage Timeline (Motif Clips, Modulation Curve Clips, Audio Clips)
  - **`.prgt` JSON Project Save/Load** & **Offline `.wav` Master/Stem Export (v0.2)**
  - Unlimited Undo/Redo (`Ctrl+Z` / `Ctrl+Y`)

## Building `PrGtSoundroom.exe` on Windows (One-Click)

### Prerequisites
- Windows 10/11 (x64)
- Visual Studio 2022 (or Build Tools) with **Desktop development with C++** + Windows 10/11 SDK
- CMake 3.25+ and Git

### Option A: Local One-Click Build
Double-click **`build_windows.bat`** (or run `.\build_windows.ps1` in PowerShell).
The compiled app will be placed at:
```text
dist\PrGtSoundroom.exe
```

### Option B: Cloud Build via GitHub Actions (No Local Compiler Needed)
Push this repository to GitHub (private or public). The included `.github/workflows/windows-ci.yml` automatically builds **`PrGtSoundroom.exe`** on `windows-2022`, runs all unit tests, and attaches **`PrGtSoundroom-win64.zip`** as a downloadable build artifact in the **Actions** tab.

### Option C: Build a Windows Installer (`Setup.exe`)
After running `build_windows.bat`, compile `installer/PrGtSoundroom.iss` with [Inno Setup](https://jrsoftware.org/isinfo.php) to produce `dist/PrGtSoundroom-Setup-0.5.0-x64.exe`.

## Optional Project Support
PrGt Soundroom is free and open-source under Apache-2.0. An optional, non-intrusive "Support Project" button in the top menu bar opens `https://buymeacoffee.com/prkhrgottem` in your default browser.
