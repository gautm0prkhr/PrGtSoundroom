# PrGt Soundroom v3.0.0 — Google Antigravity Agent Instructions

Welcome to **PrGt Soundroom**, a native Windows C++20 Digital Audio Workstation built with Win32, DirectX 11, Dear ImGui, WASAPI Exclusive/Shared, ASIO, WinMM MIDI, Binary VST3 COM Hosting, and Catch2.

## Immediate Orientation for Antigravity Agents
1. Read `docs/CHAT_EXPORT_CONTEXT.md` for the complete conversation history, mockup layout requirements (`docs/ui_mockup.png`), and v1.0 → v3.0 upgrade ledger.
2. Workspace Rules in `.agents/rules/` are mandatory on every change:
   - `.agents/rules/prgt-soundroom-architecture.md`
   - `.agents/rules/prgt-dsp-and-realtime-safety.md`
3. Triggerable Workspace Workflows in `.agents/workflows/`:
   - `/build-and-package` — Configure, compile Release x64, run Catch2 tests, and build the Windows `.exe` installer with the custom icon.
   - `/run-tests-and-verify` — Build and execute `PrGtSoundroomApexTests` + verify zero forbidden brand strings.
   - `/add-prgt-plugin` — Scaffold a new native `PrGt` synth or DSP effect cleanly into `modules/host` or `modules/mixer`.

## Non-Negotiable Constraints
- **Preserve the Mockup UI (`docs/ui_mockup.png`)**: Keep the exact Obsidian/Amber/Cyan panel layout (`Asset Vault`, `Stage Timeline`, `Instrument Bay & Pulse Grid`, `Note Canvas`, `Console Deck`, `Signal Loom`, top transport LCD, WASAPI/ASIO badge, and horizontal segmented Master LED meter).
- **100% Original PrGt Branding**: Never introduce legacy third-party brand names anywhere in code, UI strings, presets, or docs. Every native plugin and tool uses a `PrGt` name.
- **Zero-Warning C++20 Hygiene**: All modules must compile cleanly under MSVC `/W4` and GCC `-Wall -Wextra -Werror`.
