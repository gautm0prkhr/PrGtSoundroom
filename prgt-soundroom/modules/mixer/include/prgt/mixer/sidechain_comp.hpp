// File: modules/mixer/include/prgt/mixer/sidechain_comp.hpp
// Purpose: Stereo dynamics compressor supporting internal detection or external sidechain Key Feeds
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace prgt::mixer {

struct SidechainCompParams {
    bool  enabled        = false;
    bool  useExternalKey = false;
    float thresholdDb    = -18.0f;
    float ratio          = 4.0f;
    float attackMs       = 5.0f;
    float releaseMs      = 120.0f;
    float makeupGainDb   = 0.0f;
};

class SidechainCompressor {
public:
    void prepare(double sampleRate) noexcept {
        sampleRate_ = std::max(8000.0, sampleRate);
        envelopeDb_ = -96.0f;
        gainReductionDb_.store(0.0f, std::memory_order_relaxed);
    }

    void setParams(const SidechainCompParams& p) noexcept {
        params_ = p;
    }

    [[nodiscard]] const SidechainCompParams& params() const noexcept { return params_; }
    [[nodiscard]] float gainReductionDb() const noexcept {
        return gainReductionDb_.load(std::memory_order_relaxed);
    }

    void process(engine::StereoBuffer& audio,
                 const engine::StereoBuffer* externalKey,
                 uint32_t numFrames) noexcept {
        if (!params_.enabled) {
            gainReductionDb_.store(0.0f, std::memory_order_relaxed);
            return;
        }

        const engine::StereoBuffer& detector =
            (params_.useExternalKey && externalKey != nullptr) ? *externalKey : audio;

        const float atkSec = std::max(0.0005f, params_.attackMs * 0.001f);
        const float relSec = std::max(0.005f, params_.releaseMs * 0.001f);
        const float atkCoeff = std::exp(-1.0f / (atkSec * static_cast<float>(sampleRate_)));
        const float relCoeff = std::exp(-1.0f / (relSec * static_cast<float>(sampleRate_)));
        const float ratio = std::clamp(params_.ratio, 1.0f, 20.0f);
        const float makeupLinear = std::pow(10.0f, params_.makeupGainDb / 20.0f);

        float maxGr = 0.0f;
        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);

        for (uint32_t i = 0; i < count; ++i) {
            const float detMag = std::max(std::fabs(detector.left[i]), std::fabs(detector.right[i]));
            const float detDb = (detMag > 1e-6f) ? (20.0f * std::log10(detMag)) : -120.0f;

            if (detDb > envelopeDb_) {
                envelopeDb_ = atkCoeff * envelopeDb_ + (1.0f - atkCoeff) * detDb;
            } else {
                envelopeDb_ = relCoeff * envelopeDb_ + (1.0f - relCoeff) * detDb;
            }

            float grDb = 0.0f;
            if (envelopeDb_ > params_.thresholdDb) {
                const float over = envelopeDb_ - params_.thresholdDb;
                grDb = over * (1.0f - (1.0f / ratio));
            }
            maxGr = std::max(maxGr, grDb);

            const float gainLin = std::pow(10.0f, -grDb / 20.0f) * makeupLinear;
            audio.left[i]  *= gainLin;
            audio.right[i] *= gainLin;
        }

        gainReductionDb_.store(maxGr, std::memory_order_relaxed);
    }

private:
    double sampleRate_ = 48000.0;
    SidechainCompParams params_{};
    float envelopeDb_ = -96.0f;
    std::atomic<float> gainReductionDb_{0.0f};
};

} // namespace prgt::mixer
