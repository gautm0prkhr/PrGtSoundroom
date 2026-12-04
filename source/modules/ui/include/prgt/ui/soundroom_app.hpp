// File: modules/ui/include/prgt/ui/soundroom_app.hpp
// Purpose: Top-level PrGt Soundroom v0.5 UI controller (WASAPI Shared/Exclusive/Capture, ASIO, VST3 GUI,
//          Sampler, .prgt Save/Load, WAV Export, Signal Loom Modular FX, Lock-Free Snapshots)
#pragma once

#include "prgt/engine/asio_backend.hpp"
#include "prgt/engine/wasapi_backend.hpp"
#include "prgt/host/vst3_host.hpp"
#include "prgt/sequencer/project_state.hpp"

#include <cstdint>
#include <atomic>
#include <thread>
#include <filesystem>
#include <string>
#include <vector>

namespace prgt::ui {

class SoundroomApp {
public:
    static constexpr const char* kDonationUrl = "https://buymeacoffee.com/prkhrgottem";

    SoundroomApp();
    ~SoundroomApp();

    SoundroomApp(const SoundroomApp&) = delete;
    SoundroomApp& operator=(const SoundroomApp&) = delete;

    void setMainWindowHandle(void* hwnd) noexcept { mainHwnd_ = hwnd; }

    bool initializeAudio(engine::WasapiMode mode = engine::WasapiMode::Shared);
    bool switchToAsioDriver(std::size_t driverIndex);
    void shutdownAudio();

    void renderFrame();

private:
    enum class ActiveDriverKind : uint8_t {
        WasapiShared,
        WasapiExclusive,
        Asio
    };

    void handleGlobalShortcuts();
    void pollLiveAudioRecording();
    void toggleRecording();
    void renderDeviceBlock(engine::StereoBuffer& out, uint32_t frames, double sampleRate);

    // Device callbacks try once. Only the UI waits for an in-flight block.
    struct RenderGate {
        std::atomic_flag busy = ATOMIC_FLAG_INIT;
        bool try_lock() noexcept { return !busy.test_and_set(std::memory_order_acquire); }
        void unlock() noexcept { busy.clear(std::memory_order_release); }
        void lock() noexcept {
            while (!try_lock()) std::this_thread::yield();
        }
    } renderGate_;

    void renderTopBar();
    void renderAssetVault();
    void renderInstrumentBay();
    void renderNoteCanvas();
    void renderStageTimeline();
    void renderConsoleDeck();
    void renderSignalLoomWindow();

    void rescanVst3Plugins();
    void addVst3InstrumentFromPath(const std::filesystem::path& path);
    void addSamplerFromWavPath(const std::filesystem::path& wavPath);
    void importAudioClipFromWavPath(const std::filesystem::path& wavPath);

    std::filesystem::path openFileDialog(const wchar_t* filter, const wchar_t* title) const;
    std::filesystem::path saveFileDialog(const wchar_t* filter, const wchar_t* defaultExt, const wchar_t* title) const;
    static void openExternalUrl(const char* url);

    sequencer::ProjectState project_{};
    engine::WasapiBackend   wasapiBackend_{};
    engine::AsioBackend     asioBackend_{};
    ActiveDriverKind        activeDriver_ = ActiveDriverKind::WasapiShared;
    void*                   mainHwnd_ = nullptr;

    // Live audio recording buffer (drained on UI thread from WASAPI capture FIFO)
    bool               recordingActive_ = false;
    double             recordStartTick_ = 0.0;
    std::vector<float> recLeft_;
    std::vector<float> recRight_;
    uint32_t           recordingTakeCounter_ = 0;

    // Asset Vault & hardware discovery
    std::vector<host::Vst3PluginDescriptor> discoveredVst3s_;
    std::vector<engine::AsioDriverInfo>     asioDrivers_;
    std::string customVst3Dir_ = R"(C:\Program Files\Common Files\VST3)";
    std::vector<std::string> midiDevices_;
    int selectedMidiDevice_ = -1;
    int selectedAsioIndex_  = -1;

    // UI state
    uint32_t selectedStripIndex_ = 5; // SubSynth (has Signal Loom by default)
    uint32_t noteCanvasSnapDiv_  = 4;
    int      loomConnectFrom_    = 0;
    int      loomConnectTo_      = 1;
    float    loomConnectGain_    = 0.8f;
    std::string statusBanner_    = "PrGt Soundroom v0.5 ready.";
};

} // namespace prgt::ui
