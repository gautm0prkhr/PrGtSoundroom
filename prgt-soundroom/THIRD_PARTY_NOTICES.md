# Third-Party Notices

PrGt Soundroom fetches and links the following open-source dependencies via CMake `FetchContent`:

1. **Dear ImGui (`v1.91.5-docking`)**
   - Repository: https://github.com/ocornut/imgui
   - License: MIT License
   - Copyright (c) 2014-2024 Omar Cornut

2. **Catch2 (`v3.7.1`)** (Test suite only)
   - Repository: https://github.com/catchorg/Catch2
   - License: Boost Software License 1.0 (BSL-1.0)

## Audio Plugin Interfaces
- **VST3:** Clean-room COM ABI interface definitions in `modules/host/include/prgt/host/vst3_abi_minimal.hpp`. If distributing commercial or binary builds linked against the official Steinberg VST3 SDK, review Steinberg's dual GPLv3 / VST3 Proprietary License terms.
- **ASIO:** Clean-room Windows COM/registry loader in `modules/engine/src/asio_backend.cpp`. ASIO is a trademark of Steinberg Media Technologies GmbH.
