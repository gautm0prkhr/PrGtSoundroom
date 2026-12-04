# Third-Party Notices

PrGt Soundroom fetches and links the following open-source dependencies via CMake `FetchContent`:

1. **Dear ImGui (`v1.91.5-docking`)**
   - Repository: https://github.com/ocornut/imgui
   - License: MIT License
   - The upstream license is reproduced below.

2. **Catch2 (`v3.7.1`)** (Test suite only)
   - Repository: https://github.com/catchorg/Catch2
   - License: Boost Software License 1.0 (BSL-1.0)

## Dear ImGui license
The MIT License (MIT)

Copyright (c) 2014-2024 Omar Cornut

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## Audio Plugin Interfaces
- **VST3:** Clean-room COM ABI interface definitions in `modules/host/include/prgt/host/vst3_abi_minimal.hpp`. If distributing commercial or binary builds linked against the official Steinberg VST3 SDK, review Steinberg's dual GPLv3 / VST3 Proprietary License terms.
- **ASIO:** Clean-room Windows COM/registry loader in `modules/engine/src/asio_backend.cpp`. ASIO is a trademark of Steinberg Media Technologies GmbH.
