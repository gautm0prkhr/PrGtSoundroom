// File: modules/engine/include/prgt/engine/wasapi_backend.hpp
// Purpose: Windows Core Audio (WASAPI) Shared/Exclusive real-time playback & live audio input capture
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include "prgt/engine/lock_free_queue.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace prgt::engine {

enum class WasapiMode : uint8_t {
    Shared,
    Exclusive // Sub-5ms low-latency exclusive audio endpoint (falls back to Shared if unsupported)
};

class WasapiBackend {
public:
    using RenderCallback = std::function<void(StereoBuffer& outBuffer, uint32_t numFrames, double sampleRate)>;

    WasapiBackend() = default;
    ~WasapiBackend();

    WasapiBackend(const WasapiBackend&) = delete;
    WasapiBackend& operator=(const WasapiBackend&) = delete;

    bool start(RenderCallback callback, std::string& outError, WasapiMode mode = WasapiMode::Shared);
    void stop();

    // v0.5: Live WASAPI microphone / line-in capture into lock-free stereo ring buffer
    bool startCapture(std::string& outError);
    void stopCapture();
    void drainCapturedAudio(std::vector<float>& outLeft, std::vector<float>& outRight) noexcept;

    [[nodiscard]] bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] bool isCapturing() const noexcept { return capturing_.load(std::memory_order_acquire); }
    [[nodiscard]] bool isExclusiveActive() const noexcept { return exclusiveActive_.load(std::memory_order_acquire); }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_.load(std::memory_order_acquire); }
    [[nodiscard]] double captureSampleRate() const noexcept { return captureSampleRate_.load(std::memory_order_acquire); }
    [[nodiscard]] uint32_t bufferFrames() const noexcept { return bufferFrames_.load(std::memory_order_acquire); }

private:
    void audioThreadProc(WasapiMode requestedMode);
    void captureThreadProc();

    RenderCallback callback_;
    std::thread audioThread_;
    std::thread captureThread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> capturing_{false};
    std::atomic<bool> exclusiveActive_{false};
    std::atomic<double> sampleRate_{48000.0};
    std::atomic<double> captureSampleRate_{48000.0};
    std::atomic<uint32_t> bufferFrames_{480};

    // Lock-free ~1.3s stereo capture FIFO @ 48 kHz (65536 frames)
    SpscRingBuffer<StereoFrame, 65536> captureFifo_{};
};

} // namespace prgt::engine
