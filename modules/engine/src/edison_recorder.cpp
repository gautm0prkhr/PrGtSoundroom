#include "prgt/engine/edison_recorder.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace prgt {

EdisonRecorder::EdisonRecorder() = default;

void EdisonRecorder::startRecording(double sampleRate) {
    std::lock_guard<std::mutex> lock(mutex_);
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    left_.clear();
    right_.clear();
    sliceMarkers_.clear();
    left_.reserve(static_cast<size_t>(sampleRate_ * 10.0));
    right_.reserve(static_cast<size_t>(sampleRate_ * 10.0));
    recording_.store(true);
}

void EdisonRecorder::stopRecording() {
    recording_.store(false);
    detectTransients(0.55f);
}

void EdisonRecorder::clear() {
    recording_.store(false);
    std::lock_guard<std::mutex> lock(mutex_);
    left_.clear();
    right_.clear();
    sliceMarkers_.clear();
}

void EdisonRecorder::pushInputBlock(const float* left, const float* right, size_t frames) {
    if (!left || !right || frames == 0) return;
    float pk = 0.0f;
    for (size_t i = 0; i < frames; ++i) {
        pk = (std::max)(pk, (std::max)(std::fabs(left[i]), std::fabs(right[i])));
    }
    inputPeak_.store((std::max)(pk, inputPeak_.load() * 0.88f));

    if (!recording_.load()) return;

    std::lock_guard<std::mutex> lock(mutex_);
    // Cap continuous recording at 5 minutes to protect RAM
    constexpr size_t kMaxFrames = 48000u * 300u;
    if (left_.size() + frames > kMaxFrames) {
        recording_.store(false);
        return;
    }
    left_.insert(left_.end(), left, left + frames);
    right_.insert(right_.end(), right, right + frames);
}

size_t EdisonRecorder::recordedFrames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return left_.size();
}

double EdisonRecorder::durationSeconds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sampleRate_ > 0.0 ? (static_cast<double>(left_.size()) / sampleRate_) : 0.0;
}

std::vector<float> EdisonRecorder::buildWaveformPreview(size_t bins) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<float> out(bins, 0.0f);
    if (left_.empty() || bins == 0) return out;
    const size_t perBin = (std::max)(size_t(1), left_.size() / bins);
    for (size_t b = 0; b < bins; ++b) {
        const size_t start = b * perBin;
        const size_t end = (std::min)(left_.size(), start + perBin);
        float mx = 0.0f;
        for (size_t i = start; i < end; ++i) {
            mx = (std::max)(mx, 0.5f * (std::fabs(left_[i]) + std::fabs(right_[i])));
        }
        out[b] = clampf(mx, 0.0f, 1.0f);
    }
    return out;
}

void EdisonRecorder::copyStereoAudio(std::vector<float>& outL, std::vector<float>& outR) const {
    std::lock_guard<std::mutex> lock(mutex_);
    outL = left_;
    outR = right_;
}

void EdisonRecorder::normalize(float targetPeak) {
    std::lock_guard<std::mutex> lock(mutex_);
    float pk = 0.0f;
    for (size_t i = 0; i < left_.size(); ++i) {
        pk = (std::max)(pk, (std::max)(std::fabs(left_[i]), std::fabs(right_[i])));
    }
    if (pk < 1e-5f) return;
    const float g = targetPeak / pk;
    for (size_t i = 0; i < left_.size(); ++i) {
        left_[i] = clampf(left_[i] * g, -1.0f, 1.0f);
        right_[i] = clampf(right_[i] * g, -1.0f, 1.0f);
    }
}

void EdisonRecorder::trimSilence(float threshold) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (left_.empty()) return;
    size_t first = 0;
    while (first < left_.size() &&
           std::fabs(left_[first]) < threshold &&
           std::fabs(right_[first]) < threshold) {
        ++first;
    }
    if (first >= left_.size()) {
        left_.clear();
        right_.clear();
        sliceMarkers_.clear();
        return;
    }
    size_t last = left_.size() - 1;
    while (last > first &&
           std::fabs(left_[last]) < threshold &&
           std::fabs(right_[last]) < threshold) {
        --last;
    }
    left_.assign(left_.begin() + static_cast<std::ptrdiff_t>(first),
                 left_.begin() + static_cast<std::ptrdiff_t>(last + 1));
    right_.assign(right_.begin() + static_cast<std::ptrdiff_t>(first),
                  right_.begin() + static_cast<std::ptrdiff_t>(last + 1));
}

void EdisonRecorder::reverse() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::reverse(left_.begin(), left_.end());
    std::reverse(right_.begin(), right_.end());
}

void EdisonRecorder::applyFadeIn(double seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t n = (std::min)(left_.size(), static_cast<size_t>((std::max)(0.001, seconds) * sampleRate_));
    for (size_t i = 0; i < n; ++i) {
        const float g = static_cast<float>(i) / static_cast<float>((std::max)(size_t(1), n));
        left_[i] *= g;
        right_[i] *= g;
    }
}

void EdisonRecorder::applyFadeOut(double seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t n = (std::min)(left_.size(), static_cast<size_t>((std::max)(0.001, seconds) * sampleRate_));
    const size_t start = left_.size() - n;
    for (size_t i = 0; i < n; ++i) {
        const float g = 1.0f - static_cast<float>(i) / static_cast<float>((std::max)(size_t(1), n));
        left_[start + i] *= g;
        right_[start + i] *= g;
    }
}

std::vector<size_t> EdisonRecorder::detectTransients(float sensitivity) {
    std::lock_guard<std::mutex> lock(mutex_);
    sliceMarkers_.clear();
    if (left_.size() < 512) return sliceMarkers_;
    sliceMarkers_.push_back(0);

    const size_t hop = 256;
    const size_t minSpacing = static_cast<size_t>(sampleRate_ * 0.08); // 80ms minimum slice
    float prevE = 0.0f;
    float avgFlux = 0.005f;
    const float threshMul = 3.2f - clampf(sensitivity, 0.05f, 0.98f) * 2.2f;

    for (size_t i = 0; i + hop < left_.size(); i += hop) {
        float e = 0.0f;
        for (size_t j = 0; j < hop; ++j) {
            const float m = 0.5f * (left_[i + j] + right_[i + j]);
            e += m * m;
        }
        e = std::sqrt(e / static_cast<float>(hop));
        const float flux = (std::max)(0.0f, e - prevE);
        avgFlux = avgFlux * 0.92f + flux * 0.08f;
        if (flux > avgFlux * threshMul && flux > 0.03f) {
            if (sliceMarkers_.empty() || (i - sliceMarkers_.back()) >= minSpacing) {
                sliceMarkers_.push_back(i);
                if (sliceMarkers_.size() >= 32) break;
            }
        }
        prevE = e;
    }
    return sliceMarkers_;
}

bool EdisonRecorder::saveWav(const std::string& filePath) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (left_.empty()) return false;
    std::ofstream out(filePath, std::ios::binary);
    if (!out) return false;

    const uint32_t totalFrames = static_cast<uint32_t>(left_.size());
    const uint16_t channels = 2;
    const uint16_t bits = 16;
    const uint32_t sr32 = static_cast<uint32_t>(sampleRate_);
    const uint32_t byteRate = sr32 * channels * (bits / 8);
    const uint16_t blockAlign = channels * (bits / 8);
    const uint32_t dataBytes = totalFrames * blockAlign;
    const uint32_t riffSize = 36 + dataBytes;
    const uint32_t fmtSize = 16;
    const uint16_t audioFormat = 1;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffSize), 4);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    out.write(reinterpret_cast<const char*>(&fmtSize), 4);
    out.write(reinterpret_cast<const char*>(&audioFormat), 2);
    out.write(reinterpret_cast<const char*>(&channels), 2);
    out.write(reinterpret_cast<const char*>(&sr32), 4);
    out.write(reinterpret_cast<const char*>(&byteRate), 4);
    out.write(reinterpret_cast<const char*>(&blockAlign), 2);
    out.write(reinterpret_cast<const char*>(&bits), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataBytes), 4);

    std::vector<int16_t> pcm(totalFrames * 2);
    for (uint32_t i = 0; i < totalFrames; ++i) {
        pcm[i * 2 + 0] = static_cast<int16_t>(clampf(left_[i], -1.0f, 1.0f) * 32767.0f);
        pcm[i * 2 + 1] = static_cast<int16_t>(clampf(right_[i], -1.0f, 1.0f) * 32767.0f);
    }
    out.write(reinterpret_cast<const char*>(pcm.data()),
              static_cast<std::streamsize>(pcm.size() * sizeof(int16_t)));
    return out.good();
}

} // namespace prgt
