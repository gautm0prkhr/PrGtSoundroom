#pragma once

#include "prgt/engine/types.hpp"
#include "prgt/mixer/analyzer.hpp"
#include "prgt/mixer/dsp_effects.hpp"
#include "prgt/mixer/signal_loom.hpp"
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace prgt {

struct MixerSend {
    int targetTrack = 0;
    float amount = 0.0f;
};

struct MixerTrack {
    std::string name;
    float volume = 0.85f;
    float pan = 0.0f;
    float eqTilt = 0.0f;
    float stereoSeparation = 0.0f;
    bool muted = false;
    bool solo = false;
    bool routeToMaster = true;

    // Sidechain Ducking (e.g., Kick on Track 1 ducks Bass on Track 5)
    int sidechainSourceTrack = 0; // 0 = off, 1..124 = trigger insert track
    float sidechainDepth = 0.0f;  // 0..0.95 ducking amount
    float sidechainEnv = 0.0f;

    float peakL = 0.0f;
    float peakR = 0.0f;
    float tiltLpL = 0.0f;
    float tiltLpR = 0.0f;

    std::array<std::unique_ptr<DspEffect>, kMaxFxSlots> fxSlots;
    std::vector<MixerSend> sends;
    AudioBuffer buffer;
};

class Mixer {
public:
    Mixer();

    void prepare(double sampleRate, size_t maxBlockFrames = 2048);
    void clearTrackBuffers(size_t frames);

    MixerTrack& track(int index);
    const MixerTrack& track(int index) const;

    void setEffect(int trackIndex, int slotIndex, const std::string& effectName);
    void setEffectInstance(int trackIndex, int slotIndex, std::unique_ptr<DspEffect> customFx);
    void clearEffect(int trackIndex, int slotIndex);
    void setSend(int fromTrack, int toTrack, float amount);
    void setSidechain(int targetTrack, int sourceTrack, float depth);
    void applyAutomation(int trackIndex, const std::string& paramName, float normalizedValue);

    SignalLoomGraph& signalLoom() { return signalLoom_; }
    const SignalLoomGraph& signalLoom() const { return signalLoom_; }
    int signalLoomTrack = 6; // Insert track routed through Signal Loom when enabled

    MasteringAnalyzer& analyzer() { return analyzer_; }
    const MasteringAnalyzer& analyzer() const { return analyzer_; }

    void processAndSumToMaster(AudioBuffer& masterOut, double bpm);

private:
    std::array<MixerTrack, kMaxMixerTracks> tracks_;
    SignalLoomGraph signalLoom_;
    MasteringAnalyzer analyzer_;
    double sampleRate_ = 48000.0;
};

} // namespace prgt
