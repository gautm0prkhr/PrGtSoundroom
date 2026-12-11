#include "prgt/host/instrument.hpp"
#include "prgt/host/vst3_host.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace prgt {

namespace {

inline float fastNoise(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return (static_cast<float>((state >> 8) & 0x00FFFFFFu) / 8388607.5f) - 1.0f;
}

inline float evalWave(int wave, double phase) {
    const double p = phase - std::floor(phase);
    switch (wave) {
        case 0: return static_cast<float>(std::sin(p * kTwoPi));
        case 1: return static_cast<float>(4.0 * std::fabs(p - 0.5) - 1.0);
        case 2: return static_cast<float>(2.0 * p - 1.0);
        case 3: return p < 0.5 ? 1.0f : -1.0f;
        default: return static_cast<float>(std::sin(p * kTwoPi));
    }
}

struct AdsrState {
    enum Stage { Idle, Attack, Decay, Sustain, Release } stage = Idle;
    float value = 0.0f;
    void trigger() { stage = Attack; }
    void release() { if (stage != Idle) stage = Release; }
    float next(double sr, float atkSec, float decSec, float susLvl, float relSec) {
        switch (stage) {
            case Idle: value = 0.0f; return 0.0f;
            case Attack:
                value += 1.0f / static_cast<float>((std::max)(1.0, sr * atkSec));
                if (value >= 1.0f) { value = 1.0f; stage = Decay; }
                return value;
            case Decay:
                value -= (1.0f - susLvl) / static_cast<float>((std::max)(1.0, sr * decSec));
                if (value <= susLvl) { value = susLvl; stage = Sustain; }
                return value;
            case Sustain:
                value = susLvl; return value;
            case Release:
                value -= (std::max)(0.001f, value) / static_cast<float>((std::max)(1.0, sr * relSec));
                if (value <= 0.0005f) { value = 0.0f; stage = Idle; }
                return value;
        }
        return 0.0f;
    }
};

// 1. PrGt Sampler
class PrGtSampler final : public Instrument {
public:
    PrGtSampler() {
        params_ = {
            {"pitch", "Pitch Shift", "st",  -24.0f,    24.0f,     0.0f,     0.0f},
            {"decay", "Decay",       "s",     0.04f,    2.5f,     0.45f,    0.45f},
            {"tone",  "Tone Filter", "Hz",  200.0f, 18000.0f, 14000.0f, 14000.0f},
            {"drive", "Punch Drive", "x",     1.0f,     4.0f,     1.25f,    1.25f}
        };
        loadPreset("Kick 808");
    }
    std::string name() const override { return "PrGt Sampler (" + activePreset_ + ")"; }
    std::string typeName() const override { return "PrGt Sampler"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        if (!loadedFromFile_) synthesizeSample(activePreset_);
    }
    bool loadCustomAudio(const std::vector<float>& l, const std::vector<float>& r,
                         double, const std::string& label) override {
        if (l.empty()) return false;
        sampleL_ = l;
        sampleR_ = (r.size() == l.size()) ? r : l;
        activePreset_ = label;
        loadedFromFile_ = true;
        return true;
    }
    void loadPreset(const std::string& presetName) override {
        activePreset_ = presetName.empty() ? "Kick 808" : presetName;
        if (std::filesystem::exists(activePreset_) && loadWavFile(activePreset_)) {
            loadedFromFile_ = true; return;
        }
        loadedFromFile_ = false;
        synthesizeSample(activePreset_);
    }
    void noteOn(int note, float velocity, float pan, float finePitch, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.pos = 0.0; v.velocity = velocity; v.pan = pan;
        v.rate = std::pow(2.0f, (static_cast<float>(note - 60) + getParam(0) + finePitch) / 12.0f);
        v.env = 1.0f; v.lpL = v.lpR = 0.0f;
    }
    void noteOff(int) override {}
    void allNotesOff() override { for (auto& v : voices_) v.active = false; }
    void render(AudioBuffer& outBuffer) override {
        if (sampleL_.empty()) return;
        const float drive = getParam(3);
        const float lpA = clampf(static_cast<float>(kTwoPi * getParam(2) / sampleRate_), 0.02f, 0.99f);
        const float decC = std::exp(-1.0f / static_cast<float>((std::max)(0.02, sampleRate_ * getParam(1))));
        for (size_t i = 0; i < outBuffer.frames(); ++i) {
            float mixL = 0.0f, mixR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const size_t idx0 = static_cast<size_t>(v.pos);
                if (idx0 + 1 >= sampleL_.size()) { v.active = false; continue; }
                const float frac = static_cast<float>(v.pos - static_cast<double>(idx0));
                float sL = sampleL_[idx0] * (1.0f - frac) + sampleL_[idx0 + 1] * frac;
                float sR = sampleR_[idx0] * (1.0f - frac) + sampleR_[idx0 + 1] * frac;
                v.lpL += lpA * (sL - v.lpL); v.lpR += lpA * (sR - v.lpR);
                const float oL = std::tanh(v.lpL * drive) * v.velocity * v.env;
                const float oR = std::tanh(v.lpR * drive) * v.velocity * v.env;
                const float pL = std::cos((v.pan + 1.0f) * 0.25f * static_cast<float>(kPi));
                const float pR = std::sin((v.pan + 1.0f) * 0.25f * static_cast<float>(kPi));
                mixL += oL * pL * 1.414f; mixR += oR * pR * 1.414f;
                v.pos += static_cast<double>(v.rate); v.env *= decC;
                if (v.env < 1e-4f) v.active = false;
            }
            outBuffer.left[i] += mixL; outBuffer.right[i] += mixR;
        }
    }
private:
    bool loadWavFile(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        char h[44]; f.read(h, 44);
        if (!f || std::string(h, 4) != "RIFF") return false;
        const uint16_t ch = *reinterpret_cast<uint16_t*>(h + 22);
        const uint16_t bits = *reinterpret_cast<uint16_t*>(h + 34);
        const uint32_t dataSz = *reinterpret_cast<uint32_t*>(h + 40);
        if (bits != 16 || ch == 0 || ch > 2) return false;
        const size_t frames = dataSz / (ch * 2);
        std::vector<int16_t> raw(frames * ch);
        f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(dataSz));
        sampleL_.resize(frames); sampleR_.resize(frames);
        for (size_t i = 0; i < frames; ++i) {
            sampleL_[i] = raw[i * ch] / 32768.0f;
            sampleR_[i] = (ch == 2) ? (raw[i * ch + 1] / 32768.0f) : sampleL_[i];
        }
        return !sampleL_.empty();
    }
    void synthesizeSample(const std::string& preset) {
        const size_t len = static_cast<size_t>(sampleRate_ * 0.85);
        sampleL_.assign(len, 0.0f); sampleR_.assign(len, 0.0f);
        uint32_t rng = 0x51A7F31u; double phase = 0.0;
        if (preset.find("Kick") != std::string::npos) {
            for (size_t i = 0; i < len; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                phase += kTwoPi * (46.0 + 135.0 * std::exp(-t * 34.0)) / sampleRate_;
                const float click = static_cast<float>(std::exp(-t * 280.0)) * fastNoise(rng) * 0.25f;
                sampleL_[i] = sampleR_[i] = std::tanh((static_cast<float>(std::sin(phase) * std::exp(-t * 6.5)) + click) * 1.45f);
            }
        } else if (preset.find("Snare") != std::string::npos) {
            float hp = 0.0f;
            for (size_t i = 0; i < len; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                phase += kTwoPi * (185.0 + 90.0 * std::exp(-t * 45.0)) / sampleRate_;
                const float tone = static_cast<float>(std::sin(phase) * std::exp(-t * 24.0)) * 0.55f;
                const float n = fastNoise(rng); hp = 0.82f * (hp + n);
                const float wire = (n - hp * 0.5f) * static_cast<float>(std::exp(-t * 16.0)) * 0.80f;
                sampleL_[i] = std::tanh((tone + wire) * 1.3f);
                sampleR_[i] = std::tanh((tone + wire * 0.96f) * 1.3f);
            }
        } else if (preset.find("Hat") != std::string::npos) {
            float prev = 0.0f;
            for (size_t i = 0; i < len; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                const float n = fastNoise(rng), hp = n - prev * 0.92f; prev = n;
                const float env = static_cast<float>(std::exp(-t * 46.0));
                sampleL_[i] = hp * env * 0.72f;
                sampleR_[i] = (hp * 0.95f + fastNoise(rng) * 0.05f) * env * 0.72f;
            }
        } else {
            for (size_t i = 0; i < len; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                float burst = (t < 0.012) ? 1.0f : (t > 0.014 && t < 0.026) ? 0.9f
                            : (t > 0.028 && t < 0.042) ? 0.85f : static_cast<float>(std::exp(-(t - 0.042) * 18.0));
                sampleL_[i] = std::tanh(fastNoise(rng) * burst * 0.95f);
                sampleR_[i] = std::tanh(fastNoise(rng) * burst * 0.95f);
            }
        }
    }
    struct Voice { bool active = false; int note = 60; double pos = 0.0; float rate = 1.0f, velocity = 1.0f, pan = 0.0f, env = 1.0f, lpL = 0.0f, lpR = 0.0f; };
    std::array<Voice, 12> voices_{}; size_t nextVoice_ = 0;
    std::vector<float> sampleL_, sampleR_; bool loadedFromFile_ = false;
};

// 2. PrGt 3xOsc
class PrGt3xOsc final : public Instrument {
public:
    PrGt3xOsc() {
        params_ = {
            {"osc1_wave", "Osc 1 Wave",    "",    0.0f,     3.0f,    2.0f,    2.0f},
            {"osc2_wave", "Osc 2 Wave",    "",    0.0f,     3.0f,    2.0f,    2.0f},
            {"osc3_wave", "Osc 3 Wave",    "",    0.0f,     3.0f,    0.0f,    0.0f},
            {"detune",    "Stereo Detune", "ct",  0.0f,    35.0f,   11.0f,   11.0f},
            {"cutoff",    "LPF Cutoff",    "Hz", 80.0f, 16000.0f, 3800.0f, 3800.0f},
            {"attack",    "Attack",        "s",   0.002f,   1.5f,    0.008f,  0.008f},
            {"release",   "Release",       "s",   0.01f,    2.5f,    0.22f,   0.22f}
        };
        activePreset_ = "Obsidian Saw";
    }
    std::string name() const override { return "PrGt 3xOsc"; }
    std::string typeName() const override { return "PrGt 3xOsc"; }
    void loadPreset(const std::string& p) override {
        activePreset_ = p;
        if (p == "Sub Pure") { setParam(0, 0); setParam(1, 1); setParam(2, 0); setParam(3, 2); setParam(4, 900); }
        else if (p == "Amber Pad") { setParam(0, 2); setParam(1, 1); setParam(2, 3); setParam(3, 18); setParam(4, 2400); setParam(5, 0.35f); setParam(6, 0.85f); }
    }
    void noteOn(int note, float vel, float pan, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.pan = pan; v.p1 = v.p2 = v.p3 = 0.0; v.lpL = v.lpR = 0.0f; v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        const int w1 = static_cast<int>(std::round(getParam(0))), w2 = static_cast<int>(std::round(getParam(1))), w3 = static_cast<int>(std::round(getParam(2)));
        const float det = std::pow(2.0f, getParam(3) / 1200.0f);
        const float lpA = clampf(static_cast<float>(kTwoPi * getParam(4) / sampleRate_), 0.01f, 0.95f);
        const float atk = getParam(5), rel = getParam(6);
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, atk, 0.18f, 0.72f, rel);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                const float o1 = evalWave(w1, v.p1), o2 = evalWave(w2, v.p2), o3 = evalWave(w3, v.p3);
                v.p1 += (v.freq * det) / sampleRate_;
                v.p2 += (v.freq / det) / sampleRate_;
                v.p3 += (v.freq * 0.5) / sampleRate_;
                if (v.p1 >= 1.0) v.p1 -= 1.0;
                if (v.p2 >= 1.0) v.p2 -= 1.0;
                if (v.p3 >= 1.0) v.p3 -= 1.0;
                v.lpL += lpA * ((o1 * 0.45f + o2 * 0.25f + o3 * 0.30f) - v.lpL);
                v.lpR += lpA * ((o2 * 0.45f + o1 * 0.25f + o3 * 0.30f) - v.lpR);
                sL += v.lpL * env * v.velocity * 0.32f; sR += v.lpR * env * v.velocity * 0.32f;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 440.0f, velocity = 0.8f, pan = 0.0f; double p1 = 0, p2 = 0, p3 = 0; float lpL = 0, lpR = 0; AdsrState adsr; };
    std::array<Voice, 16> voices_{}; size_t nextVoice_ = 0;
};

// 3. PrGt Flex
class PrGtFlex final : public Instrument {
public:
    PrGtFlex() {
        params_ = {
            {"cutoff", "Macro Cutoff", "Hz", 120.0f, 14000.0f, 3400.0f, 3400.0f},
            {"detune", "Macro Unison", "ct",   0.0f,    30.0f,   12.0f,   12.0f},
            {"decay",  "Macro Decay",  "s",    0.05f,    2.0f,    0.45f,   0.45f},
            {"warmth", "Macro Warmth", "%",    0.0f,     1.0f,    0.35f,   0.35f}
        };
        loadPreset("Amber Pluck");
    }
    std::string name() const override { return "PrGt Flex (" + activePreset_ + ")"; }
    std::string typeName() const override { return "PrGt Flex"; }
    void loadPreset(const std::string& p) override {
        activePreset_ = p.empty() ? "Amber Pluck" : p;
        if (activePreset_ == "Obsidian Pad") { setParam(0, 1900); setParam(1, 20); setParam(2, 1.4f); setParam(3, 0.55f); }
        else if (activePreset_ == "FM Bell") { setParam(0, 9000); setParam(1, 4); setParam(2, 0.9f); setParam(3, 0.25f); }
        else { setParam(0, 4200); setParam(1, 10); setParam(2, 0.42f); setParam(3, 0.35f); }
    }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.pA = v.pB = v.pMod = 0.0; v.lpL = v.lpR = 0.0f; v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        const float cut = getParam(0), det = std::pow(2.0f, getParam(1) / 1200.0f), dec = getParam(2), warmth = getParam(3);
        const bool isBell = (activePreset_ == "FM Bell");
        const float atk = (activePreset_ == "Obsidian Pad") ? 0.25f : 0.005f;
        const float sus = (activePreset_ == "Obsidian Pad") ? 0.80f : 0.25f;
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, atk, dec, sus, 0.35f);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                float oL, oR;
                if (isBell) {
                    const float mod = static_cast<float>(std::sin(v.pMod * kTwoPi)) * (2.2f * env);
                    oL = static_cast<float>(std::sin(v.pA * kTwoPi + mod));
                    oR = static_cast<float>(std::sin(v.pB * kTwoPi + mod));
                } else {
                    oL = 0.6f * evalWave(2, v.pA) + 0.4f * evalWave(1, v.pB);
                    oR = 0.6f * evalWave(2, v.pB) + 0.4f * evalWave(1, v.pA);
                }
                v.pA += (v.freq * det) / sampleRate_;
                v.pB += (v.freq / det) / sampleRate_;
                v.pMod += (v.freq * 3.5) / sampleRate_;
                if (v.pA >= 1.0) v.pA -= 1.0;
                if (v.pB >= 1.0) v.pB -= 1.0;
                if (v.pMod >= 1.0) v.pMod -= 1.0;
                const float dynCut = clampf(cut * (0.35f + 0.9f * env), 80.0f, static_cast<float>(sampleRate_ * 0.44));
                const float alpha = clampf(static_cast<float>(kTwoPi * dynCut / sampleRate_), 0.01f, 0.96f);
                v.lpL += alpha * (oL - v.lpL); v.lpR += alpha * (oR - v.lpR);
                const float drv = 1.0f + warmth * 2.0f;
                sL += std::tanh(v.lpL * drv) * env * v.velocity * 0.28f;
                sR += std::tanh(v.lpR * drv) * env * v.velocity * 0.28f;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 220.0f, velocity = 0.8f; double pA = 0, pB = 0, pMod = 0; float lpL = 0, lpR = 0; AdsrState adsr; };
    std::array<Voice, 16> voices_{}; size_t nextVoice_ = 0;
};

// 4. PrGt Bassline
class PrGtBassline final : public Instrument {
public:
    PrGtBassline() {
        params_ = {
            {"wave",   "Saw / Square",  "",   0.0f,    1.0f,   0.35f,  0.35f},
            {"cutoff", "Filter Cutoff", "Hz", 60.0f, 6000.0f, 650.0f, 650.0f},
            {"res",    "Resonance",     "%",  0.0f,    0.85f,  0.35f,  0.35f},
            {"glide",  "Slide Speed",   "ms", 5.0f,  250.0f,  45.0f,  45.0f},
            {"drive",  "Sub Drive",     "x",  1.0f,    5.0f,   1.8f,   1.8f}
        };
        activePreset_ = "Acid Sub";
    }
    std::string name() const override { return "PrGt Bassline"; }
    std::string typeName() const override { return "PrGt Bassline"; }
    void noteOn(int note, float vel, float, float fp, bool slide) override {
        targetFreq_ = midiNoteToFreq(static_cast<float>(note) + fp);
        if (!slide || currentFreq_ <= 1.0f || adsr_.stage == AdsrState::Idle) {
            currentFreq_ = targetFreq_; adsr_.trigger();
        }
        velocity_ = vel; activeNote_ = note;
    }
    void noteOff(int note) override { if (note == activeNote_) adsr_.release(); }
    void allNotesOff() override { adsr_.stage = AdsrState::Idle; }
    void render(AudioBuffer& out) override {
        const float mixSq = getParam(0), baseCut = getParam(1), res = getParam(2), drive = getParam(4);
        const float glideA = clampf(1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * (getParam(3) * 0.001))), 0.0005f, 1.0f);
        for (size_t i = 0; i < out.frames(); ++i) {
            const float env = adsr_.next(sampleRate_, 0.004f, 0.25f, 0.65f, 0.14f);
            if (adsr_.stage == AdsrState::Idle) continue;
            currentFreq_ += (targetFreq_ - currentFreq_) * glideA;
            phase_ += currentFreq_ / sampleRate_;
            if (phase_ >= 1.0) phase_ -= 1.0;
            const float osc = (evalWave(2, phase_) * (1.0f - mixSq) + evalWave(3, phase_) * mixSq) * 0.55f + evalWave(0, phase_) * 0.55f;
            const float cut = clampf(baseCut * (0.4f + 1.8f * env), 50.0f, static_cast<float>(sampleRate_ * 0.42));
            const float f = clampf(static_cast<float>(kTwoPi * cut / sampleRate_), 0.01f, 0.85f);
            lp1_ += f * ((osc - res * 3.2f * lp2_) - lp1_);
            lp2_ += f * (lp1_ - lp2_);
            const float y = std::tanh(lp2_ * drive) * env * velocity_ * 0.55f;
            out.left[i] += y; out.right[i] += y;
        }
    }
private:
    float currentFreq_ = 55.0f, targetFreq_ = 55.0f, velocity_ = 0.85f, lp1_ = 0.0f, lp2_ = 0.0f;
    int activeNote_ = -1; double phase_ = 0.0; AdsrState adsr_;
};

// 5. PrGt Sytrus Engine
class PrGtSytrusEngine final : public Instrument {
public:
    PrGtSytrusEngine() {
        params_ = {
            {"ratio",   "Mod Ratio", "x",  0.5f, 8.0f, 2.0f,  2.0f},
            {"fm_idx",  "FM Index",  "",   0.0f, 6.0f, 1.8f,  1.8f},
            {"sub_mix", "Op3 Sub",   "%",  0.0f, 1.0f, 0.30f, 0.30f},
            {"release", "Release",   "s",  0.02f, 2.0f, 0.35f, 0.35f}
        };
        activePreset_ = "Obsidian FM";
    }
    std::string name() const override { return "PrGt Sytrus Engine"; }
    std::string typeName() const override { return "PrGt Sytrus Engine"; }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.pCar = v.pMod = v.pSub = 0.0; v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        const float ratio = getParam(0), fmIdx = getParam(1), subMix = getParam(2), rel = getParam(3);
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, 0.004f, 0.30f, 0.55f, rel);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                const float mod = static_cast<float>(std::sin(v.pMod * kTwoPi)) * fmIdx * env;
                const float cL = static_cast<float>(std::sin(v.pCar * kTwoPi + mod));
                const float cR = static_cast<float>(std::sin(v.pCar * kTwoPi + mod * 1.03f));
                const float sub = static_cast<float>(std::sin(v.pSub * kTwoPi)) * subMix;
                v.pCar += v.freq / sampleRate_;
                v.pMod += (v.freq * ratio) / sampleRate_;
                v.pSub += (v.freq * 0.5) / sampleRate_;
                if (v.pCar >= 1.0) v.pCar -= 1.0;
                if (v.pMod >= 1.0) v.pMod -= 1.0;
                if (v.pSub >= 1.0) v.pSub -= 1.0;
                sL += (cL + sub) * env * v.velocity * 0.25f; sR += (cR + sub) * env * v.velocity * 0.25f;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 440.0f, velocity = 0.8f; double pCar = 0, pMod = 0, pSub = 0; AdsrState adsr; };
    std::array<Voice, 12> voices_{}; size_t nextVoice_ = 0;
};

// 6. PrGt Keys
class PrGtKeys final : public Instrument {
public:
    PrGtKeys() {
        params_ = {
            {"tine",    "Hammer / Tine", "%", 0.0f, 1.0f, 0.45f, 0.45f},
            {"decay",   "Damper Decay",  "s", 0.2f, 3.0f, 1.15f, 1.15f},
            {"tremolo", "Stereo Trem",   "%", 0.0f, 1.0f, 0.20f, 0.20f}
        };
        activePreset_ = "Obsidian Rhodes";
    }
    std::string name() const override { return "PrGt Keys"; }
    std::string typeName() const override { return "PrGt Keys"; }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.p1 = v.p2 = v.p3 = 0.0; v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        const float tine = getParam(0), decay = getParam(1), trem = getParam(2);
        for (size_t i = 0; i < out.frames(); ++i) {
            tremPhase_ += kTwoPi * 4.5 / sampleRate_;
            if (tremPhase_ > kTwoPi) tremPhase_ -= kTwoPi;
            const float tL = 1.0f - trem * (0.5f + 0.5f * std::sin(static_cast<float>(tremPhase_)));
            const float tR = 1.0f - trem * (0.5f - 0.5f * std::sin(static_cast<float>(tremPhase_)));
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, 0.003f, decay, 0.15f, 0.28f);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                const float f1 = static_cast<float>(std::sin(v.p1 * kTwoPi));
                const float f2 = static_cast<float>(std::sin(v.p2 * kTwoPi)) * 0.28f * env;
                const float f3 = static_cast<float>(std::sin(v.p3 * kTwoPi)) * tine * env * env;
                v.p1 += v.freq / sampleRate_;
                v.p2 += (v.freq * 2.0) / sampleRate_;
                v.p3 += (v.freq * 7.0) / sampleRate_;
                if (v.p1 >= 1.0) v.p1 -= 1.0;
                if (v.p2 >= 1.0) v.p2 -= 1.0;
                if (v.p3 >= 1.0) v.p3 -= 1.0;
                const float sample = (f1 + f2 + f3) * env * v.velocity * 0.30f;
                sL += sample * tL; sR += sample * tR;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 440.0f, velocity = 0.8f; double p1 = 0, p2 = 0, p3 = 0; AdsrState adsr; };
    std::array<Voice, 16> voices_{}; size_t nextVoice_ = 0; double tremPhase_ = 0.0;
};

// 7. PrGt Harmor (32-Partial Additive / Resynthesis Synthesizer with Prism, Phaser, Pluck & Unison)
class PrGtHarmor final : public Instrument {
public:
    static constexpr int kPartials = 32;

    PrGtHarmor() {
        params_ = {
            {"tilt",    "Harmonic Tilt",  "",  -1.5f, 1.5f, 0.0f,  0.0f},
            {"prism",   "Prism Warp",     "",  -0.6f, 0.6f, 0.05f, 0.05f},
            {"phaser",  "Spectral Phaser","%",  0.0f, 1.0f, 0.45f, 0.45f},
            {"pluck",   "Pluck Damping",  "%",  0.0f, 1.0f, 0.35f, 0.35f},
            {"unison",  "Unison Detune",  "ct", 0.0f, 35.0f, 14.0f, 14.0f},
            {"cutoff",  "Harmonic Cut",   "%",  0.1f, 1.0f, 0.82f, 0.82f}
        };
        loadPreset("Obsidian Additive");
    }

    std::string name() const override { return "PrGt Harmor (" + activePreset_ + ")"; }
    std::string typeName() const override { return "PrGt Harmor"; }

    void loadPreset(const std::string& p) override {
        activePreset_ = p.empty() ? "Obsidian Additive" : p;
        if (activePreset_ == "Amber Prism") {
            setParam(0, 0.45f); setParam(1, 0.28f); setParam(2, 0.70f);
            setParam(3, 0.65f); setParam(4, 18.0f); setParam(5, 0.90f);
        } else if (activePreset_ == "Resynth Choir") {
            setParam(0, -0.35f); setParam(1, 0.02f); setParam(2, 0.85f);
            setParam(3, 0.12f); setParam(4, 24.0f); setParam(5, 0.65f);
        } else {
            setParam(0, 0.10f); setParam(1, 0.04f); setParam(2, 0.45f);
            setParam(3, 0.35f); setParam(4, 14.0f); setParam(5, 0.82f);
        }
    }

    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_];
        nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true;
        v.note = note;
        v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel;
        v.ageSec = 0.0f;
        v.phasesL.fill(0.0);
        v.phasesR.fill(0.0);
        v.adsr.trigger();
    }

    void noteOff(int note) override {
        for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release();
    }

    void allNotesOff() override {
        for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; }
    }

    void render(AudioBuffer& out) override {
        const float tilt = getParam(0);
        const float prism = getParam(1);
        const float phaserAmt = getParam(2);
        const float pluck = getParam(3);
        const float det = std::pow(2.0f, getParam(4) / 1200.0f);
        const float cutLimit = getParam(5) * static_cast<float>(sampleRate_ * 0.44);
        const float dt = 1.0f / static_cast<float>(sampleRate_);
        const float atk = (activePreset_ == "Resynth Choir") ? 0.18f : 0.006f;
        const float rel = (activePreset_ == "Resynth Choir") ? 0.75f : 0.30f;

        for (size_t i = 0; i < out.frames(); ++i) {
            phaserLfo_ += kTwoPi * 0.45 / sampleRate_;
            if (phaserLfo_ > kTwoPi) phaserLfo_ -= kTwoPi;
            const float phOffset = static_cast<float>(phaserLfo_);

            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, atk, 0.35f, 0.68f, rel);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                v.ageSec += dt;

                float sumL = 0.0f, sumR = 0.0f;
                for (int h = 0; h < kPartials; ++h) {
                    const float k = static_cast<float>(h + 1);
                    // Prism warps upper harmonic frequencies non-linearly
                    const float warpedK = (h == 0) ? 1.0f : std::pow(k, 1.0f + prism * 0.25f);
                    const float fH = v.freq * warpedK;
                    if (fH >= cutLimit) break;

                    // Spectral amplitude shaping: 1/k saw slope + tilt + phaser comb + pluck decay
                    float amp = std::pow(k, -1.0f + tilt * 0.45f);
                    if (phaserAmt > 0.01f) {
                        const float notch = 0.5f + 0.5f * std::cos(k * 0.65f + phOffset);
                        amp *= (1.0f - phaserAmt * 0.85f * (1.0f - notch));
                    }
                    if (pluck > 0.01f) {
                        amp *= std::exp(-v.ageSec * pluck * k * 0.9f);
                    }

                    v.phasesL[h] += (fH * det) / sampleRate_;
                    v.phasesR[h] += (fH / det) / sampleRate_;
                    if (v.phasesL[h] >= 1.0) v.phasesL[h] -= 1.0;
                    if (v.phasesR[h] >= 1.0) v.phasesR[h] -= 1.0;

                    sumL += static_cast<float>(std::sin(v.phasesL[h] * kTwoPi)) * amp;
                    sumR += static_cast<float>(std::sin(v.phasesR[h] * kTwoPi)) * amp;
                }

                sL += std::tanh(sumL * 0.32f) * env * v.velocity * 0.34f;
                sR += std::tanh(sumR * 0.32f) * env * v.velocity * 0.34f;
            }
            out.left[i] += sL;
            out.right[i] += sR;
        }
    }

private:
    struct Voice {
        bool active = false;
        int note = 60;
        float freq = 220.0f;
        float velocity = 0.8f;
        float ageSec = 0.0f;
        std::array<double, kPartials> phasesL{};
        std::array<double, kPartials> phasesR{};
        AdsrState adsr;
    };
    std::array<Voice, 10> voices_{};
    size_t nextVoice_ = 0;
    double phaserLfo_ = 0.0;
};

// 8. PrGt SliceX (Transient-Detecting Beat Slicer mapped to MIDI C4+)
class PrGtSliceX final : public Instrument {
public:
    PrGtSliceX() {
        params_ = {
            {"sens",    "Slice Sens",   "%",  0.1f,  0.95f, 0.58f, 0.58f},
            {"pitch",   "Slice Pitch",  "st",-12.0f, 12.0f, 0.0f,  0.0f},
            {"decay",   "Slice Decay",  "s",  0.05f,  2.0f, 0.85f, 0.85f},
            {"reverse", "Reverse Slice","",   0.0f,   1.0f, 0.0f,  0.0f}
        };
        loadPreset("Breakbeat Chop");
    }

    std::string name() const override { return "PrGt SliceX (" + activePreset_ + ")"; }
    std::string typeName() const override { return "PrGt SliceX"; }

    void prepare(double sr) override {
        sampleRate_ = sr;
        if (loopL_.empty()) synthesizeBreakbeatLoop();
    }

    bool loadCustomAudio(const std::vector<float>& l, const std::vector<float>& r,
                         double, const std::string& label) override {
        if (l.size() < 512) return false;
        loopL_ = l;
        loopR_ = (r.size() == l.size()) ? r : l;
        activePreset_ = label;
        detectSlices();
        return true;
    }

    void loadPreset(const std::string& p) override {
        activePreset_ = p.empty() ? "Breakbeat Chop" : p;
        synthesizeBreakbeatLoop();
    }

    void noteOn(int note, float velocity, float, float finePitch, bool) override {
        if (slices_.empty() || loopL_.empty()) return;
        const int sliceIdx = ((note - 60) % static_cast<int>(slices_.size()) + static_cast<int>(slices_.size()))
                             % static_cast<int>(slices_.size());
        Voice& v = voices_[nextVoice_];
        nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true;
        v.note = note;
        v.startSample = slices_[sliceIdx].first;
        v.endSample = slices_[sliceIdx].second;
        v.reverse = getParam(3) >= 0.5f;
        v.pos = v.reverse ? static_cast<double>(v.endSample - 1) : static_cast<double>(v.startSample);
        v.rate = std::pow(2.0f, (getParam(1) + finePitch) / 12.0f);
        v.velocity = velocity;
        v.env = 1.0f;
    }

    void noteOff(int note) override {
        for (auto& v : voices_) {
            if (v.active && v.note == note) v.releasing = true;
        }
    }

    void allNotesOff() override {
        for (auto& v : voices_) v.active = false;
    }

    void render(AudioBuffer& out) override {
        if (loopL_.empty()) return;
        const float decC = std::exp(-1.0f / static_cast<float>((std::max)(0.03, sampleRate_ * getParam(2))));
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                if (v.pos < static_cast<double>(v.startSample) ||
                    v.pos + 1.0 >= static_cast<double>(v.endSample)) {
                    v.active = false;
                    continue;
                }
                const size_t idx0 = static_cast<size_t>(v.pos);
                const float frac = static_cast<float>(v.pos - static_cast<double>(idx0));
                const float xL = loopL_[idx0] * (1.0f - frac) + loopL_[idx0 + 1] * frac;
                const float xR = loopR_[idx0] * (1.0f - frac) + loopR_[idx0 + 1] * frac;
                sL += xL * v.velocity * v.env;
                sR += xR * v.velocity * v.env;

                v.pos += v.reverse ? -static_cast<double>(v.rate) : static_cast<double>(v.rate);
                v.env *= v.releasing ? 0.992f : decC;
                if (v.env < 1e-4f) v.active = false;
            }
            out.left[i] += sL;
            out.right[i] += sR;
        }
    }

private:
    void synthesizeBreakbeatLoop() {
        // Synthesize a punchy 2-second 8-hit breakbeat loop and auto-slice its transients
        const size_t len = static_cast<size_t>(sampleRate_ * 2.0);
        loopL_.assign(len, 0.0f);
        loopR_.assign(len, 0.0f);
        uint32_t rng = 0x7F319A2u;
        const size_t step = len / 8;
        for (int hit = 0; hit < 8; ++hit) {
            const size_t base = static_cast<size_t>(hit) * step;
            double ph = 0.0;
            for (size_t i = 0; i < step && (base + i) < len; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                float y = 0.0f;
                if (hit == 0 || hit == 3 || hit == 5) { // Kick
                    ph += kTwoPi * (52.0 + 130.0 * std::exp(-t * 36.0)) / sampleRate_;
                    y = std::tanh(static_cast<float>(std::sin(ph) * std::exp(-t * 9.0)) * 1.6f);
                } else if (hit == 2 || hit == 6) { // Snare
                    ph += kTwoPi * 210.0 / sampleRate_;
                    y = std::tanh((static_cast<float>(std::sin(ph) * std::exp(-t * 24.0)) * 0.45f
                                 + fastNoise(rng) * static_cast<float>(std::exp(-t * 16.0)) * 0.75f) * 1.4f);
                } else { // Metallic ghost hat / perc
                    y = fastNoise(rng) * static_cast<float>(std::exp(-t * 38.0)) * 0.65f;
                }
                loopL_[base + i] = y;
                loopR_[base + i] = y * ((hit % 2 == 0) ? 1.0f : 0.88f);
            }
        }
        detectSlices();
    }

    void detectSlices() {
        slices_.clear();
        if (loopL_.size() < 512) return;
        std::vector<size_t> markers{0};
        const size_t hop = 256;
        const size_t minGap = static_cast<size_t>(sampleRate_ * 0.12);
        float prevE = 0.0f;
        float avgFlux = 0.005f;
        const float mul = 3.0f - getParam(0) * 2.0f;

        for (size_t i = 0; i + hop < loopL_.size(); i += hop) {
            float e = 0.0f;
            for (size_t j = 0; j < hop; ++j) {
                const float m = 0.5f * (loopL_[i + j] + loopR_[i + j]);
                e += m * m;
            }
            e = std::sqrt(e / static_cast<float>(hop));
            const float flux = (std::max)(0.0f, e - prevE);
            avgFlux = avgFlux * 0.90f + flux * 0.10f;
            if (flux > avgFlux * mul && flux > 0.04f && (i - markers.back()) >= minGap) {
                markers.push_back(i);
                if (markers.size() >= 32) break;
            }
            prevE = e;
        }
        markers.push_back(loopL_.size());
        for (size_t m = 0; m + 1 < markers.size(); ++m) {
            if (markers[m + 1] > markers[m] + 64) {
                slices_.emplace_back(markers[m], markers[m + 1]);
            }
        }
    }

    struct Voice {
        bool active = false;
        bool releasing = false;
        bool reverse = false;
        int note = 60;
        size_t startSample = 0;
        size_t endSample = 0;
        double pos = 0.0;
        float rate = 1.0f;
        float velocity = 0.85f;
        float env = 1.0f;
    };
    std::array<Voice, 12> voices_{};
    size_t nextVoice_ = 0;
    std::vector<float> loopL_, loopR_;
    std::vector<std::pair<size_t, size_t>> slices_;
};


// 9. PrGt Sakura (Karplus-Strong Physical Modeling String Synthesizer)
class PrGtSakura final : public Instrument {
public:
    PrGtSakura() {
        params_ = {
            {"damp",    "String Damp",    "%", 0.0f, 0.95f, 0.25f, 0.25f},
            {"decay",   "String Sustain", "%", 0.90f, 0.999f, 0.992f, 0.992f},
            {"bright",  "Pluck Bright",   "%", 0.1f, 1.0f, 0.72f, 0.72f},
            {"body",    "Body Resonance", "%", 0.0f, 1.0f, 0.45f, 0.45f}
        };
        activePreset_ = "Kyoto Koto";
    }
    std::string name() const override { return "PrGt Sakura (" + activePreset_ + ")"; }
    std::string typeName() const override { return "PrGt Sakura"; }
    void loadPreset(const std::string& p) override {
        activePreset_ = p.empty() ? "Kyoto Koto" : p;
        if (activePreset_ == "Nylon Guitar") { setParam(0, 0.45f); setParam(1, 0.994f); setParam(2, 0.55f); setParam(3, 0.65f); }
        else if (activePreset_ == "Sitar Shimmer") { setParam(0, 0.12f); setParam(1, 0.996f); setParam(2, 0.95f); setParam(3, 0.50f); }
        else { setParam(0, 0.25f); setParam(1, 0.992f); setParam(2, 0.72f); setParam(3, 0.45f); }
    }
    void noteOn(int note, float velocity, float pan, float finePitch, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        const float freq = (std::max)(35.0f, midiNoteToFreq(static_cast<float>(note) + finePitch));
        const size_t delayLen = (std::max)(size_t(16), (std::min)(size_t(4096), static_cast<size_t>(sampleRate_ / freq)));
        v.line.assign(delayLen, 0.0f);
        uint32_t rng = 0x7A213F1u + static_cast<uint32_t>(note * 7919);
        const float bright = getParam(2);
        float lp = 0.0f;
        for (size_t i = 0; i < delayLen; ++i) {
            const float n = fastNoise(rng);
            lp += bright * (n - lp);
            v.line[i] = lp * velocity;
        }
        v.active = true; v.note = note; v.pos = 0; v.pan = pan; v.prevOut = 0.0f; v.bodyZ = 0.0f; v.age = 0;
    }
    void noteOff(int note) override {
        for (auto& v : voices_) if (v.active && v.note == note) v.releasing = true;
    }
    void allNotesOff() override { for (auto& v : voices_) v.active = false; }
    void render(AudioBuffer& out) override {
        const float damp = getParam(0);
        const float decay = getParam(1);
        const float body = getParam(3);
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active || v.line.empty()) continue;
                const float cur = v.line[v.pos];
                const float avg = (1.0f - damp * 0.5f) * cur + (damp * 0.5f) * v.prevOut;
                v.prevOut = cur;
                const float d = v.releasing ? (decay * 0.985f) : decay;
                v.line[v.pos] = avg * d;
                v.pos = (v.pos + 1) % v.line.size();
                v.bodyZ += 0.08f * (cur - v.bodyZ);
                const float sig = (cur + v.bodyZ * body * 1.4f) * 0.55f;
                const float pL = std::cos((v.pan + 1.0f) * 0.25f * static_cast<float>(kPi));
                const float pR = std::sin((v.pan + 1.0f) * 0.25f * static_cast<float>(kPi));
                sL += sig * pL; sR += sig * pR;
                if (++v.age > static_cast<size_t>(sampleRate_ * 4.0) && std::fabs(cur) < 1e-4f) v.active = false;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; bool releasing = false; int note = 60; std::vector<float> line; size_t pos = 0; size_t age = 0; float pan = 0.0f, prevOut = 0.0f, bodyZ = 0.0f; };
    std::array<Voice, 12> voices_{}; size_t nextVoice_ = 0;
};

// 10. PrGt Sawer (Vintage 7-Voice Unison Supersaw Synthesizer)
class PrGtSawer final : public Instrument {
public:
    PrGtSawer() {
        params_ = {
            {"unison",  "Unison Detune", "ct",  0.0f,    45.0f,   20.0f,   20.0f},
            {"sub",     "Sub Octave",    "%",   0.0f,     1.0f,    0.40f,   0.40f},
            {"cutoff",  "Ladder Cutoff", "Hz", 80.0f, 16000.0f, 4800.0f, 4800.0f},
            {"res",     "Resonance",     "%",   0.0f,     0.85f,   0.25f,   0.25f},
            {"release", "Release",       "s",   0.02f,    2.5f,    0.35f,   0.35f}
        };
        activePreset_ = "Obsidian Supersaw";
    }
    std::string name() const override { return "PrGt Sawer"; }
    std::string typeName() const override { return "PrGt Sawer"; }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.subPhase = 0.0; v.lp1L = v.lp2L = v.lp1R = v.lp2R = 0.0f;
        for (int u = 0; u < 7; ++u) v.phases[u] = static_cast<double>(u) * 0.142857;
        v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        static constexpr float kDetMul[7] = {-1.0f, -0.66f, -0.33f, 0.0f, 0.33f, 0.66f, 1.0f};
        const float detCents = getParam(0), subAmt = getParam(1), baseCut = getParam(2), res = getParam(3), rel = getParam(4);
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, 0.008f, 0.25f, 0.78f, rel);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                float rawL = 0.0f, rawR = 0.0f;
                for (int u = 0; u < 7; ++u) {
                    const float ratio = std::pow(2.0f, (kDetMul[u] * detCents) / 1200.0f);
                    v.phases[u] += (v.freq * ratio) / sampleRate_;
                    if (v.phases[u] >= 1.0) v.phases[u] -= 1.0;
                    const float saw = static_cast<float>(2.0 * v.phases[u] - 1.0);
                    const float pan = 0.5f + 0.42f * kDetMul[u];
                    rawL += saw * (1.0f - pan) * 0.22f;
                    rawR += saw * pan * 0.22f;
                }
                v.subPhase += (v.freq * 0.5) / sampleRate_;
                if (v.subPhase >= 1.0) v.subPhase -= 1.0;
                const float sub = static_cast<float>(std::sin(v.subPhase * kTwoPi)) * subAmt * 0.45f;
                rawL += sub; rawR += sub;

                const float f = clampf(static_cast<float>(kTwoPi * clampf(baseCut * (0.35f + 0.9f * env), 60.0f, static_cast<float>(sampleRate_ * 0.42)) / sampleRate_), 0.01f, 0.85f);
                v.lp1L += f * ((rawL - res * 2.8f * v.lp2L) - v.lp1L); v.lp2L += f * (v.lp1L - v.lp2L);
                v.lp1R += f * ((rawR - res * 2.8f * v.lp2R) - v.lp1R); v.lp2R += f * (v.lp1R - v.lp2R);
                sL += std::tanh(v.lp2L * 1.2f) * env * v.velocity * 0.42f;
                sR += std::tanh(v.lp2R * 1.2f) * env * v.velocity * 0.42f;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 220.0f, velocity = 0.8f; std::array<double, 7> phases{}; double subPhase = 0.0; float lp1L = 0, lp2L = 0, lp1R = 0, lp2R = 0; AdsrState adsr; };
    std::array<Voice, 10> voices_{}; size_t nextVoice_ = 0;
};

// 11. PrGt Morphine (16-Harmonic A<->B Morphing Additive Synthesizer)
class PrGtMorphine final : public Instrument {
public:
    static constexpr int kH = 16;
    PrGtMorphine() {
        params_ = {
            {"morph",  "Morph A -> B",  "%", 0.0f, 1.0f, 0.50f, 0.50f},
            {"odd",    "Odd/Even Bal",  "%", 0.0f, 1.0f, 0.50f, 0.50f},
            {"bright", "Brightness",    "%", 0.1f, 1.0f, 0.80f, 0.80f},
            {"rel",    "Release",       "s", 0.05f, 2.5f, 0.55f, 0.55f}
        };
        activePreset_ = "Glass to Brass";
    }
    std::string name() const override { return "PrGt Morphine"; }
    std::string typeName() const override { return "PrGt Morphine"; }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.phases.fill(0.0); v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        static constexpr float kSpecA[kH] = {1.0f, 0.25f, 0.65f, 0.12f, 0.40f, 0.08f, 0.28f, 0.05f, 0.18f, 0.04f, 0.12f, 0.03f, 0.08f, 0.02f, 0.05f, 0.02f};
        static constexpr float kSpecB[kH] = {0.75f, 0.90f, 0.70f, 0.65f, 0.55f, 0.45f, 0.40f, 0.35f, 0.28f, 0.24f, 0.20f, 0.16f, 0.14f, 0.11f, 0.09f, 0.07f};
        const float morph = getParam(0), oddBal = getParam(1), bright = getParam(2), rel = getParam(3);
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, 0.04f, 0.35f, 0.75f, rel);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                float sumL = 0.0f, sumR = 0.0f;
                for (int h = 0; h < kH; ++h) {
                    const float f = v.freq * static_cast<float>(h + 1);
                    if (f >= sampleRate_ * 0.44) break;
                    float amp = (kSpecA[h] * (1.0f - morph) + kSpecB[h] * morph) * std::pow(bright, static_cast<float>(h) * 0.22f);
                    amp *= ((h % 2 == 0) ? (1.5f - oddBal) : (0.5f + oddBal));
                    v.phases[h] += f / sampleRate_;
                    if (v.phases[h] >= 1.0) v.phases[h] -= 1.0;
                    const float osc = static_cast<float>(std::sin(v.phases[h] * kTwoPi)) * amp;
                    if (h % 2 == 0) sumL += osc; else sumR += osc;
                    sumL += osc * 0.5f; sumR += osc * 0.5f;
                }
                sL += std::tanh(sumL * 0.30f) * env * v.velocity * 0.36f;
                sR += std::tanh(sumR * 0.30f) * env * v.velocity * 0.36f;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 220.0f, velocity = 0.8f; std::array<double, kH> phases{}; AdsrState adsr; };
    std::array<Voice, 10> voices_{}; size_t nextVoice_ = 0;
};

// 12. PrGt FPC (16-Pad Velocity-Sensitive Drum Machine with Hi-Hat Choke Group)
class PrGtFpc final : public Instrument {
public:
    PrGtFpc() {
        params_ = {
            {"tune",  "Kit Tune",  "st", -12.0f, 12.0f, 0.0f,  0.0f},
            {"punch", "Kit Punch", "x",    1.0f,  3.0f, 1.35f, 1.35f},
            {"decay", "Kit Decay", "%",    0.3f,  2.0f, 1.0f,  1.0f}
        };
        activePreset_ = "Obsidian 16-Pad Kit";
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt FPC"; }
    std::string typeName() const override { return "PrGt FPC"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        buildKit();
    }
    void noteOn(int note, float velocity, float, float finePitch, bool) override {
        // GM Drum mapping (C1=36..D#2=51) or C4=60..D#5=75 -> 16 pads
        int pad = (note >= 36 && note < 52) ? (note - 36) : (((note - 60) % 16 + 16) % 16);
        // Choke Group 1: Closed Hat (pad 5) chokes Open Hat (pad 6)
        if (pad == 5) {
            for (auto& v : voices_) if (v.active && v.pad == 6) v.active = false;
        }
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.pad = pad; v.pos = 0.0; v.velocity = velocity;
        v.rate = std::pow(2.0f, (getParam(0) + finePitch) / 12.0f);
        v.env = 1.0f;
    }
    void noteOff(int) override {}
    void allNotesOff() override { for (auto& v : voices_) v.active = false; }
    void render(AudioBuffer& out) override {
        const float punch = getParam(1);
        const float decMul = clampf(getParam(2), 0.3f, 2.0f);
        const float decC = std::exp(-1.0f / static_cast<float>((std::max)(0.05, sampleRate_ * 0.65 * decMul)));
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const auto& buf = pads_[static_cast<size_t>(v.pad)];
                const size_t idx0 = static_cast<size_t>(v.pos);
                if (idx0 + 1 >= buf.size()) { v.active = false; continue; }
                const float f = static_cast<float>(v.pos - static_cast<double>(idx0));
                const float x = std::tanh((buf[idx0] * (1.0f - f) + buf[idx0 + 1] * f) * punch) * v.velocity * v.env;
                const float pan = (static_cast<float>(v.pad % 5) - 2.0f) * 0.16f;
                sL += x * (1.0f - pan); sR += x * (1.0f + pan);
                v.pos += static_cast<double>(v.rate); v.env *= decC;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    void buildKit() {
        const size_t len = static_cast<size_t>(sampleRate_ * 0.55);
        uint32_t rng = 0x3A19F2Du;
        for (int p = 0; p < 16; ++p) {
            pads_[p].assign(len, 0.0f);
            double ph = 0.0;
            for (size_t i = 0; i < len; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                float y = 0.0f;
                if (p == 0 || p == 1) { // Kicks
                    const double baseF = (p == 0) ? 48.0 : 38.0;
                    ph += kTwoPi * (baseF + 140.0 * std::exp(-t * 36.0)) / sampleRate_;
                    y = std::tanh(static_cast<float>(std::sin(ph) * std::exp(-t * (p == 0 ? 7.0 : 4.5))) * 1.6f);
                } else if (p == 2 || p == 3) { // Snare / Rim
                    ph += kTwoPi * (p == 2 ? 190.0 : 420.0) / sampleRate_;
                    y = static_cast<float>(std::sin(ph) * std::exp(-t * 26.0)) * 0.55f +
                        fastNoise(rng) * static_cast<float>(std::exp(-t * (p == 2 ? 15.0 : 45.0))) * 0.70f;
                } else if (p == 4) { // Clap
                    float burst = (t < 0.035) ? 0.9f : static_cast<float>(std::exp(-(t - 0.035) * 18.0));
                    y = fastNoise(rng) * burst * 0.75f;
                } else if (p == 5 || p == 6 || p == 7 || p == 8) { // Closed Hat, Open Hat, Crash, Ride
                    const double dec = (p == 5) ? 45.0 : (p == 6 ? 9.0 : (p == 7 ? 3.5 : 6.0));
                    ph += kTwoPi * (3200.0 + p * 420.0) / sampleRate_;
                    y = (fastNoise(rng) * 0.7f + static_cast<float>(std::sin(ph)) * 0.3f) * static_cast<float>(std::exp(-t * dec)) * 0.65f;
                } else if (p >= 9 && p <= 11) { // High/Mid/Low Toms
                    const double f0 = 220.0 - (p - 9) * 55.0;
                    ph += kTwoPi * (f0 + 60.0 * std::exp(-t * 24.0)) / sampleRate_;
                    y = static_cast<float>(std::sin(ph) * std::exp(-t * 10.0)) * 0.85f;
                } else { // FM Cowbell & Perc 1..4
                    const double f1 = 440.0 + (p - 12) * 145.0;
                    ph += kTwoPi * f1 / sampleRate_;
                    y = static_cast<float>(std::sin(ph + 1.5 * std::sin(ph * 1.414)) * std::exp(-t * 22.0)) * 0.65f;
                }
                pads_[p][i] = clampf(y, -1.0f, 1.0f);
            }
        }
    }
    struct Voice { bool active = false; int pad = 0; double pos = 0.0; float rate = 1.0f, velocity = 0.9f, env = 1.0f; };
    std::array<std::vector<float>, 16> pads_{};
    std::array<Voice, 16> voices_{};
    size_t nextVoice_ = 0;
};

// 13. PrGt Granulizer (Real-Time Granular Texture & Cloud Synthesizer)
class PrGtGranulizer final : public Instrument {
public:
    PrGtGranulizer() {
        params_ = {
            {"grain_ms", "Grain Size",   "ms", 18.0f, 180.0f, 65.0f, 65.0f},
            {"pos",      "Scan Pos",     "%",   0.0f,   0.95f, 0.25f, 0.25f},
            {"scatter",  "Cloud Scatter","%",   0.0f,   1.0f,  0.30f, 0.30f},
            {"spread",   "Stereo Cloud", "%",   0.0f,   1.0f,  0.80f, 0.80f}
        };
        activePreset_ = "Obsidian Cloud";
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Granulizer (" + activePreset_ + ")"; }
    std::string typeName() const override { return "PrGt Granulizer"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        if (srcL_.empty()) buildAmbientSource();
    }
    bool loadCustomAudio(const std::vector<float>& l, const std::vector<float>& r,
                         double, const std::string& label) override {
        if (l.size() < 256) return false;
        srcL_ = l; srcR_ = (r.size() == l.size()) ? r : l;
        activePreset_ = label;
        return true;
    }
    void noteOn(int note, float velocity, float, float finePitch, bool) override {
        held_ = true; activeNote_ = note; velocity_ = velocity;
        pitchRate_ = std::pow(2.0f, (static_cast<float>(note - 60) + finePitch) / 12.0f);
        spawnCountdown_ = 0;
    }
    void noteOff(int note) override { if (note == activeNote_) held_ = false; }
    void allNotesOff() override { held_ = false; for (auto& g : grains_) g.active = false; }
    void render(AudioBuffer& out) override {
        if (srcL_.size() < 256) return;
        const size_t grainLen = (std::max)(size_t(128), static_cast<size_t>((getParam(0) * 0.001) * sampleRate_));
        const float posNorm = getParam(1), scatter = getParam(2), spread = getParam(3);
        const size_t spawnInterval = (std::max)(size_t(64), grainLen / 3);

        for (size_t i = 0; i < out.frames(); ++i) {
            if (held_ && spawnCountdown_ <= 0) {
                spawnCountdown_ = static_cast<int>(spawnInterval);
                Grain& g = grains_[nextGrain_]; nextGrain_ = (nextGrain_ + 1) % grains_.size();
                g.active = true;
                const float r0 = fastNoise(rng_) * 0.5f;
                const float startFrac = clampf(posNorm + r0 * scatter * 0.5f, 0.0f, 0.90f);
                g.pos = static_cast<double>(startFrac * static_cast<float>(srcL_.size() - 64));
                g.rate = pitchRate_;
                g.age = 0;
                g.length = grainLen;
                g.pan = fastNoise(rng_) * spread;
                g.vel = velocity_;
            }
            if (spawnCountdown_ > 0) --spawnCountdown_;

            float sL = 0.0f, sR = 0.0f;
            for (auto& g : grains_) {
                if (!g.active) continue;
                if (g.age >= g.length || g.pos + 1.0 >= static_cast<double>(srcL_.size())) {
                    g.active = false; continue;
                }
                const float w = 0.5f - 0.5f * std::cos(static_cast<float>(kTwoPi * static_cast<double>(g.age) / static_cast<double>(g.length)));
                const size_t idx0 = static_cast<size_t>(g.pos);
                const float frac = static_cast<float>(g.pos - static_cast<double>(idx0));
                const float xL = (srcL_[idx0] * (1.0f - frac) + srcL_[idx0 + 1] * frac) * w * g.vel * 0.40f;
                const float xR = (srcR_[idx0] * (1.0f - frac) + srcR_[idx0 + 1] * frac) * w * g.vel * 0.40f;
                sL += xL * (1.0f - g.pan * 0.4f);
                sR += xR * (1.0f + g.pan * 0.4f);
                g.pos += static_cast<double>(g.rate);
                ++g.age;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    void buildAmbientSource() {
        const size_t len = static_cast<size_t>(sampleRate_ * 2.0);
        srcL_.resize(len); srcR_.resize(len);
        for (size_t i = 0; i < len; ++i) {
            const double t = static_cast<double>(i) / sampleRate_;
            const float f1 = static_cast<float>(std::sin(kTwoPi * 261.63 * t));
            const float f2 = static_cast<float>(std::sin(kTwoPi * 392.00 * t + 0.4 * std::sin(kTwoPi * 2.0 * t))) * 0.6f;
            const float f3 = static_cast<float>(std::sin(kTwoPi * 523.25 * t)) * 0.4f;
            srcL_[i] = (f1 + f2 + f3) * 0.45f;
            srcR_[i] = (f1 + f2 * 0.85f - f3 * 0.6f) * 0.45f;
        }
    }
    struct Grain { bool active = false; double pos = 0.0; float rate = 1.0f, pan = 0.0f, vel = 0.8f; size_t age = 0, length = 1024; };
    std::array<Grain, 16> grains_{};
    size_t nextGrain_ = 0;
    std::vector<float> srcL_, srcR_;
    bool held_ = false; int activeNote_ = 60; float velocity_ = 0.85f, pitchRate_ = 1.0f;
    int spawnCountdown_ = 0; uint32_t rng_ = 0x55A1C3Eu;
};


// 14. PrGt Kepler (Vintage Juno-Style DCO Saw/Pulse + PWM + Sub + Built-in BBD Chorus)
class PrGtKepler final : public Instrument {
public:
    PrGtKepler() {
        params_ = {
            {"pwm",    "Pulse Width",   "%",  0.1f,    0.9f,    0.5f,    0.5f},
            {"sub",    "Sub Square",    "%",  0.0f,    1.0f,    0.45f,   0.45f},
            {"cutoff", "Analog Cutoff", "Hz", 80.0f, 14000.0f, 2600.0f, 2600.0f},
            {"res",    "Resonance",     "%",  0.0f,    0.85f,   0.25f,   0.25f},
            {"chorus", "BBD Chorus",    "%",  0.0f,    1.0f,    0.65f,   0.65f}
        };
        activePreset_ = "Juno Amber Pad";
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Kepler"; }
    std::string typeName() const override { return "PrGt Kepler"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        chBufL_.assign(static_cast<size_t>(sr * 0.04) + 32, 0.0f);
        chBufR_.assign(static_cast<size_t>(sr * 0.04) + 32, 0.0f);
        chWp_ = 0; chPh_ = 0.0; pwmPh_ = 0.0;
    }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.p = v.pSub = 0.0; v.lp1 = v.lp2 = 0.0f; v.adsr.trigger();
    }
    void noteOff(int note) override { for (auto& v : voices_) if (v.active && v.note == note) v.adsr.release(); }
    void allNotesOff() override { for (auto& v : voices_) { v.active = false; v.adsr.stage = AdsrState::Idle; } }
    void render(AudioBuffer& out) override {
        const float basePw = getParam(0), subAmt = getParam(1), baseCut = getParam(2), res = getParam(3), chMix = getParam(4);
        const size_t N = chBufL_.size();
        for (size_t i = 0; i < out.frames(); ++i) {
            pwmPh_ += kTwoPi * 0.65 / sampleRate_;
            if (pwmPh_ > kTwoPi) pwmPh_ -= kTwoPi;
            const float pw = clampf(basePw + 0.18f * std::sin(static_cast<float>(pwmPh_)), 0.08f, 0.92f);

            float mono = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const float env = v.adsr.next(sampleRate_, 0.02f, 0.35f, 0.78f, 0.55f);
                if (v.adsr.stage == AdsrState::Idle) { v.active = false; continue; }
                v.p += v.freq / sampleRate_;
                v.pSub += (v.freq * 0.5) / sampleRate_;
                if (v.p >= 1.0) v.p -= 1.0;
                if (v.pSub >= 1.0) v.pSub -= 1.0;
                const float saw = static_cast<float>(2.0 * v.p - 1.0);
                const float pulse = (v.p < pw) ? 1.0f : -1.0f;
                const float sub = (v.pSub < 0.5) ? 1.0f : -1.0f;
                const float osc = saw * 0.45f + pulse * 0.45f + sub * subAmt * 0.45f;
                const float cut = clampf(baseCut * (0.4f + 1.2f * env), 60.0f, static_cast<float>(sampleRate_ * 0.42));
                const float f = clampf(static_cast<float>(kTwoPi * cut / sampleRate_), 0.01f, 0.85f);
                v.lp1 += f * ((osc - res * 2.5f * v.lp2) - v.lp1);
                v.lp2 += f * (v.lp1 - v.lp2);
                mono += v.lp2 * env * v.velocity * 0.30f;
            }

            // Built-in stereo BBD chorus
            if (N > 64) {
                chBufL_[chWp_] = mono; chBufR_[chWp_] = mono;
                chPh_ += kTwoPi * 0.52 / sampleRate_;
                if (chPh_ > kTwoPi) chPh_ -= kTwoPi;
                const size_t dL = static_cast<size_t>((0.008 + 0.004 * (0.5 + 0.5 * std::sin(chPh_))) * sampleRate_) % N;
                const size_t dR = static_cast<size_t>((0.008 + 0.004 * (0.5 - 0.5 * std::sin(chPh_))) * sampleRate_) % N;
                const float wL = chBufL_[(chWp_ + N - dL) % N];
                const float wR = chBufR_[(chWp_ + N - dR) % N];
                chWp_ = (chWp_ + 1) % N;
                out.left[i] += mono * (1.0f - chMix * 0.4f) + wL * chMix * 0.7f;
                out.right[i] += mono * (1.0f - chMix * 0.4f) + wR * chMix * 0.7f;
            } else {
                out.left[i] += mono; out.right[i] += mono;
            }
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 220.0f, velocity = 0.8f; double p = 0, pSub = 0; float lp1 = 0, lp2 = 0; AdsrState adsr; };
    std::array<Voice, 12> voices_{}; size_t nextVoice_ = 0;
    std::vector<float> chBufL_, chBufR_; size_t chWp_ = 0; double chPh_ = 0.0, pwmPh_ = 0.0;
};

// 15. PrGt Ogun (Metallic Inharmonic Additive Bell, Cymbal & Percussion Synthesizer)
class PrGtOgun final : public Instrument {
public:
    static constexpr int kModes = 16;
    PrGtOgun() {
        params_ = {
            {"inharm",  "Metallic Stretch", "",  1.0f,  2.4f, 1.48f, 1.48f},
            {"decay",   "Ring Decay",       "s", 0.08f, 3.5f, 1.25f, 1.25f},
            {"bright",  "Shimmer",          "%", 0.1f,  1.0f, 0.75f, 0.75f}
        };
        activePreset_ = "Obsidian Bell";
    }
    std::string name() const override { return "PrGt Ogun"; }
    std::string typeName() const override { return "PrGt Ogun"; }
    void noteOn(int note, float vel, float, float fp, bool) override {
        Voice& v = voices_[nextVoice_]; nextVoice_ = (nextVoice_ + 1) % voices_.size();
        v.active = true; v.note = note; v.freq = midiNoteToFreq(static_cast<float>(note) + fp);
        v.velocity = vel; v.age = 0.0f; v.phases.fill(0.0);
    }
    void noteOff(int) override {}
    void allNotesOff() override { for (auto& v : voices_) v.active = false; }
    void render(AudioBuffer& out) override {
        static constexpr float kBaseRatios[kModes] = {
            1.00f, 1.41f, 1.73f, 2.24f, 2.76f, 3.14f, 3.89f, 4.42f,
            5.17f, 5.83f, 6.45f, 7.12f, 7.91f, 8.64f, 9.33f, 10.15f
        };
        const float stretch = getParam(0), decay = getParam(1), bright = getParam(2);
        const float dt = 1.0f / static_cast<float>(sampleRate_);
        for (size_t i = 0; i < out.frames(); ++i) {
            float sL = 0.0f, sR = 0.0f;
            for (auto& v : voices_) {
                if (!v.active) continue;
                v.age += dt;
                if (v.age > decay * 3.5f) { v.active = false; continue; }
                float sumL = 0.0f, sumR = 0.0f;
                for (int m = 0; m < kModes; ++m) {
                    const float ratio = (m == 0) ? 1.0f : std::pow(kBaseRatios[m], stretch * 0.75f);
                    const float f = v.freq * ratio;
                    if (f >= sampleRate_ * 0.44) break;
                    const float modeDecay = decay / (1.0f + static_cast<float>(m) * (1.2f - bright * 0.8f));
                    const float amp = std::exp(-v.age / (std::max)(0.02f, modeDecay)) / std::sqrt(static_cast<float>(m + 1));
                    v.phases[m] += f / sampleRate_;
                    if (v.phases[m] >= 1.0) v.phases[m] -= 1.0;
                    const float osc = static_cast<float>(std::sin(v.phases[m] * kTwoPi)) * amp;
                    if (m % 2 == 0) sumL += osc; else sumR += osc;
                    sumL += osc * 0.45f; sumR += osc * 0.45f;
                }
                sL += std::tanh(sumL * 0.35f) * v.velocity * 0.40f;
                sR += std::tanh(sumR * 0.35f) * v.velocity * 0.40f;
            }
            out.left[i] += sL; out.right[i] += sR;
        }
    }
private:
    struct Voice { bool active = false; int note = 60; float freq = 440.0f, velocity = 0.85f, age = 0.0f; std::array<double, kModes> phases{}; };
    std::array<Voice, 10> voices_{}; size_t nextVoice_ = 0;
};

} // namespace

std::vector<std::string> listBuiltInInstruments() {
    return {
        "PrGt Sampler",
        "PrGt 3xOsc",
        "PrGt Flex",
        "PrGt Bassline",
        "PrGt Sytrus Engine",
        "PrGt Keys",
        "PrGt Harmor",
        "PrGt SliceX",
        "PrGt Sakura",
        "PrGt Sawer",
        "PrGt Morphine",
        "PrGt FPC",
        "PrGt Granulizer",
        "PrGt Kepler",
        "PrGt Ogun"
    };
}

std::vector<std::string> listPresetsForInstrument(const std::string& typeName) {
    if (typeName == "PrGt Sampler") return {"Kick 808", "Snare Crisp", "HiHat Tight", "Clap Wide"};
    if (typeName == "PrGt 3xOsc") return {"Obsidian Saw", "Sub Pure", "Amber Pad"};
    if (typeName == "PrGt Flex") return {"Amber Pluck", "Obsidian Pad", "FM Bell"};
    if (typeName == "PrGt Bassline") return {"Acid Sub"};
    if (typeName == "PrGt Sytrus Engine") return {"Obsidian FM"};
    if (typeName == "PrGt Harmor") return {"Obsidian Additive", "Amber Prism", "Resynth Choir"};
    if (typeName == "PrGt SliceX") return {"Breakbeat Chop"};
    if (typeName == "PrGt Sakura") return {"Kyoto Koto", "Nylon Guitar", "Sitar Shimmer"};
    if (typeName == "PrGt Sawer") return {"Obsidian Supersaw"};
    if (typeName == "PrGt Morphine") return {"Glass to Brass"};
    if (typeName == "PrGt FPC") return {"Obsidian 16-Pad Kit"};
    if (typeName == "PrGt Granulizer") return {"Obsidian Cloud"};
    if (typeName == "PrGt Kepler") return {"Juno Amber Pad"};
    if (typeName == "PrGt Ogun") return {"Obsidian Bell"};
    return {"Obsidian Rhodes"};
}

std::unique_ptr<Instrument> createBuiltInInstrument(const std::string& typeName,
                                                    const std::string& presetName,
                                                    double sampleRate) {
    std::unique_ptr<Instrument> inst;
    if (typeName == "PrGt Sampler") inst = std::make_unique<PrGtSampler>();
    else if (typeName == "PrGt 3xOsc") inst = std::make_unique<PrGt3xOsc>();
    else if (typeName == "PrGt Flex") inst = std::make_unique<PrGtFlex>();
    else if (typeName == "PrGt Bassline") inst = std::make_unique<PrGtBassline>();
    else if (typeName == "PrGt Sytrus Engine") inst = std::make_unique<PrGtSytrusEngine>();
    else if (typeName == "PrGt Keys") inst = std::make_unique<PrGtKeys>();
    else if (typeName == "PrGt Harmor") inst = std::make_unique<PrGtHarmor>();
    else if (typeName == "PrGt SliceX") inst = std::make_unique<PrGtSliceX>();
    else if (typeName == "PrGt Sakura") inst = std::make_unique<PrGtSakura>();
    else if (typeName == "PrGt Sawer") inst = std::make_unique<PrGtSawer>();
    else if (typeName == "PrGt Morphine") inst = std::make_unique<PrGtMorphine>();
    else if (typeName == "PrGt FPC") inst = std::make_unique<PrGtFpc>();
    else if (typeName == "PrGt Granulizer") inst = std::make_unique<PrGtGranulizer>();
    else if (typeName == "PrGt Kepler") inst = std::make_unique<PrGtKepler>();
    else if (typeName == "PrGt Ogun") inst = std::make_unique<PrGtOgun>();
    else inst = std::make_unique<PrGt3xOsc>();
    inst->prepare(sampleRate);
    if (!presetName.empty()) inst->loadPreset(presetName);
    return inst;
}

void PluginHost::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    for (auto& inst : instruments_) if (inst) inst->prepare(sampleRate);
}

void PluginHost::syncChannels(const std::vector<std::pair<std::string, std::string>>& typeAndPresetList) {
    instruments_.clear();
    instruments_.reserve(typeAndPresetList.size());
    for (const auto& tp : typeAndPresetList) {
        if (tp.first == "VST3") {
            auto loaded = loadVst3Instrument(tp.second);
            if (loaded) {
                instruments_.push_back(std::move(loaded));
                continue;
            }
        }
        instruments_.push_back(createBuiltInInstrument(tp.first, tp.second, sampleRate_));
    }
}

Instrument* PluginHost::getChannelInstrument(size_t channelIndex) {
    return channelIndex < instruments_.size() ? instruments_[channelIndex].get() : nullptr;
}

void PluginHost::setChannelInstrument(size_t channelIndex, const std::string& typeName, const std::string& presetName) {
    if (channelIndex >= instruments_.size()) instruments_.resize(channelIndex + 1);
    instruments_[channelIndex] = createBuiltInInstrument(typeName, presetName, sampleRate_);
}

void PluginHost::setChannelInstrumentInstance(size_t channelIndex, std::unique_ptr<Instrument> inst) {
    if (channelIndex >= instruments_.size()) instruments_.resize(channelIndex + 1);
    if (inst) inst->prepare(sampleRate_);
    instruments_[channelIndex] = std::move(inst);
}

void PluginHost::removeChannel(size_t channelIndex) {
    if (channelIndex < instruments_.size()) {
        instruments_.erase(instruments_.begin() + static_cast<std::ptrdiff_t>(channelIndex));
    }
}

std::vector<Vst3PluginInfo> PluginHost::scanVst3Directory(const std::string& directoryPath) {
    discoveredVst3_.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(directoryPath, ec)) return discoveredVst3_;
    for (const auto& entry : fs::directory_iterator(directoryPath, ec)) {
        if (ec) break;
        if (entry.path().extension() == ".vst3") {
            const std::string bin = vst3::resolveVst3BinaryPath(entry.path().string());
            discoveredVst3_.push_back({
                entry.path().stem().string(),
                entry.path().string(),
                bin,
                true
            });
        }
    }
    return discoveredVst3_;
}

std::unique_ptr<Instrument> PluginHost::loadVst3Instrument(const std::string& vst3Path, std::string* errOut) {
    auto inst = std::make_unique<vst3::Vst3PluginInstance>();
    if (!inst->load(vst3Path, sampleRate_, 2048, errOut)) return nullptr;
    return std::make_unique<vst3::Vst3InstrumentAdapter>(std::move(inst));
}

std::unique_ptr<DspEffect> PluginHost::loadVst3Effect(const std::string& vst3Path, std::string* errOut) {
    auto inst = std::make_unique<vst3::Vst3PluginInstance>();
    if (!inst->load(vst3Path, sampleRate_, 2048, errOut)) return nullptr;
    return std::make_unique<vst3::Vst3EffectAdapter>(std::move(inst));
}

void PluginHost::allNotesOff() {
    for (auto& inst : instruments_) if (inst) inst->allNotesOff();
}

} // namespace prgt
