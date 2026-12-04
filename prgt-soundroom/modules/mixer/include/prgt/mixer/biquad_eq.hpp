// File: modules/mixer/include/prgt/mixer/biquad_eq.hpp
// Purpose: Real-time 3-band parametric stereo biquad EQ (Low Shelf, Mid Peak, High Shelf)
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace prgt::mixer {

enum class FilterType : uint8_t {
    LowShelf,
    Peaking,
    HighShelf
};

class StereoBiquad {
public:
    void configure(FilterType type, double sampleRate, double freqHz, double q, double gainDb) noexcept {
        constexpr double kPi = 3.14159265358979323846;
        const double sr = std::max(8000.0, sampleRate);
        const double clampedFreq = std::clamp(freqHz, 20.0, sr * 0.45);
        const double clampedQ = std::clamp(q, 0.1, 18.0);
        const double clampedGain = std::clamp(gainDb, -24.0, 24.0);

        const double a = std::pow(10.0, clampedGain / 40.0);
        const double w0 = 2.0 * kPi * clampedFreq / sr;
        const double cosW0 = std::cos(w0);
        const double sinW0 = std::sin(w0);
        const double alpha = sinW0 / (2.0 * clampedQ);

        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a0 = 1.0, a1 = 0.0, a2 = 0.0;

        switch (type) {
            case FilterType::LowShelf: {
                const double twoSqrtAAlpha = 2.0 * std::sqrt(a) * alpha;
                b0 = a * ((a + 1.0) - (a - 1.0) * cosW0 + twoSqrtAAlpha);
                b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cosW0);
                b2 = a * ((a + 1.0) - (a - 1.0) * cosW0 - twoSqrtAAlpha);
                a0 = (a + 1.0) + (a - 1.0) * cosW0 + twoSqrtAAlpha;
                a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cosW0);
                a2 = (a + 1.0) + (a - 1.0) * cosW0 - twoSqrtAAlpha;
                break;
            }
            case FilterType::Peaking: {
                b0 = 1.0 + alpha * a;
                b1 = -2.0 * cosW0;
                b2 = 1.0 - alpha * a;
                a0 = 1.0 + alpha / a;
                a1 = -2.0 * cosW0;
                a2 = 1.0 - alpha / a;
                break;
            }
            case FilterType::HighShelf: {
                const double twoSqrtAAlpha = 2.0 * std::sqrt(a) * alpha;
                b0 = a * ((a + 1.0) + (a - 1.0) * cosW0 + twoSqrtAAlpha);
                b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * cosW0);
                b2 = a * ((a + 1.0) + (a - 1.0) * cosW0 - twoSqrtAAlpha);
                a0 = (a + 1.0) - (a - 1.0) * cosW0 + twoSqrtAAlpha;
                a1 = 2.0 * ((a - 1.0) - (a + 1.0) * cosW0);
                a2 = (a + 1.0) - (a - 1.0) * cosW0 - twoSqrtAAlpha;
                break;
            }
        }

        const double invA0 = 1.0 / a0;
        b0_ = static_cast<float>(b0 * invA0);
        b1_ = static_cast<float>(b1 * invA0);
        b2_ = static_cast<float>(b2 * invA0);
        a1_ = static_cast<float>(a1 * invA0);
        a2_ = static_cast<float>(a2 * invA0);
    }

    void reset() noexcept {
        z1L_ = z2L_ = z1R_ = z2R_ = 0.0f;
    }

    void process(engine::StereoBuffer& buf, uint32_t numFrames) noexcept {
        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);
        for (uint32_t i = 0; i < count; ++i) {
            const float inL = buf.left[i];
            const float outL = b0_ * inL + z1L_;
            z1L_ = flushDenormal(b1_ * inL - a1_ * outL + z2L_);
            z2L_ = flushDenormal(b2_ * inL - a2_ * outL);
            buf.left[i] = outL;

            const float inR = buf.right[i];
            const float outR = b0_ * inR + z1R_;
            z1R_ = flushDenormal(b1_ * inR - a1_ * outR + z2R_);
            z2R_ = flushDenormal(b2_ * inR - a2_ * outR);
            buf.right[i] = outR;
        }
    }

private:
    static float flushDenormal(float x) noexcept {
        return (std::fabs(x) < 1e-20f) ? 0.0f : x;
    }

    float b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f;
    float a1_ = 0.0f, a2_ = 0.0f;
    float z1L_ = 0.0f, z2L_ = 0.0f;
    float z1R_ = 0.0f, z2R_ = 0.0f;
};

struct StripEqParams {
    bool  enabled     = true;
    float lowFreqHz   = 110.0f;
    float lowGainDb   = 0.0f;
    float midFreqHz   = 1200.0f;
    float midQ        = 1.1f;
    float midGainDb   = 0.0f;
    float highFreqHz  = 8000.0f;
    float highGainDb  = 0.0f;
};

class ThreeBandEq {
public:
    void prepare(double sampleRate) noexcept {
        sampleRate_ = std::max(8000.0, sampleRate);
        updateCoefficients();
        reset();
    }

    void reset() noexcept {
        low_.reset();
        mid_.reset();
        high_.reset();
    }

    void setParams(const StripEqParams& params) noexcept {
        params_ = params;
        dirty_ = true;
    }

    [[nodiscard]] const StripEqParams& params() const noexcept { return params_; }

    void process(engine::StereoBuffer& buf, uint32_t numFrames) noexcept {
        if (!params_.enabled) {
            return;
        }
        if (dirty_) {
            updateCoefficients();
            dirty_ = false;
        }
        low_.process(buf, numFrames);
        mid_.process(buf, numFrames);
        high_.process(buf, numFrames);
    }

private:
    void updateCoefficients() noexcept {
        low_.configure(FilterType::LowShelf, sampleRate_, params_.lowFreqHz, 0.707, params_.lowGainDb);
        mid_.configure(FilterType::Peaking, sampleRate_, params_.midFreqHz, params_.midQ, params_.midGainDb);
        high_.configure(FilterType::HighShelf, sampleRate_, params_.highFreqHz, 0.707, params_.highGainDb);
    }

    double sampleRate_ = 48000.0;
    StripEqParams params_{};
    bool dirty_ = true;
    StereoBiquad low_{};
    StereoBiquad mid_{};
    StereoBiquad high_{};
};

} // namespace prgt::mixer
