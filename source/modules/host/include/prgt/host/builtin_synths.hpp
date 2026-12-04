// File: modules/host/include/prgt/host/builtin_synths.hpp
// Purpose: Original built-in PrGt Native instruments (SubSynth poly-synth & PulseDrum procedural kit)
#pragma once

#include "prgt/host/native_plugin.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace prgt::host {

class SubSynthPlugin final : public INativePlugin {
public:
    enum Param : uint32_t {
        kCutoff    = 0,
        kResonance = 1,
        kAttack    = 2,
        kDecay     = 3,
        kSustain   = 4,
        kRelease   = 5,
        kDetune    = 6,
        kGain      = 7,
        kCount     = 8
    };

    SubSynthPlugin() {
        params_[kCutoff]    = 0.72f;
        params_[kResonance] = 0.25f;
        params_[kAttack]    = 0.02f;
        params_[kDecay]     = 0.28f;
        params_[kSustain]   = 0.60f;
        params_[kRelease]   = 0.25f;
        params_[kDetune]    = 0.18f;
        params_[kGain]      = 0.55f;
    }

    [[nodiscard]] std::string pluginId() const override { return "prgt.native.subsynth"; }
    [[nodiscard]] std::string displayName() const override { return "PrGt SubSynth"; }
    [[nodiscard]] bool isInstrument() const noexcept override { return true; }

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
            "Cutoff", "Resonance", "Attack", "Decay", "Sustain", "Release", "Detune", "Gain"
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

        const float sr = static_cast<float>(sampleRate_);
        const float atkRate = 1.0f / (std::max(0.002f, params_[kAttack] * 1.2f) * sr);
        const float decRate = 1.0f / (std::max(0.01f,  params_[kDecay]  * 1.8f) * sr);
        const float relRate = 1.0f / (std::max(0.01f,  params_[kRelease]* 2.0f) * sr);
        const float sustain = params_[kSustain];
        const float cutoffHz = 90.0f * std::pow(160.0f, params_[kCutoff]);
        const float f = std::clamp(2.0f * 3.14159265f * cutoffHz / sr, 0.01f, 0.85f);
        const float fb = params_[kResonance] * 3.2f;
        const float detuneRatio = 1.0f + params_[kDetune] * 0.012f;
        const float gain = params_[kGain] * 0.35f;

        uint32_t evIdx = 0;
        for (uint32_t i = 0; i < count; ++i) {
            while (evIdx < midi.count && midi.events[evIdx].sampleOffset <= i) {
                handleMidi(midi.events[evIdx++]);
            }

            float sumL = 0.0f;
            float sumR = 0.0f;

            for (auto& v : voices_) {
                if (v.stage == EnvStage::Off) continue;

                switch (v.stage) {
                    case EnvStage::Attack:
                        v.env += atkRate;
                        if (v.env >= 1.0f) { v.env = 1.0f; v.stage = EnvStage::Decay; }
                        break;
                    case EnvStage::Decay:
                        v.env -= decRate * (1.0f - sustain);
                        if (v.env <= sustain) { v.env = sustain; v.stage = EnvStage::Sustain; }
                        break;
                    case EnvStage::Sustain:
                        v.env = sustain;
                        break;
                    case EnvStage::Release:
                        v.env -= relRate * std::max(0.05f, v.releaseStart);
                        if (v.env <= 0.0001f) { v.env = 0.0f; v.stage = EnvStage::Off; continue; }
                        break;
                    case EnvStage::Off:
                        continue;
                }

                v.phase1 += v.phaseInc;
                if (v.phase1 >= 1.0f) v.phase1 -= 1.0f;
                v.phase2 += v.phaseInc * detuneRatio;
                if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;

                const float saw1 = 2.0f * v.phase1 - 1.0f;
                const float saw2 = 2.0f * v.phase2 - 1.0f;
                const float raw  = 0.5f * (saw1 + saw2);

                const float input = raw - fb * v.lp2;
                v.lp1 += f * (input - v.lp1);
                v.lp2 += f * (v.lp1 - v.lp2);

                const float sample = v.lp2 * v.env * v.velocity * gain;
                sumL += sample * (0.9f + 0.1f * saw1);
                sumR += sample * (0.9f + 0.1f * saw2);
            }

            outBuffer.left[i]  = sumL;
            outBuffer.right[i] = sumR;
        }

        while (evIdx < midi.count) {
            handleMidi(midi.events[evIdx++]);
        }
    }

private:
    enum class EnvStage : uint8_t { Off, Attack, Decay, Sustain, Release };

    struct Voice {
        uint8_t  note         = 0;
        float    velocity     = 0.0f;
        float    phase1       = 0.0f;
        float    phase2       = 0.0f;
        float    phaseInc     = 0.0f;
        float    env          = 0.0f;
        float    releaseStart = 0.0f;
        float    lp1          = 0.0f;
        float    lp2          = 0.0f;
        EnvStage stage        = EnvStage::Off;
        uint64_t age          = 0;
    };

    void handleMidi(const engine::MidiEvent& ev) noexcept {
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
            const double freq = 440.0 * std::pow(2.0, (static_cast<double>(ev.data1) - 69.0) / 12.0);
            chosen->note = ev.data1;
            chosen->velocity = static_cast<float>(ev.data2) / 127.0f;
            chosen->phaseInc = static_cast<float>(freq / sampleRate_);
            chosen->phase1 = 0.0f;
            chosen->phase2 = 0.17f;
            chosen->lp1 = 0.0f;
            chosen->lp2 = 0.0f;
            chosen->stage = EnvStage::Attack;
            chosen->age = ++ageCounter_;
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
    std::array<float, kCount> params_{};
    std::array<Voice, 8> voices_{};
    uint64_t ageCounter_ = 0;
};

class PulseDrumPlugin final : public INativePlugin {
public:
    enum class DrumVoiceType : uint8_t { Kick, Snare, ClosedHat, Clap };

    explicit PulseDrumPlugin(DrumVoiceType voiceType = DrumVoiceType::Kick)
        : voiceType_(voiceType) {
        params_[0] = 0.5f;
        params_[1] = 0.5f;
        params_[2] = 0.85f;
    }

    [[nodiscard]] DrumVoiceType voiceType() const noexcept { return voiceType_; }

    [[nodiscard]] std::string pluginId() const override {
        switch (voiceType_) {
            case DrumVoiceType::Kick:      return "prgt.native.kick";
            case DrumVoiceType::Snare:     return "prgt.native.snare";
            case DrumVoiceType::ClosedHat: return "prgt.native.hihat";
            case DrumVoiceType::Clap:      return "prgt.native.clap";
        }
        return "prgt.native.pulsedrum";
    }

    [[nodiscard]] std::string displayName() const override {
        switch (voiceType_) {
            case DrumVoiceType::Kick:      return "PrGt Kick";
            case DrumVoiceType::Snare:     return "PrGt Snare";
            case DrumVoiceType::ClosedHat: return "PrGt HiHat";
            case DrumVoiceType::Clap:      return "PrGt Clap";
        }
        return "PrGt Drum";
    }

    [[nodiscard]] bool isInstrument() const noexcept override { return true; }

    void prepare(double sampleRate, uint32_t /*maxBlockSize*/) override {
        sampleRate_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept override {
        active_ = false;
        timeSec_ = 0.0f;
        phase_ = 0.0f;
        hpPrevIn_ = 0.0f;
        hpPrevOut_ = 0.0f;
    }

    [[nodiscard]] uint32_t parameterCount() const noexcept override { return 3; }

    [[nodiscard]] std::string parameterName(uint32_t index) const override {
        if (index == 0) return "Tone";
        if (index == 1) return "Decay";
        if (index == 2) return "Gain";
        return "";
    }

    [[nodiscard]] float getParameter(uint32_t index) const noexcept override {
        return index < 3 ? params_[index] : 0.0f;
    }

    void setParameter(uint32_t index, float normalizedValue) noexcept override {
        if (index < 3) params_[index] = std::clamp(normalizedValue, 0.0f, 1.0f);
    }

    void process(engine::StereoBuffer& outBuffer,
                 const engine::MidiBlock& midi,
                 uint32_t numFrames) noexcept override {
        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);
        outBuffer.clear(count);

        const float dt = 1.0f / static_cast<float>(sampleRate_);
        const float tone = params_[0];
        const float decayParam = params_[1];
        const float gain = params_[2];

        uint32_t evIdx = 0;
        for (uint32_t i = 0; i < count; ++i) {
            while (evIdx < midi.count && midi.events[evIdx].sampleOffset <= i) {
                const auto& ev = midi.events[evIdx++];
                if (ev.type() == engine::MidiType::NoteOn && ev.data2 > 0) {
                    active_ = true;
                    timeSec_ = 0.0f;
                    phase_ = 0.0f;
                    velocity_ = static_cast<float>(ev.data2) / 127.0f;
                }
            }

            if (!active_) continue;

            float sample = 0.0f;
            const float noise = nextNoise();

            switch (voiceType_) {
                case DrumVoiceType::Kick: {
                    const float baseHz = 42.0f + tone * 32.0f;
                    const float pitchEnv = std::exp(-timeSec_ * 42.0f);
                    const float freq = baseHz + 150.0f * pitchEnv;
                    phase_ += freq * dt;
                    if (phase_ >= 1.0f) phase_ -= 1.0f;
                    const float ampEnv = std::exp(-timeSec_ / (0.14f + decayParam * 0.45f));
                    const float click = noise * std::exp(-timeSec_ * 350.0f) * 0.25f;
                    sample = (std::sin(phase_ * 6.2831853f) * ampEnv + click) * 0.95f;
                    if (ampEnv < 0.0005f) active_ = false;
                    break;
                }
                case DrumVoiceType::Snare: {
                    const float bodyHz = 165.0f + tone * 90.0f;
                    phase_ += bodyHz * dt;
                    if (phase_ >= 1.0f) phase_ -= 1.0f;
                    const float body = std::sin(phase_ * 6.2831853f) * std::exp(-timeSec_ * 26.0f);
                    const float snapEnv = std::exp(-timeSec_ / (0.06f + decayParam * 0.18f));
                    const float hp = highpass(noise, 0.82f);
                    sample = (body * 0.45f + hp * snapEnv * 0.65f);
                    if (snapEnv < 0.0005f) active_ = false;
                    break;
                }
                case DrumVoiceType::ClosedHat: {
                    const float env = std::exp(-timeSec_ / (0.02f + decayParam * 0.09f));
                    const float hp = highpass(noise, 0.91f - tone * 0.12f);
                    sample = hp * env * 0.65f;
                    if (env < 0.0005f) active_ = false;
                    break;
                }
                case DrumVoiceType::Clap: {
                    float burst = 0.0f;
                    if (timeSec_ < 0.011f)      burst = 1.0f;
                    else if (timeSec_ < 0.022f) burst = 0.85f;
                    else if (timeSec_ < 0.034f) burst = 0.95f;
                    const float tail = std::exp(-std::max(0.0f, timeSec_ - 0.03f) / (0.07f + decayParam * 0.16f));
                    const float hp = highpass(noise, 0.78f);
                    sample = hp * (burst * 0.5f + tail * 0.65f) * 0.75f;
                    if (timeSec_ > 0.04f && tail < 0.0005f) active_ = false;
                    break;
                }
            }

            const float out = std::tanh(sample * velocity_ * gain);
            outBuffer.left[i]  = out;
            outBuffer.right[i] = out;
            timeSec_ += dt;
        }
    }

private:
    float nextNoise() noexcept {
        rngState_ = rngState_ * 1664525u + 1013904223u;
        return (static_cast<float>((rngState_ >> 8) & 0x00FFFFFFu) / 8388608.0f) - 1.0f;
    }

    float highpass(float in, float coeff) noexcept {
        const float out = coeff * (hpPrevOut_ + in - hpPrevIn_);
        hpPrevIn_ = in;
        hpPrevOut_ = out;
        return out;
    }

    DrumVoiceType voiceType_;
    double sampleRate_ = 48000.0;
    std::array<float, 3> params_{};
    bool active_ = false;
    float timeSec_ = 0.0f;
    float phase_ = 0.0f;
    float velocity_ = 1.0f;
    float hpPrevIn_ = 0.0f;
    float hpPrevOut_ = 0.0f;
    uint32_t rngState_ = 0x13579BDFu;
};

} // namespace prgt::host
