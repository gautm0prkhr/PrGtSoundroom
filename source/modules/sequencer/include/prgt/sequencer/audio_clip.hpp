// File: modules/sequencer/include/prgt/sequencer/audio_clip.hpp
// Purpose: v0.5 AudioClipAsset container for WAV files or live WASAPI recordings placed on Stage Timeline
#pragma once

#include "prgt/engine/wav_io.hpp"
#include <cstdint>
#include <memory>
#include <string>

namespace prgt::sequencer {

struct AudioClipAsset {
    uint32_t    id         = 0;
    std::string name       = "Audio Recording";
    std::string sourcePath;
    uint32_t    stripIndex = 6; // Default Console Strip for audio tracks
    float       gain       = 1.0f;
    std::shared_ptr<const engine::WavAudioData> audio;
};

} // namespace prgt::sequencer
