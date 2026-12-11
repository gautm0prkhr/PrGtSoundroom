#pragma once

#include "prgt/host/instrument.hpp"
#include "prgt/mixer/dsp_effects.hpp"
#include <memory>
#include <string>

namespace prgt::vst3 {

// Resolves a .vst3 bundle folder or single-file .vst3 DLL path on Windows
std::string resolveVst3BinaryPath(const std::string& vst3Path);

// Live binary VST3 COM module wrapper (IComponent + IAudioProcessor + IEditController + IPlugView)
class Vst3PluginInstance {
public:
    Vst3PluginInstance();
    ~Vst3PluginInstance();

    bool load(const std::string& vst3Path, double sampleRate, int32_t maxBlockSize, std::string* errOut = nullptr);
    void unload();

    bool isLoaded() const { return loaded_; }
    bool isInstrument() const { return isInstrument_; }
    const std::string& pluginName() const { return pluginName_; }

    void prepare(double sampleRate, int32_t maxBlockSize);
    void pushNoteOn(int32_t pitch, float velocity, int32_t sampleOffset = 0);
    void pushNoteOff(int32_t pitch, int32_t sampleOffset = 0);
    void processStereo(AudioBuffer& buffer, double bpm, bool isEffectMode);

    // Native Win32 IPlugView editor window lifecycle
    bool openEditorWindow(void* parentHwnd);
    void closeEditorWindow();

    // Binary VST3 IBStream state persistence (.vstpreset)
    bool savePresetFile(const std::string& presetPath) const;
    bool loadPresetFile(const std::string& presetPath);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool loaded_ = false;
    bool isInstrument_ = true;
    std::string pluginName_;
};

// Adapts a loaded binary VST3 synthesizer into PrGt's Instrument interface
class Vst3InstrumentAdapter final : public Instrument {
public:
    explicit Vst3InstrumentAdapter(std::unique_ptr<Vst3PluginInstance> instance);
    ~Vst3InstrumentAdapter() override;

    std::string name() const override { return instance_ ? instance_->pluginName() : "VST3 Instrument"; }
    std::string typeName() const override { return "VST3"; }
    void prepare(double sampleRate) override;
    void noteOn(int note, float velocity, float pan, float finePitch, bool slide) override;
    void noteOff(int note) override;
    void allNotesOff() override;
    void render(AudioBuffer& outBuffer) override;

    bool hasNativeEditor() const override { return instance_ && instance_->isLoaded(); }
    bool openNativeEditor(void* parentHwnd) override { return instance_ && instance_->openEditorWindow(parentHwnd); }
    void closeNativeEditor() override { if (instance_) instance_->closeEditorWindow(); }
    bool savePresetState(const std::string& path) const { return instance_ && instance_->savePresetFile(path); }
    bool loadPresetState(const std::string& path) { return instance_ && instance_->loadPresetFile(path); }

private:
    std::unique_ptr<Vst3PluginInstance> instance_;
    AudioBuffer tempBuf_;
};

// Adapts a loaded binary VST3 effect into PrGt's DspEffect interface (Console Deck 10-slot FX rack)
class Vst3EffectAdapter final : public DspEffect {
public:
    explicit Vst3EffectAdapter(std::unique_ptr<Vst3PluginInstance> instance);
    ~Vst3EffectAdapter() override;

    std::string name() const override { return instance_ ? instance_->pluginName() : "VST3 Effect"; }
    std::string category() const override { return "VST3"; }
    void prepare(double sampleRate) override;
    void process(AudioBuffer& buffer, double bpm) override;

    bool hasNativeEditor() const override { return instance_ && instance_->isLoaded(); }
    bool openNativeEditor(void* parentHwnd) override { return instance_ && instance_->openEditorWindow(parentHwnd); }
    void closeNativeEditor() override { if (instance_) instance_->closeEditorWindow(); }
    bool savePresetState(const std::string& path) const { return instance_ && instance_->savePresetFile(path); }
    bool loadPresetState(const std::string& path) { return instance_ && instance_->loadPresetFile(path); }

private:
    std::unique_ptr<Vst3PluginInstance> instance_;
};

} // namespace prgt::vst3
