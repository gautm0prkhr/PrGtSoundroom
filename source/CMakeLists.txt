# File: CMakeLists.txt
# Purpose: Root CMake build definition for PrGt Soundroom v0.5.0 (Windows x64, C++20, MSVC)
cmake_minimum_required(VERSION 3.25)

project(PrGtSoundroom VERSION 0.5.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "PrGt Soundroom is a Windows-only application (WASAPI, ASIO, WinMM, Win32, DirectX 11).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(PRGT_BUILD_TESTS "Build Catch2 unit test suite" ON)

include(FetchContent)

# Fetch Dear ImGui (docking branch) for hardware-accelerated DX11 UI
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.5-docking
)
FetchContent_MakeAvailable(imgui)

add_library(prgt_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(prgt_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(prgt_imgui PUBLIC d3d11 dxgi)

# --- Module 1: Real-Time Audio & MIDI Engine (WASAPI Shared/Exclusive/Capture + ASIO + WAV I/O) ---
add_library(prgt_engine STATIC
    modules/engine/src/wasapi_backend.cpp
    modules/engine/src/asio_backend.cpp
    modules/engine/src/winmm_midi_input.cpp
)
target_include_directories(prgt_engine PUBLIC modules/engine/include)
target_link_libraries(prgt_engine PUBLIC ole32 uuid avrt winmm advapi32)
target_compile_definitions(prgt_engine PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)

# --- Module 2: Mixer, DSP & Signal Loom Modular Router ---
add_library(prgt_mixer STATIC
    modules/mixer/src/console_deck.cpp
)
target_include_directories(prgt_mixer PUBLIC modules/mixer/include)
target_link_libraries(prgt_mixer PUBLIC prgt_engine)

# --- Module 3: Plugin Host (VST3 + IPlugView Editor + PrGt Native DSP + PrGt Sampler) ---
add_library(prgt_host STATIC
    modules/host/src/vst3_host.cpp
)
target_include_directories(prgt_host PUBLIC modules/host/include)
target_link_libraries(prgt_host PUBLIC prgt_engine user32)

# --- Module 4: Sequencer, Lock-Free Snapshots, Persistence (.prgt) & Offline WAV Export ---
add_library(prgt_sequencer STATIC
    modules/sequencer/src/stage_timeline.cpp
)
target_include_directories(prgt_sequencer PUBLIC modules/sequencer/include)
target_link_libraries(prgt_sequencer PUBLIC prgt_engine prgt_host prgt_mixer)

# --- Module 5: Win32 + DX11 + ImGui UI Shell ---
add_library(prgt_ui STATIC
    modules/ui/src/soundroom_app.cpp
)
target_include_directories(prgt_ui PUBLIC modules/ui/include)
target_link_libraries(prgt_ui PUBLIC
    prgt_engine
    prgt_mixer
    prgt_host
    prgt_sequencer
    prgt_imgui
    d3d11
    dxgi
    shell32
    comdlg32
)

# --- Main Executable ---
add_executable(PrGtSoundroom WIN32 src/main.cpp src/app.rc)
target_link_libraries(PrGtSoundroom PRIVATE prgt_ui)

# Enable strict warnings on MSVC
if(MSVC)
    foreach(tgt prgt_engine prgt_mixer prgt_host prgt_sequencer prgt_ui PrGtSoundroom)
        target_compile_options(${tgt} PRIVATE /W4 /permissive- /Zc:__cplusplus /bigobj)
    endforeach()
endif()

# --- Unit Tests ---
if(PRGT_BUILD_TESTS)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.7.1
    )
    FetchContent_MakeAvailable(Catch2)

    enable_testing()
    add_executable(prgt_tests tests/test_core.cpp)
    target_link_libraries(prgt_tests PRIVATE
        prgt_engine
        prgt_mixer
        prgt_host
        prgt_sequencer
        Catch2::Catch2WithMain
    )
    add_test(NAME PrGtCoreTests COMMAND prgt_tests)
endif()
