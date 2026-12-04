// File: modules/host/include/prgt/host/sampler_plugin.hpp
// Purpose: v0.2 PrGt Sampler — 8-voice polyphonic WAV sampler with pitch-shifting, ADSR, trim & lock-free swap
#pragma once

#include "prgt/engine/wav_io.hpp"
#include "prgt/host/native_plugin.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace prgt::host {

class PrGtSamplerPlugin final : public INativePlugin {
public:
    enum Param : uint32_t {
        kStartTrim = 0,
        kEndTrim   = 1,
        kAttack    = 2,
        kRelease   = 3,
        kLoop      = 4,
        kGain      = 5,
        kCount     = 6
    };

    PrGtSamplerPlugin() {
        params_[kStartTrim] = 0.0f;
        params_[kEndTrim]   = 1.0f;
        params_[kAttack]    = 0.005f;
        params_[kRelease]   = 0.15f;
        params_[kLoop]      = 0.0f;
        params_[kGain]      = 0.85f;
    }

    [[nodiscard]] std::string pluginId() const override { return "prgt.native.sampler"; }
    [[nodiscard]] std::string displayName() const override {
        return sampleName_.empty() ? "PrGt Sampler" : ("Sampler: " + sampleName_);
    }
    [[nodiscard]] bool isInstrument() const noexcept override { return true; }

    bool loadSampleFromFile(const std::filesystem::path& wavPath, std::string& outError) {
        auto data = std::make_shared<engine::WavAudioData>();
        if (!engine::loadWavFile(wavPath, *data, outError)) {
            return false;
        }
        samplePath_ = wavPath.string();
        sampleName_ = wavPath.stem().string();
        setSampleBuffer(std::move(data));
        return true;
    }

    // Lock-free sample publication using double-buffered slot swap (safe while audio runs)
    void setSampleBuffer(std::shared_ptr<const engine::WavAudioData> data) {
        const uint32_t nextSlot = (activeSampleSlot_.load(std::memory_order_relaxed) + 1) & 1u;
        sampleSlots_[nextSlot] = std::move(data);
        activeSampleSlot_.store(nextSlot, std::memory_order_release);
    }

    [[nodiscard]] const std::string& samplePath() const noexcept { return samplePath_; }
    void setRootNote(uint8_t rootNote) noexcept { rootNote_ = std::clamp<uint8_t>(rootNote, 0, 127); }
    [[nodiscard]] uint8_t rootNote() const noexcept { return rootNote_; }

    void prepare(double sampleRate, uint32_t /*maxBlockSize*/) override {
        sampleRate_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept override {
        for (auto& v : voices_) v = Voice{};
    }

    [[nodiscard]] uint32_t parameterCount() const noexcept override { return kCount; }

    [[nodiscard]] std::string parameterName(uint32_t index) const override {
        static constexpr const char* kNames[kCount] = {
            "Start", "End", "Attack", "Release", "Loop", "Gain"
        };
        return index < kCount ? kNames[index] : "";
    }

    [[nodiscard]] float getParameter(uint32_t index) const noexcept override {
        return index < kCount ? params_[index] : 0.0f;
    }

    void setParameter(uint32_t index, float normalizedValue) noexcept override {
        if (index < kCount) {
            params_[index] = std::clamp(normalizedValue, 0.0f, 1.0f);
        }
    }

    void process(engine::StereoBuffer& outBuffer,
                 const engine::MidiBlock& midi,
                 uint32_t numFrames) noexcept override {
        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);
        outBuffer.clear(count);

        const uint32_t slot = activeSampleSlot_.load(std::memory_order_acquire);
        const engine::WavAudioData* sample = sampleSlots_[slot].get();
        if (!sample || sample->empty()) {
            return;
        }

        const std::size_t totalFrames = sample->frameCount();
        const double startF = std::clamp(static_cast<double>(params_[kStartTrim]), 0.0, 0.98) * static_cast<double>(totalFrames - 1);
        const double endF   = std::max(startF + 1.0,
                                       std::clamp(static_cast<double>(params_[kEndTrim]), 0.02, 1.0) * static_cast<double>(totalFrames - 1));
        const bool loopOn   = params_[kLoop] >= 0.5f;
        const float sr      = static_cast<float>(sampleRate_);
        const float atkRate = 1.0f / (std::max(0.001f, params_[kAttack] * 1.0f) * sr);
        const float relRate = 1.0f / (std::max(0.005f, params_[kRelease] * 2.0f) * sr);
        const float gain    = params_[kGain];
        const double srRatio = sample->sampleRate / sampleRate_;

        uint32_t evIdx = 0;
        for (uint32_t i = 0; i < count; ++i) {
            while (evIdx < midi.count && midi.events[evIdx].sampleOffset <= i) {
                handleMidi(midi.events[evIdx++], startF, srRatio);
            }

            float sumL = 0.0f;
            float sumR = 0.0f;

            for (auto& v : voices_) {
                if (v.stage == EnvStage::Off) continue;

                if (v.stage == EnvStage::Attack) {
                    v.env += atkRate;
                    if (v.env >= 1.0f) { v.env = 1.0f; v.stage = EnvStage::Hold; }
                } else if (v.stage == EnvStage::Release) {
                    v.env -= relRate * std::max(0.05f, v.releaseStart);
                    if (v.env <= 0.0001f) { v.stage = EnvStage::Off; continue; }
                }

                if (v.playPos >= endF) {
                    if (loopOn) {
                        v.playPos = startF + std::fmod(v.playPos - startF, std::max(1.0, endF - startF));
                    } else {
                        v.stage = EnvStage::Off;
                        continue;
                    }
                }

                const std::size_t idx0 = static_cast<std::size_t>(v.playPos);
                const std::size_t idx1 = std::min(idx0 + 1, totalFrames - 1);
                const float frac = static_cast<float>(v.playPos - static_cast<double>(idx0));

                const float sL = sample->left[idx0]  + (sample->left[idx1]  - sample->left[idx0])  * frac;
                const float sR = sample->right[idx0] + (sample->right[idx1] - sample->right[idx0]) * frac;

                const float scale = v.env * v.velocity * gain;
                sumL += sL * scale;
                sumR += sR * scale;

                v.playPos += v.playbackRate;
            }

            outBuffer.left[i]  = sumL;
            outBuffer.right[i] = sumR;
        }
    }

private:
    enum class EnvStage : uint8_t { Off, Attack, Hold, Release };

    struct Voice {
        uint8_t  note         = 60;
        float    velocity     = 1.0f;
        double   playPos      = 0.0;
        double   playbackRate = 1.0;
        float    env          = 0.0f;
        float    releaseStart = 1.0f;
        EnvStage stage        = EnvStage::Off;
        uint64_t age          = 0;
    };

    void handleMidi(const engine::MidiEvent& ev, double startFrame, double srRatio) noexcept {
        if (ev.type() == engine::MidiType::NoteOn && ev.data2 > 0) {
            Voice* chosen = nullptr;
            for (auto& v : voices_) {
                if (v.stage == EnvStage::Off) { chosen = &v; break; }
            }
            if (!chosen) {
                chosen = &voices_[0];
                for (auto& v : voices_) {
                    if (v.age < chosen->age) chosen = &v;
                }
            }
            const double semitones = static_cast<double>(ev.data1) - static_cast<double>(rootNote_);
            chosen->note         = ev.data1;
            chosen->velocity     = static_cast<float>(ev.data2) / 127.0f;
            chosen->playPos      = startFrame;
            chosen->playbackRate = std::pow(2.0, semitones / 12.0) * srRatio;
            chosen->env          = 0.0f;
            chosen->stage        = EnvStage::Attack;
            chosen->age          = ++ageCounter_;
        } else if (ev.type() == engine::MidiType::NoteOff ||
                   (ev.type() == engine::MidiType::NoteOn && ev.data2 == 0)) {
            for (auto& v : voices_) {
                if (v.note == ev.data1 && v.stage != EnvStage::Off && v.stage != EnvStage::Release) {
                    v.releaseStart = v.env;
                    v.stage = EnvStage::Release;
                }
            }
        }
    }

    double sampleRate_ = 48000.0;
    uint8_t rootNote_  = 60;
    std::string samplePath_;
    std::string sampleName_;
    std::array<float, kCount> params_{};
    std::array<std::shared_ptr<const engine::WavAudioData>, 2> sampleSlots_{};
    std::atomic<uint32_t> activeSampleSlot_{0};
    std::array<Voice, 8> voices_{};
    uint64_t ageCounter_ = 0;
};

} // namespace prgt::host
