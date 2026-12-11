# Chat Export & Project Handoff Context — PrGt Soundroom v3.0.0 Studio Apex Edition

This document captures the full requirements, design decisions, and iterative upgrades from the Gemini architecture & build conversation so **Google Antigravity** can continue seamlessly without missing any context.

## 1. Original User Intent & Constraints
- **Product**: **PrGt Soundroom**, a native Windows Digital Audio Workstation (DAW) modeled after FL Studio All Plugins Edition's workflow.
- **UI Preservation Mandate**: Preserve the exact visual layout and Obsidian/Amber/Cyan design shown in `docs/ui_mockup.png` (`Asset Vault`, `Stage Timeline`, `Instrument Bay & Pulse Grid`, `Note Canvas`, `Console Deck`, `Signal Loom`, top transport bar with Amber LCD, WASAPI badge, and horizontal Master LED meter). Only extend and replace functionality underneath.
- **Original Branding Mandate**: Zero legacy third-party brand strings anywhere; all native synths, effects, and tools use original `PrGt` names.
- **Tech Stack**: Native C++20 monorepo (`CMake` + `MSVC 2022` + `Win32` + `DirectX 11` + `Dear ImGui v1.91.6` + `Catch2 v3.7.1`), zero external proprietary SDK downloads required for WASAPI, ASIO, WinMM MIDI, or VST3 COM hosting.
- **Deliverable Goal**: Turnkey Windows installer (`dist\PrGtSoundroom-Setup-3.0.0.exe`) with custom multi-resolution application icon (`assets/prgt_soundroom.ico`).

## 2. Complete Upgrade Ledger (v1.0 → v3.0)

### v1.0 — Core DAW Foundation
- Lock-free WASAPI Audio Engine (`modules/engine`), 16–64 step `Pulse Grid` + `Note Canvas` + `Stage Timeline` (`modules/sequencer`), 125-track `Console Deck` with 10 FX slots/track (`modules/mixer`), 6 native PrGt synths, 11 native PrGt FX, `.prgt` save/load, 64-step Undo/Redo, offline WAV bounce, Inno Setup 6 & CPack installer scripts.

### v1.1 — Pro Audio, Binary VST3 & Interactive Timeline
- **Binary VST3 COM Host** (`modules/host/src/vst3_host.cpp`): `IComponent`, `IAudioProcessor`, `IEditController`, and native Win32 `IPlugView` child windows.
- **WASAPI Exclusive Mode** (with automatic buffer alignment & Shared fallback) + **Windows ASIO COM Driver Backend** (`asio_backend.cpp`).
- **Live WASAPI Microphone Capture** + **`PrGt Edison`** waveform recorder/editor (`edison_recorder.cpp`) with Normalize, Trim Silence, Reverse, Fade In/Out, transient slice detection, WAV export, and direct send to `Stage Timeline` / `PrGt SliceX`.
- **Interactive Stage Timeline**: Clip drag, right-edge resize, Razor/Shift slicing, right-click delete, real stereo PCM audio clip playback, and draggable spline automation nodes with mouse-wheel tension control.
- Added **PrGt Harmor**, **PrGt SliceX**, **PrGt Vocodex**, and **PrGt Pitcher**.

### v2.0 — MIDI, Signal Loom DAG, Mastering Analyzer & Expanded Synth/FX Suite
- **WinMM Hardware MIDI Input**, **MIDI Learn CC Matrix**, **Typing-to-Piano (`Z..M`/`Q..P`)**, **Live MIDI Overdub Recording**, and **Standard MIDI File (`.mid`) binary import/export** (`midi_engine.cpp`).
- **Executable `Signal Loom` DAG** (`signal_loom.cpp`): Topological-sort parallel/serial audio graph with cycle detection, dynamic FX node add/delete, and live cable mixing.
- **`Note Canvas` Power Tools**: Arpeggiator (`Up`/`Down`/`UpDown`/`Random`), Strumizer, Humanizer, Riff Machine, 7-scale Highlighting & Scale Snap, Ghost Notes, and Velocity Lane.
- **`PrGt Wave Candy` Mastering Analyzer** (`analyzer.cpp`): 1024-pt Radix-2 FFT 64-band spectrum, Momentary/Short-Term LUFS, True Peak, Phase Correlation, and 45° Lissajous Stereo Vectorscope.
- **Sidechain Ducking** across any insert tracks, accented **Metronome Click Track**, **24-bit Studio WAV & Multi-Stem Batch Exporter**, and **VST3 `IBStream` `.vstpreset`** state save/load.
- Expanded to 13 Synths (`PrGt Sakura`, `PrGt Sawer`, `PrGt Morphine`, `PrGt FPC`, `PrGt Granulizer`) and 20 FX (`PrGt Transient Processor`, `PrGt Convolver`, `PrGt Stereo Shaper`, `PrGt Phaser`, `PrGt Flanger`, `PrGt Bitcrusher`, `PrGt Frequency Shifter`).

### v3.0 — Studio Apex Edition (FL Studio 2026-Inspired Flagships + App Icon + Antigravity Bundle)
- **`PrGt Audio Logger`** (`audio_logger.cpp`): Always-on 60-second retrospective Master output circular buffer recoverable anytime to `Stage Timeline` or `PrGt Edison`.
- **`PrGt Stem Splitter`** (`stem_splitter.cpp`): 4-stem stereo DSP separator (`Drums`, `Bass`, `Vocals`, `Other`) dropping isolated clips straight onto `Stage Timeline`.
- **`PrGt Loop Starter`** (`Sequencer::generateGenreLoop`): One-click genre beat + bass + voice-led chord starter for **Trap, Drill, Lo-Fi, House, Hip-Hop, Synthwave, and Drum & Bass**.
- **`PrGt Chord Progression Generator`** with **Top-Down / Bottom-Up Voice-Leading** + **Piano Roll Note Labeling** + **Per-Clip Gain (dB) & Fade In/Out envelopes**.
- **`PrGt Copilot`** (`studio_assistant.cpp`): Offline natural-language studio command engine (`"set bpm 140"`, `"add luxeverb to track 2"`, `"lower bass by 6 db"`, `"generate drill loop"`, `"dump logger"`, `"split stems"`, etc.).
- **15 Native PrGt Instruments** (added **`PrGt Kepler`** Juno-style DCO + BBD chorus synth and **`PrGt Ogun`** metallic inharmonic additive synth).
- **25 Native PrGt DSP Effects** (added **`PrGt LuxeVerb`** Hadamard FDN shimmer reverb, **`PrGt Pressure`** 5-circuit compressor, **`PrGt Emphasizer`**, **`PrGt Effector`** 12-mode X/Y multi-FX, and **`PrGt PitchHiker`** vocal harmonizer).
- **Custom Multi-Resolution App Icon** (`assets/prgt_soundroom.ico` + `assets/prgt_soundroom_512.png` + `src/resource.rc`) wired into the Win32 window class, taskbar, `.exe` version block, `.prgt` file association, and Inno Setup 6 / NSIS installer.

## 3. Verified Baseline Status
- All C++20 core libraries and `tests/test_soundroom.cpp` compile with `0` warnings under `-std=c++20 -O2 -Wall -Wextra -Werror` and pass 100% of automated tests.
