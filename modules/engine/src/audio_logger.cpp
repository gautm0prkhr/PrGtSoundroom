#include "prgt/engine/audio_logger.hpp"

#include <algorithm>

namespace prgt {

AudioLogger::AudioLogger(double maxSeconds) : maxSeconds_(maxSeconds) {
    prepare(48000.0);
}

void AudioLogger::prepare(double sampleRate) {
    std::lock_guard<std::mutex> lock(mutex_);
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    const size_t cap = static_cast<size_t>((std::max)(5.0, maxSeconds_) * sampleRate_);
    ringL_.assign(cap, 0.0f);
    ringR_.assign(cap, 0.0f);
    writePos_ = 0;
    totalWritten_ = 0;
}

void AudioLogger::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::fill(ringL_.begin(), ringL_.end(), 0.0f);
    std::fill(ringR_.begin(), ringR_.end(), 0.0f);
    writePos_ = 0;
    totalWritten_ = 0;
}

void AudioLogger::pushStereo(const float* left, const float* right, size_t frames) {
    if (!left || !right || frames == 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t cap = ringL_.size();
    if (cap == 0) return;
    for (size_t i = 0; i < frames; ++i) {
        ringL_[writePos_] = left[i];
        ringR_[writePos_] = right[i];
        writePos_ = (writePos_ + 1) % cap;
    }
    totalWritten_ = (std::min)(cap, totalWritten_ + frames);
}

size_t AudioLogger::extractLastSeconds(double seconds, std::vector<float>& outL, std::vector<float>& outR) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t cap = ringL_.size();
    if (cap == 0 || totalWritten_ == 0) {
        outL.clear();
        outR.clear();
        return 0;
    }
    const size_t want = static_cast<size_t>((std::max)(0.1, seconds) * sampleRate_);
    const size_t count = (std::min)(totalWritten_, want);
    outL.resize(count);
    outR.resize(count);
    const size_t start = (writePos_ + cap - count) % cap;
    for (size_t i = 0; i < count; ++i) {
        const size_t idx = (start + i) % cap;
        outL[i] = ringL_[idx];
        outR[i] = ringR_[idx];
    }
    return count;
}

double AudioLogger::availableSeconds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sampleRate_ > 0.0 ? (static_cast<double>(totalWritten_) / sampleRate_) : 0.0;
}

} // namespace prgt
