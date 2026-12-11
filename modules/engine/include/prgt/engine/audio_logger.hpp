#pragma once

#include "prgt/engine/types.hpp"
#include <mutex>
#include <vector>

namespace prgt {

// PrGt Audio Logger — Continuous 60-second retrospective stereo Master capture ring
class AudioLogger {
public:
    explicit AudioLogger(double maxSeconds = 60.0);

    void prepare(double sampleRate);
    void pushStereo(const float* left, const float* right, size_t frames);
    void clear();

    // Extract the most recent N seconds into contiguous stereo vectors
    size_t extractLastSeconds(double seconds, std::vector<float>& outL, std::vector<float>& outR) const;
    double availableSeconds() const;
    double sampleRate() const { return sampleRate_; }

private:
    mutable std::mutex mutex_;
    double maxSeconds_ = 60.0;
    double sampleRate_ = 48000.0;
    std::vector<float> ringL_;
    std::vector<float> ringR_;
    size_t writePos_ = 0;
    size_t totalWritten_ = 0;
};

} // namespace prgt
