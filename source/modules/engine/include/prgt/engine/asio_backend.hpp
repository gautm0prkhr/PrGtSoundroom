// File: modules/engine/include/prgt/engine/asio_backend.hpp
// Purpose: Windows ASIO driver discovery (HKLM\SOFTWARE\ASIO) and low-latency COM driver host
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace prgt::engine {

struct AsioDriverInfo {
    std::string name;
    std::string clsidString;
    std::string description;
};

class AsioBackend {
public:
    using RenderCallback = std::function<void(StereoBuffer& outBuffer, uint32_t numFrames, double sampleRate)>;

    AsioBackend() = default;
    ~AsioBackend();

    AsioBackend(const AsioBackend&) = delete;
    AsioBackend& operator=(const AsioBackend&) = delete;

    // Enumerates installed 64-bit Windows ASIO drivers from HKLM\SOFTWARE\ASIO
    static std::vector<AsioDriverInfo> enumerateDrivers();

    bool start(const AsioDriverInfo& driver, void* hostHwnd, RenderCallback callback, std::string& outError);
    void stop();
    void openControlPanel();

    [[nodiscard]] bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_.load(std::memory_order_acquire); }
    [[nodiscard]] uint32_t bufferFrames() const noexcept { return bufferFrames_.load(std::memory_order_acquire); }
    [[nodiscard]] std::string activeDriverName() const { return activeDriverName_; }

    // Internal callback invoked by ASIO driver's bufferSwitch
    void handleBufferSwitch(long doubleBufferIndex) noexcept;

private:
    void* driverObj_ = nullptr; // IAsioComDriver*
    void* bufferInfos_ = nullptr;
    int32_t outputSampleType_ = 0;
    RenderCallback callback_;
    StereoBuffer renderBuf_{};
    std::string activeDriverName_;
    std::atomic<bool> running_{false};
    std::atomic<double> sampleRate_{48000.0};
    std::atomic<uint32_t> bufferFrames_{256};
    bool comInitialized_ = false;
};

} // namespace prgt::engine
