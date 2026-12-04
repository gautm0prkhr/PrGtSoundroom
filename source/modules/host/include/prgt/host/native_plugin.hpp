// File: modules/host/include/prgt/host/native_plugin.hpp
// Purpose: PrGt Native DSP plugin interface shared by built-in instruments, Sampler, and VST3 host wrappers
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include "prgt/engine/midi_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace prgt::host {

class INativePlugin {
public:
    virtual ~INativePlugin() = default;

    [[nodiscard]] virtual std::string pluginId() const = 0;
    [[nodiscard]] virtual std::string displayName() const = 0;
    [[nodiscard]] virtual bool isInstrument() const noexcept = 0;

    virtual void prepare(double sampleRate, uint32_t maxBlockSize) = 0;
    virtual void reset() noexcept = 0;

    virtual void process(engine::StereoBuffer& outBuffer,
                         const engine::MidiBlock& midi,
                         uint32_t numFrames) noexcept = 0;

    [[nodiscard]] virtual uint32_t parameterCount() const noexcept = 0;
    [[nodiscard]] virtual std::string parameterName(uint32_t index) const = 0;
    [[nodiscard]] virtual float getParameter(uint32_t index) const noexcept = 0;
    virtual void setParameter(uint32_t index, float normalizedValue) noexcept = 0;

    // Optional native GUI editor support (implemented by VST3 host)
    [[nodiscard]] virtual bool hasEditorWindow() const noexcept { return false; }
    virtual bool openEditorWindow(void* /*parentHwnd*/) { return false; }
    virtual void closeEditorWindow() {}

    // Optional opaque state persistence (used by VST3 presets & .prgt projects)
    virtual bool savePresetState(std::vector<uint8_t>& /*outBytes*/) { return false; }
    virtual bool loadPresetState(const std::vector<uint8_t>& /*bytes*/) { return false; }
};

} // namespace prgt::host
