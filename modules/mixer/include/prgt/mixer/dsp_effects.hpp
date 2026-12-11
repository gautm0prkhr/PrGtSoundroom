#pragma once

#include "prgt/engine/types.hpp"
#include <memory>
#include <string>
#include <vector>

namespace prgt {

class DspEffect {
public:
    virtual ~DspEffect() = default;

    virtual std::string name() const = 0;
    virtual std::string category() const = 0;
    virtual void prepare(double sampleRate) { sampleRate_ = sampleRate; }
    virtual void reset() {}
    virtual void process(AudioBuffer& buffer, double bpm) = 0;

    // Optional native plugin GUI support (for VST3 FX plugins)
    virtual bool hasNativeEditor() const { return false; }
    virtual bool openNativeEditor(void* /*parentHwnd*/) { return false; }
    virtual void closeNativeEditor() {}

    std::vector<ParamSpec>& params() { return params_; }
    const std::vector<ParamSpec>& params() const { return params_; }

    float getParam(size_t index) const {
        return index < params_.size() ? params_[index].value : 0.0f;
    }

    void setParam(size_t index, float v) {
        if (index < params_.size()) {
            params_[index].value = clampf(v, params_[index].minValue, params_[index].maxValue);
        }
    }

    bool setParamByName(const std::string& paramName, float normalized01) {
        for (auto& p : params_) {
            if (p.name == paramName || p.id == paramName) {
                p.value = p.minValue + clampf(normalized01, 0.0f, 1.0f) * (p.maxValue - p.minValue);
                return true;
            }
        }
        return false;
    }

    bool bypassed = false;
    float mix = 1.0f;

protected:
    double sampleRate_ = 48000.0;
    std::vector<ParamSpec> params_;
};

std::vector<std::string> listBuiltInEffects();
std::unique_ptr<DspEffect> createBuiltInEffect(const std::string& effectName, double sampleRate = 48000.0);

} // namespace prgt
