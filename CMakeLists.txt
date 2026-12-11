cmake_minimum_required(VERSION 3.22)
project(PrGtSoundroom VERSION 3.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PRGT_BUILD_UI "Build native Win32/DirectX 11 Dear ImGui DAW shell" ON)
option(PRGT_BUILD_TESTS "Build automated Catch2 unit test suite" ON)

include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# 1. Core Audio & MIDI Engine (WASAPI Exclusive/Shared + ASIO + WinMM MIDI + SMF + Edison + Audio Logger + Stem Splitter)
add_library(prgt_engine STATIC
    modules/engine/src/asio_backend.cpp
    modules/engine/src/audio_logger.cpp
    modules/engine/src/edison_recorder.cpp
    modules/engine/src/midi_engine.cpp
    modules/engine/src/stem_splitter.cpp
    modules/engine/src/audio_engine.cpp
)
target_include_directories(prgt_engine PUBLIC modules/engine/include)
if(WIN32)
    target_link_libraries(prgt_engine PUBLIC ole32 advapi32 winmm)
endif()

# 2. Sequencer (Pulse Grid + Note Canvas + Loop Starter + Voice-Led Chords + Interactive Stage Timeline)
add_library(prgt_sequencer STATIC
    modules/sequencer/src/sequencer.cpp
)
target_include_directories(prgt_sequencer PUBLIC modules/sequencer/include)
target_link_libraries(prgt_sequencer PUBLIC prgt_engine)

# 3. Mixer + 25 Native PrGt FX + Executable Signal Loom DAG + FFT/LUFS Analyzer + Sidechain
add_library(prgt_mixer STATIC
    modules/mixer/src/analyzer.cpp
    modules/mixer/src/dsp_effects.cpp
    modules/mixer/src/signal_loom.cpp
    modules/mixer/src/mixer.cpp
)
target_include_directories(prgt_mixer PUBLIC modules/mixer/include)
target_link_libraries(prgt_mixer PUBLIC prgt_engine)

# 4. Plugin Host (15 Native PrGt Synths + Binary VST3 COM Host + IBStream Preset Persistence)
add_library(prgt_host STATIC
    modules/host/src/vst3_host.cpp
    modules/host/src/instrument.cpp
)
target_include_directories(prgt_host PUBLIC modules/host/include)
target_link_libraries(prgt_host PUBLIC prgt_engine prgt_mixer)

# 5. Offline Studio Assistant (PrGt Copilot)
add_library(prgt_assistant STATIC
    modules/ui/src/studio_assistant.cpp
)
target_include_directories(prgt_assistant PUBLIC modules/ui/include)
target_link_libraries(prgt_assistant PUBLIC prgt_engine prgt_sequencer prgt_mixer prgt_host)

# 6. Native Windows DirectX 11 + Dear ImGui Shell (with embedded App Icon resource)
if(PRGT_BUILD_UI AND WIN32)
    FetchContent_Declare(
        imgui
        # Dear ImGui v1.91.6
        URL https://codeload.github.com/ocornut/imgui/tar.gz/993fa347495860ed44b83574254ef2a317d0c14f
        URL_HASH SHA256=a543367a7b45959d7ea21eeac808e26d3b2264ebc6d59b5046135791e97f4ca9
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

    add_executable(PrGtSoundroom WIN32
        src/main.cpp
        src/resource.rc
        modules/ui/src/soundroom_app.cpp
    )
    target_include_directories(PrGtSoundroom PRIVATE src modules/ui/include)
    target_link_libraries(PrGtSoundroom PRIVATE
        prgt_engine
        prgt_sequencer
        prgt_mixer
        prgt_host
        prgt_assistant
        prgt_imgui
        d3d11
        dxgi
        d3dcompiler
        ole32
        advapi32
        winmm
    )
    if(MSVC)
        target_compile_options(PrGtSoundroom PRIVATE /W4 /permissive- /utf-8)
    endif()

    install(TARGETS PrGtSoundroom RUNTIME DESTINATION bin)
    install(FILES assets/prgt_soundroom.ico assets/prgt_soundroom_512.png DESTINATION assets)
    install(FILES README.md LICENSE.md DESTINATION .)
endif()

# 7. Automated Catch2 Unit Tests
if(PRGT_BUILD_TESTS)
    FetchContent_Declare(
        Catch2
        # Catch2 v3.7.1
        URL https://codeload.github.com/catchorg/Catch2/tar.gz/fa43b77429ba76c462b1898d6cd2f2d7a9416b14
        URL_HASH SHA256=e7bbe2a99e111dfc9eb931f5e95b11b02f18f64c4f5b3aff6fdbd118fe440107
    )
    FetchContent_MakeAvailable(Catch2)
    enable_testing()

    add_executable(prgt_tests tests/test_soundroom.cpp)
    target_compile_definitions(prgt_tests PRIVATE PRGT_USE_CATCH2=1)
    target_link_libraries(prgt_tests PRIVATE
        prgt_engine
        prgt_sequencer
        prgt_mixer
        prgt_host
        prgt_assistant
        Catch2::Catch2WithMain
    )
    add_test(NAME PrGtSoundroomApexTests COMMAND prgt_tests)
endif()

# 8. CPack Windows Installer Configuration (NSIS / ZIP)
set(CPACK_PACKAGE_NAME "PrGt Soundroom")
set(CPACK_PACKAGE_VENDOR "PrGt Audio")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "PrGt Soundroom v3.0 Studio Apex Edition - Native Windows DAW")
set(CPACK_PACKAGE_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(CPACK_PACKAGE_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(CPACK_PACKAGE_VERSION_PATCH ${PROJECT_VERSION_PATCH})
set(CPACK_PACKAGE_INSTALL_DIRECTORY "PrGt Soundroom")
set(CPACK_CREATE_DESKTOP_LINKS PrGtSoundroom)
set(CPACK_NSIS_DISPLAY_NAME "PrGt Soundroom 3.0 Studio Apex")
set(CPACK_NSIS_MUI_ICON "${CMAKE_SOURCE_DIR}/assets/prgt_soundroom.ico")
set(CPACK_NSIS_MUI_UNIICON "${CMAKE_SOURCE_DIR}/assets/prgt_soundroom.ico")
set(CPACK_NSIS_MENU_LINKS "bin/PrGtSoundroom.exe" "PrGt Soundroom")
include(CPack)
