#pragma once

#include "prgt/engine/types.hpp"
#include "prgt/mixer/dsp_effects.hpp"
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace prgt {

class Instrument {
public:
    virtual ~Instrument() = default;

    virtual std::string name() const = 0;
    virtual std::string typeName() const = 0;
    virtual void prepare(double sampleRate) { sampleRate_ = sampleRate; }
    virtual void noteOn(int note, float velocity, float pan, float finePitch, bool slide) = 0;
    virtual void noteOff(int note) = 0;
    virtual void allNotesOff() = 0;
    virtual void render(AudioBuffer& outBuffer) = 0;
    virtual void loadPreset(const std::string& presetName) { activePreset_ = presetName; }

    // Optional stereo buffer ingestion (for PrGt SliceX / PrGt Sampler from Edison)
    virtual bool loadCustomAudio(const std::vector<float>& /*left*/,
                                 const std::vector<float>& /*right*/,
                                 double /*srcSampleRate*/,
                                 const std::string& /*label*/) { return false; }

    // Optional native plugin GUI support (for binary VST3 instruments)
    virtual bool hasNativeEditor() const { return false; }
    virtual bool openNativeEditor(void* /*parentHwnd*/) { return false; }
    virtual void closeNativeEditor() {}

    std::vector<ParamSpec>& params() { return params_; }
    const std::vector<ParamSpec>& params() const { return params_; }
    const std::string& activePreset() const { return activePreset_; }

    float getParam(size_t index) const { return index < params_.size() ? params_[index].value : 0.0f; }
    void setParam(size_t index, float value) {
        if (index < params_.size()) {
            params_[index].value = clampf(value, params_[index].minValue, params_[index].maxValue);
        }
    }

protected:
    double sampleRate_ = 48000.0;
    std::string activePreset_ = "Default";
    std::vector<ParamSpec> params_;
};

std::vector<std::string> listBuiltInInstruments();
std::vector<std::string> listPresetsForInstrument(const std::string& typeName);
std::unique_ptr<Instrument> createBuiltInInstrument(const std::string& typeName,
                                                    const std::string& presetName = "",
                                                    double sampleRate = 48000.0);

struct Vst3PluginInfo {
    std::string name;
    std::string path;
    std::string binaryPath;
    bool isInstrument = true;
};

class PluginHost {
public:
    void prepare(double sampleRate);
    void syncChannels(const std::vector<std::pair<std::string, std::string>>& typeAndPresetList);
    Instrument* getChannelInstrument(size_t channelIndex);
    void setChannelInstrument(size_t channelIndex, const std::string& typeName, const std::string& presetName);
    void setChannelInstrumentInstance(size_t channelIndex, std::unique_ptr<Instrument> inst);
    void removeChannel(size_t channelIndex);

    // Binary VST3 discovery & live COM instantiation
    std::vector<Vst3PluginInfo> scanVst3Directory(const std::string& directoryPath = "C:/Program Files/Common Files/VST3");
    const std::vector<Vst3PluginInfo>& discoveredVst3() const { return discoveredVst3_; }

    std::unique_ptr<Instrument> loadVst3Instrument(const std::string& vst3Path, std::string* errOut = nullptr);
    std::unique_ptr<DspEffect> loadVst3Effect(const std::string& vst3Path, std::string* errOut = nullptr);

    void allNotesOff();

private:
    double sampleRate_ = 48000.0;
    std::vector<std::unique_ptr<Instrument>> instruments_;
    std::vector<Vst3PluginInfo> discoveredVst3_;
};

} // namespace prgt
