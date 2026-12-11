#pragma once

#include "prgt/engine/types.hpp"
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace prgt {

// PrGt Edison — Live Audio Recorder & Destructive Waveform Editor
class EdisonRecorder {
public:
    EdisonRecorder();

    void startRecording(double sampleRate);
    void stopRecording();
    void clear();

    bool isRecording() const { return recording_.load(); }
    bool monitorInput = false;
    bool recordInternalMaster = true; // fallback when mic is silent/unavailable

    // Called from WASAPI capture thread or Master loopback tap
    void pushInputBlock(const float* left, const float* right, size_t frames);

    // Non-destructive snapshot helpers
    size_t recordedFrames() const;
    double sampleRate() const { return sampleRate_; }
    double durationSeconds() const;
    float inputPeak() const { return inputPeak_.load(); }
    std::vector<float> buildWaveformPreview(size_t bins = 128) const;
    void copyStereoAudio(std::vector<float>& outL, std::vector<float>& outR) const;
    const std::vector<size_t>& sliceMarkers() const { return sliceMarkers_; }

    // Edison editing operations
    void normalize(float targetPeak = 0.96f);
    void trimSilence(float threshold = 0.01f);
    void reverse();
    void applyFadeIn(double seconds = 0.05);
    void applyFadeOut(double seconds = 0.08);
    std::vector<size_t> detectTransients(float sensitivity = 0.55f);

    // Export 16-bit PCM WAV directly from Edison buffer
    bool saveWav(const std::string& filePath) const;

private:
    mutable std::mutex mutex_;
    std::vector<float> left_;
    std::vector<float> right_;
    std::vector<size_t> sliceMarkers_;
    double sampleRate_ = 48000.0;
    std::atomic<bool> recording_{false};
    std::atomic<float> inputPeak_{0.0f};
};

} // namespace prgt
