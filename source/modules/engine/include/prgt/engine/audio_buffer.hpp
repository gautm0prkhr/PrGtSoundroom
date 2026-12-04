// File: modules/engine/include/prgt/engine/audio_buffer.hpp
// Purpose: Pre-allocated, non-interleaved stereo audio buffer for real-time DSP blocks
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace prgt::engine {

static constexpr uint32_t kMaxBlockSize = 2048;

struct StereoFrame {
    float left  = 0.0f;
    float right = 0.0f;
};

struct StereoBuffer {
    std::array<float, kMaxBlockSize> left{};
    std::array<float, kMaxBlockSize> right{};

    void clear(uint32_t numFrames) noexcept {
        const uint32_t count = std::min(numFrames, kMaxBlockSize);
        std::memset(left.data(), 0, count * sizeof(float));
        std::memset(right.data(), 0, count * sizeof(float));
    }

    void mixFrom(const StereoBuffer& src, uint32_t numFrames, float gainL, float gainR) noexcept {
        const uint32_t count = std::min(numFrames, kMaxBlockSize);
        for (uint32_t i = 0; i < count; ++i) {
            left[i]  += src.left[i]  * gainL;
            right[i] += src.right[i] * gainR;
        }
    }

    void copyFrom(const StereoBuffer& src, uint32_t numFrames) noexcept {
        const uint32_t count = std::min(numFrames, kMaxBlockSize);
        std::memcpy(left.data(),  src.left.data(),  count * sizeof(float));
        std::memcpy(right.data(), src.right.data(), count * sizeof(float));
    }

    void applyGain(uint32_t numFrames, float gainL, float gainR) noexcept {
        const uint32_t count = std::min(numFrames, kMaxBlockSize);
        for (uint32_t i = 0; i < count; ++i) {
            left[i]  *= gainL;
            right[i] *= gainR;
        }
    }

    void computePeaks(uint32_t numFrames, float& outPeakL, float& outPeakR) const noexcept {
        const uint32_t count = std::min(numFrames, kMaxBlockSize);
        float pL = 0.0f;
        float pR = 0.0f;
        for (uint32_t i = 0; i < count; ++i) {
            pL = std::max(pL, std::fabs(left[i]));
            pR = std::max(pR, std::fabs(right[i]));
        }
        outPeakL = pL;
        outPeakR = pR;
    }
};

} // namespace prgt::engine
