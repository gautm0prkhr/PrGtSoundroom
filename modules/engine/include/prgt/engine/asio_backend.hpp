#pragma once

#include "prgt/engine/types.hpp"
#include <functional>
#include <string>
#include <vector>

namespace prgt {

struct AsioDriverInfo {
    std::string name;
    std::string clsid;
    std::string description;
};

// Native Windows ASIO COM driver enumerator & low-latency callback host
class AsioBackend {
public:
    using RenderFn = std::function<void(AudioBuffer& out)>;

    AsioBackend();
    ~AsioBackend();

    // Reads HKLM\SOFTWARE\ASIO on Windows to discover installed ASIO drivers
    static std::vector<AsioDriverInfo> enumerateDrivers();

    bool openAndStart(const std::string& driverClsid,
                      double preferredSampleRate,
                      RenderFn renderFn);
    void stopAndClose();
    void openControlPanel();

    bool isRunning() const { return running_; }
    double sampleRate() const { return sampleRate_; }
    uint32_t bufferFrames() const { return bufferFrames_; }
    const std::string& activeDriverName() const { return activeDriverName_; }
    const std::string& lastError() const { return lastError_; }

private:
    bool running_ = false;
    double sampleRate_ = 48000.0;
    uint32_t bufferFrames_ = 256;
    std::string activeDriverName_;
    std::string lastError_;
    RenderFn renderFn_;

    void* driverPtr_ = nullptr; // IASIO* on Windows
    bool buffersCreated_ = false;
    bool comInitialized_ = false;
};

} // namespace prgt
