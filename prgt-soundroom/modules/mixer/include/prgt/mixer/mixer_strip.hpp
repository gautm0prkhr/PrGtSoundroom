// File: modules/mixer/include/prgt/mixer/mixer_strip.hpp
// Purpose: Console Strip model with up to 10 serial insert FX slots, Strip EQ, Sidechain Comp, pan/width/fader
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include "prgt/mixer/biquad_eq.hpp"
#include "prgt/mixer/sidechain_comp.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace prgt::mixer {

class IInsertEffect {
public:
    virtual ~IInsertEffect() = default;
    [[nodiscard]] virtual const char* name() const noexcept = 0;
    virtual void prepare(double sampleRate) noexcept = 0;
    virtual void reset() noexcept = 0;
    virtual void process(engine::StereoBuffer& buf, uint32_t numFrames) noexcept = 0;

    bool bypassed = false;
};

class StereoDelayEffect final : public IInsertEffect {
public:
    explicit StereoDelayEffect(float delayMs = 375.0f, float feedback = 0.35f, float wet = 0.25f)
        : delayMs_(delayMs), feedback_(feedback), wet_(wet) {}

    [[nodiscard]] const char* name() const noexcept override { return "PrGt EchoTap"; }

    void prepare(double sampleRate) noexcept override {
        sampleRate_ = std::max(8000.0, sampleRate);
        const std::size_t maxSamples = static_cast<std::size_t>(sampleRate_ * 2.0);
        delayL_.assign(maxSamples, 0.0f);
        delayR_.assign(maxSamples, 0.0f);
        writePos_ = 0;
    }

    void reset() noexcept override {
        std::fill(delayL_.begin(), delayL_.end(), 0.0f);
        std::fill(delayR_.begin(), delayR_.end(), 0.0f);
        writePos_ = 0;
    }

    void setParameters(float delayMs, float feedback, float wet) noexcept {
        delayMs_  = std::clamp(delayMs, 10.0f, 1800.0f);
        feedback_ = std::clamp(feedback, 0.0f, 0.92f);
        wet_      = std::clamp(wet, 0.0f, 1.0f);
    }

    void process(engine::StereoBuffer& buf, uint32_t numFrames) noexcept override {
        if (bypassed || delayL_.empty()) return;

        const std::size_t bufSize = delayL_.size();
        const std::size_t delaySamples = std::clamp<std::size_t>(
            static_cast<std::size_t>((delayMs_ * 0.001) * sampleRate_), 1, bufSize - 1);
        const float dry = 1.0f - wet_ * 0.5f;

        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);
        for (uint32_t i = 0; i < count; ++i) {
            const std::size_t readPos = (writePos_ + bufSize - delaySamples) % bufSize;
            const float dL = delayL_[readPos];
            const float dR = delayR_[readPos];

            const float inL = buf.left[i];
            const float inR = buf.right[i];

            delayL_[writePos_] = inL + dR * feedback_;
            delayR_[writePos_] = inR + dL * feedback_;

            buf.left[i]  = inL * dry + dL * wet_;
            buf.right[i] = inR * dry + dR * wet_;

            writePos_ = (writePos_ + 1) % bufSize;
        }
    }

private:
    double sampleRate_ = 48000.0;
    float delayMs_ = 375.0f;
    float feedback_ = 0.35f;
    float wet_ = 0.25f;
    std::vector<float> delayL_;
    std::vector<float> delayR_;
    std::size_t writePos_ = 0;
};

class WarmDriveEffect final : public IInsertEffect {
public:
    explicit WarmDriveEffect(float drive = 1.8f, float mix = 0.5f)
        : drive_(drive), mix_(mix) {}

    [[nodiscard]] const char* name() const noexcept override { return "PrGt WarmDrive"; }
    void prepare(double /*sampleRate*/) noexcept override {}
    void reset() noexcept override {}

    void setParameters(float drive, float mix) noexcept {
        drive_ = std::clamp(drive, 1.0f, 12.0f);
        mix_   = std::clamp(mix, 0.0f, 1.0f);
    }

    void process(engine::StereoBuffer& buf, uint32_t numFrames) noexcept override {
        if (bypassed) return;
        const float norm = 1.0f / std::tanh(drive_);
        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);
        for (uint32_t i = 0; i < count; ++i) {
            const float satL = std::tanh(buf.left[i] * drive_) * norm;
            const float satR = std::tanh(buf.right[i] * drive_) * norm;
            buf.left[i]  = buf.left[i]  * (1.0f - mix_) + satL * mix_;
            buf.right[i] = buf.right[i] * (1.0f - mix_) + satR * mix_;
        }
    }

private:
    float drive_ = 1.8f;
    float mix_   = 0.5f;
};

struct ConsoleStrip {
    static constexpr std::size_t kMaxInsertSlots = 10;

    uint32_t index = 0;
    std::string name;

    float gain        = 0.85f;
    float pan         = 0.0f;
    float stereoWidth = 1.0f;
    bool  muted       = false;
    bool  solo        = false;

    std::array<std::shared_ptr<IInsertEffect>, kMaxInsertSlots> inserts{};
    ThreeBandEq eq{};
    SidechainCompressor comp{};

    engine::StereoBuffer audioBuffer{};
    engine::StereoBuffer sidechainBuffer{};
    engine::StereoBuffer preFaderBuffer{};

    std::atomic<float> peakL{0.0f};
    std::atomic<float> peakR{0.0f};

    void prepare(double sampleRate) {
        eq.prepare(sampleRate);
        comp.prepare(sampleRate);
        for (auto& fx : inserts) {
            if (fx) fx->prepare(sampleRate);
        }
    }

    void computePanGains(float& outL, float& outR) const noexcept {
        constexpr float kHalfPi = 1.5707963267948966f;
        const float angle = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * 0.5f * kHalfPi;
        outL = std::cos(angle) * gain;
        outR = std::sin(angle) * gain;
    }
};

} // namespace prgt::mixer
