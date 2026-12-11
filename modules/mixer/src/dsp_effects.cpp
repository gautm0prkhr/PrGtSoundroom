#include "prgt/mixer/dsp_effects.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace prgt {

namespace {

struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1L = 0.0f, z2L = 0.0f;
    float z1R = 0.0f, z2R = 0.0f;

    void reset() { z1L = z2L = z1R = z2R = 0.0f; }

    void setPeaking(double sr, float freq, float q, float gainDb) {
        const float f = clampf(freq, 20.0f, static_cast<float>(sr * 0.45));
        const float A = std::pow(10.0f, gainDb / 40.0f);
        const float w0 = static_cast<float>(kTwoPi * f / sr);
        const float alpha = std::sin(w0) / (2.0f * (std::max)(0.1f, q));
        const float cw = std::cos(w0);
        const float a0 = 1.0f + alpha / A;
        b0 = (1.0f + alpha * A) / a0;
        b1 = (-2.0f * cw) / a0;
        b2 = (1.0f - alpha * A) / a0;
        a1 = (-2.0f * cw) / a0;
        a2 = (1.0f - alpha / A) / a0;
    }

    void setBandPass(double sr, float freq, float q) {
        const float f = clampf(freq, 40.0f, static_cast<float>(sr * 0.45));
        const float w0 = static_cast<float>(kTwoPi * f / sr);
        const float alpha = std::sin(w0) / (2.0f * (std::max)(0.5f, q));
        const float cw = std::cos(w0);
        const float a0 = 1.0f + alpha;
        b0 = alpha / a0;
        b1 = 0.0f;
        b2 = -alpha / a0;
        a1 = (-2.0f * cw) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setLowShelf(double sr, float freq, float gainDb) {
        const float f = clampf(freq, 20.0f, static_cast<float>(sr * 0.45));
        const float A = std::pow(10.0f, gainDb / 40.0f);
        const float w0 = static_cast<float>(kTwoPi * f / sr);
        const float cw = std::cos(w0);
        const float alpha = std::sin(w0) / 2.0f * std::sqrt(2.0f);
        const float tsa = 2.0f * std::sqrt(A) * alpha;
        const float a0 = (A + 1.0f) + (A - 1.0f) * cw + tsa;
        b0 = (A * ((A + 1.0f) - (A - 1.0f) * cw + tsa)) / a0;
        b1 = (2.0f * A * ((A - 1.0f) - (A + 1.0f) * cw)) / a0;
        b2 = (A * ((A + 1.0f) - (A - 1.0f) * cw - tsa)) / a0;
        a1 = (-2.0f * ((A - 1.0f) + (A + 1.0f) * cw)) / a0;
        a2 = ((A + 1.0f) + (A - 1.0f) * cw - tsa) / a0;
    }

    void setHighShelf(double sr, float freq, float gainDb) {
        const float f = clampf(freq, 20.0f, static_cast<float>(sr * 0.45));
        const float A = std::pow(10.0f, gainDb / 40.0f);
        const float w0 = static_cast<float>(kTwoPi * f / sr);
        const float cw = std::cos(w0);
        const float alpha = std::sin(w0) / 2.0f * std::sqrt(2.0f);
        const float tsa = 2.0f * std::sqrt(A) * alpha;
        const float a0 = (A + 1.0f) - (A - 1.0f) * cw + tsa;
        b0 = (A * ((A + 1.0f) + (A - 1.0f) * cw + tsa)) / a0;
        b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cw)) / a0;
        b2 = (A * ((A + 1.0f) + (A - 1.0f) * cw - tsa)) / a0;
        a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * cw)) / a0;
        a2 = ((A + 1.0f) - (A - 1.0f) * cw - tsa) / a0;
    }

    void setHighPass(double sr, float freq, float q = 0.707f) {
        const float f = clampf(freq, 15.0f, static_cast<float>(sr * 0.45));
        const float w0 = static_cast<float>(kTwoPi * f / sr);
        const float cw = std::cos(w0);
        const float alpha = std::sin(w0) / (2.0f * q);
        const float a0 = 1.0f + alpha;
        b0 = ((1.0f + cw) * 0.5f) / a0;
        b1 = (-(1.0f + cw)) / a0;
        b2 = ((1.0f + cw) * 0.5f) / a0;
        a1 = (-2.0f * cw) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setLowPass(double sr, float freq, float q = 0.707f) {
        const float f = clampf(freq, 40.0f, static_cast<float>(sr * 0.45));
        const float w0 = static_cast<float>(kTwoPi * f / sr);
        const float cw = std::cos(w0);
        const float alpha = std::sin(w0) / (2.0f * q);
        const float a0 = 1.0f + alpha;
        b0 = ((1.0f - cw) * 0.5f) / a0;
        b1 = (1.0f - cw) / a0;
        b2 = ((1.0f - cw) * 0.5f) / a0;
        a1 = (-2.0f * cw) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    inline float processMono(float x) {
        const float y = b0 * x + z1L;
        z1L = b1 * x - a1 * y + z2L;
        z2L = b2 * x - a2 * y;
        return y;
    }

    inline void processStereo(float& l, float& r) {
        const float outL = b0 * l + z1L;
        z1L = b1 * l - a1 * outL + z2L;
        z2L = b2 * l - a2 * outL;
        l = outL;
        const float outR = b0 * r + z1R;
        z1R = b1 * r - a1 * outR + z2R;
        z2R = b2 * r - a2 * outR;
        r = outR;
    }
};

// 1. PrGt Parametric EQ 2
class PrGtParametricEQ2 final : public DspEffect {
public:
    PrGtParametricEQ2() {
        params_ = {
            {"hp_freq", "Band 1 High-Pass",  "Hz",   20.0f,   400.0f,    25.0f,    25.0f},
            {"b2_gain", "Band 2 Sub Shelf",  "dB",  -18.0f,    18.0f,     0.0f,     0.0f},
            {"b3_gain", "Band 3 Low-Mid",    "dB",  -18.0f,    18.0f,     0.0f,     0.0f},
            {"b4_gain", "Band 4 Mid (1kHz)", "dB",  -18.0f,    18.0f,     0.0f,     0.0f},
            {"b5_gain", "Band 5 Presence",   "dB",  -18.0f,    18.0f,     0.0f,     0.0f},
            {"b6_gain", "Band 6 Air Shelf",  "dB",  -18.0f,    18.0f,     0.0f,     0.0f},
            {"lp_freq", "Band 7 Low-Pass",   "Hz", 1500.0f, 20000.0f, 19500.0f, 19500.0f}
        };
    }
    std::string name() const override { return "PrGt Parametric EQ 2"; }
    std::string category() const override { return "Filter / EQ"; }
    void reset() override { for (auto& b : bands_) b.reset(); }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        bands_[0].setHighPass(sampleRate_, getParam(0));
        bands_[1].setLowShelf(sampleRate_, 90.0f, getParam(1));
        bands_[2].setPeaking(sampleRate_, 280.0f, 1.1f, getParam(2));
        bands_[3].setPeaking(sampleRate_, 1000.0f, 1.0f, getParam(3));
        bands_[4].setPeaking(sampleRate_, 3600.0f, 1.2f, getParam(4));
        bands_[5].setHighShelf(sampleRate_, 9500.0f, getParam(5));
        bands_[6].setLowPass(sampleRate_, getParam(6));
        for (size_t i = 0; i < buffer.frames(); ++i) {
            float dryL = buffer.left[i], dryR = buffer.right[i];
            float wetL = dryL, wetR = dryR;
            for (auto& b : bands_) b.processStereo(wetL, wetR);
            buffer.left[i] = dryL + (wetL - dryL) * mix;
            buffer.right[i] = dryR + (wetR - dryR) * mix;
        }
    }
private:
    std::array<Biquad, 7> bands_;
};

// 2. PrGt Limiter
class PrGtLimiter final : public DspEffect {
public:
    PrGtLimiter() {
        params_ = {
            {"gain_db",   "Input Gain",  "dB", -12.0f,  18.0f,   0.0f,   0.0f},
            {"ceil_db",   "Ceiling",     "dB", -18.0f,   0.0f,  -0.3f,  -0.3f},
            {"thresh_db", "Comp Thresh", "dB", -36.0f,   0.0f, -10.0f, -10.0f},
            {"ratio",     "Comp Ratio",  ":1",   1.0f,  20.0f,   2.5f,   2.5f},
            {"release",   "Release",     "ms",  10.0f, 500.0f,  80.0f,  80.0f},
            {"gate_db",   "Noise Gate",  "dB", -80.0f, -20.0f, -75.0f, -75.0f}
        };
    }
    std::string name() const override { return "PrGt Limiter"; }
    std::string category() const override { return "Dynamics"; }
    void reset() override { env_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float inGain = dbToGain(getParam(0)), ceilLin = dbToGain(getParam(1));
        const float threshDb = getParam(2), ratio = getParam(3), gateLin = dbToGain(getParam(5));
        const float atkC = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * 0.002)));
        const float relC = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * (getParam(4) * 0.001))));
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            float l = dryL * inGain, r = dryR * inGain;
            const float peak = (std::max)(std::fabs(l), std::fabs(r));
            env_ = peak + ((peak > env_) ? atkC : relC) * (env_ - peak);
            float gain = (env_ < gateLin) ? 0.0f : 1.0f;
            if (gain > 0.0f) {
                const float envDb = gainToDb(env_);
                if (envDb > threshDb && ratio > 1.0f) {
                    gain *= dbToGain((threshDb + (envDb - threshDb) / ratio) - envDb);
                }
            }
            l *= gain; r *= gain;
            const float postPk = (std::max)(std::fabs(l), std::fabs(r));
            if (postPk > ceilLin && postPk > 1e-6f) {
                const float lg = ceilLin / postPk;
                l *= lg; r *= lg;
            }
            buffer.left[i] = dryL + (l - dryL) * mix;
            buffer.right[i] = dryR + (r - dryR) * mix;
        }
    }
private:
    float env_ = 0.0f;
};

// 3. PrGt Reverb 2
class PrGtReverb2 final : public DspEffect {
public:
    PrGtReverb2() {
        params_ = {
            {"size",     "Room Size",  "%",  0.1f,  0.98f, 0.65f, 0.65f},
            {"damp",     "Damping",    "%",  0.0f,  0.95f, 0.40f, 0.40f},
            {"predelay", "Pre-Delay",  "ms", 0.0f, 120.0f, 15.0f, 15.0f},
            {"width",    "Stereo Sep", "%",  0.0f,  1.0f,  0.85f, 0.85f},
            {"wet",      "Wet Level",  "%",  0.0f,  1.0f,  0.30f, 0.30f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Reverb 2"; }
    std::string category() const override { return "Delay / Reverb"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        const double sc = sr / 44100.0;
        static constexpr int kComb[4] = {1116, 1188, 1277, 1356};
        static constexpr int kAp[2] = {556, 441};
        for (int i = 0; i < 4; ++i) {
            combL_[i].assign(static_cast<size_t>(kComb[i] * sc), 0.0f);
            combR_[i].assign(static_cast<size_t>((kComb[i] + 23) * sc), 0.0f);
            combIdxL_[i] = combIdxR_[i] = 0; combStoreL_[i] = combStoreR_[i] = 0.0f;
        }
        for (int i = 0; i < 2; ++i) {
            apL_[i].assign(static_cast<size_t>(kAp[i] * sc), 0.0f);
            apR_[i].assign(static_cast<size_t>((kAp[i] + 23) * sc), 0.0f);
            apIdxL_[i] = apIdxR_[i] = 0;
        }
        preDelayBuf_.assign(static_cast<size_t>(sr * 0.15) + 16, 0.0f);
        preIdx_ = 0;
    }
    void reset() override {
        for (int i = 0; i < 4; ++i) {
            std::fill(combL_[i].begin(), combL_[i].end(), 0.0f);
            std::fill(combR_[i].begin(), combR_[i].end(), 0.0f);
            combStoreL_[i] = combStoreR_[i] = 0.0f;
        }
        for (int i = 0; i < 2; ++i) {
            std::fill(apL_[i].begin(), apL_[i].end(), 0.0f);
            std::fill(apR_[i].begin(), apR_[i].end(), 0.0f);
        }
        std::fill(preDelayBuf_.begin(), preDelayBuf_.end(), 0.0f);
    }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || preDelayBuf_.empty()) return;
        const float fb = 0.55f + getParam(0) * 0.40f, damp = getParam(1), dampInv = 1.0f - damp;
        const size_t preSmp = (std::min)(preDelayBuf_.size() - 1, static_cast<size_t>((getParam(2) * 0.001) * sampleRate_));
        const float width = getParam(3), wetAmt = getParam(4) * mix;
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            preDelayBuf_[preIdx_] = (dryL + dryR) * 0.25f;
            const float input = preDelayBuf_[(preIdx_ + preDelayBuf_.size() - preSmp) % preDelayBuf_.size()];
            preIdx_ = (preIdx_ + 1) % preDelayBuf_.size();
            float outL = 0.0f, outR = 0.0f;
            for (int c = 0; c < 4; ++c) {
                float yL = combL_[c][combIdxL_[c]];
                combStoreL_[c] = yL * dampInv + combStoreL_[c] * damp;
                combL_[c][combIdxL_[c]] = input + combStoreL_[c] * fb;
                combIdxL_[c] = (combIdxL_[c] + 1) % combL_[c].size();
                outL += yL;
                float yR = combR_[c][combIdxR_[c]];
                combStoreR_[c] = yR * dampInv + combStoreR_[c] * damp;
                combR_[c][combIdxR_[c]] = input + combStoreR_[c] * fb;
                combIdxR_[c] = (combIdxR_[c] + 1) % combR_[c].size();
                outR += yR;
            }
            for (int a = 0; a < 2; ++a) {
                float bL = apL_[a][apIdxL_[a]]; apL_[a][apIdxL_[a]] = outL + bL * 0.5f; outL = bL - outL;
                apIdxL_[a] = (apIdxL_[a] + 1) % apL_[a].size();
                float bR = apR_[a][apIdxR_[a]]; apR_[a][apIdxR_[a]] = outR + bR * 0.5f; outR = bR - outR;
                apIdxR_[a] = (apIdxR_[a] + 1) % apR_[a].size();
            }
            buffer.left[i] = dryL + (outL * (0.5f + 0.5f * width) + outR * (0.5f - 0.5f * width)) * wetAmt;
            buffer.right[i] = dryR + (outR * (0.5f + 0.5f * width) + outL * (0.5f - 0.5f * width)) * wetAmt;
        }
    }
private:
    std::array<std::vector<float>, 4> combL_, combR_;
    std::array<size_t, 4> combIdxL_{}, combIdxR_{};
    std::array<float, 4> combStoreL_{}, combStoreR_{};
    std::array<std::vector<float>, 2> apL_, apR_;
    std::array<size_t, 2> apIdxL_{}, apIdxR_{};
    std::vector<float> preDelayBuf_;
    size_t preIdx_ = 0;
};

// 4. PrGt Delay 3
class PrGtDelay3 final : public DspEffect {
public:
    PrGtDelay3() {
        params_ = {
            {"beats",    "Time (Steps)", "st",   1.0f,    16.0f,    3.0f,    3.0f},
            {"feedback", "Feedback",     "%",    0.0f,     0.90f,   0.42f,   0.42f},
            {"cutoff",   "Tone Cutoff",  "Hz", 400.0f, 16000.0f, 4500.0f, 4500.0f},
            {"pingpong", "Ping-Pong",    "%",    0.0f,     1.0f,    0.80f,   0.80f},
            {"wet",      "Wet Level",    "%",    0.0f,     1.0f,    0.35f,   0.35f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Delay 3"; }
    std::string category() const override { return "Delay / Reverb"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        const size_t cap = static_cast<size_t>(sr * 4.0);
        delayL_.assign(cap, 0.0f); delayR_.assign(cap, 0.0f);
        writeIdx_ = 0; lpL_ = lpR_ = 0.0f;
    }
    void reset() override {
        std::fill(delayL_.begin(), delayL_.end(), 0.0f);
        std::fill(delayR_.begin(), delayR_.end(), 0.0f);
        lpL_ = lpR_ = 0.0f;
    }
    void process(AudioBuffer& buffer, double bpm) override {
        if (bypassed || delayL_.empty()) return;
        const double stepSec = (60.0 / (std::max)(20.0, bpm)) * 0.25;
        const size_t dSmp = (std::max)(size_t(1),
            (std::min)(delayL_.size() - 1, static_cast<size_t>(stepSec * getParam(0) * sampleRate_)));
        const float fb = getParam(1), pp = getParam(3), wet = getParam(4) * mix;
        const float lpA = clampf(static_cast<float>(kTwoPi * getParam(2) / sampleRate_), 0.01f, 0.99f);
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const size_t rIdx = (writeIdx_ + delayL_.size() - dSmp) % delayL_.size();
            lpL_ += lpA * (delayL_[rIdx] - lpL_); lpR_ += lpA * (delayR_[rIdx] - lpR_);
            delayL_[writeIdx_] = clampf(buffer.left[i] + (lpL_ * (1.0f - pp) + lpR_ * pp) * fb, -4.0f, 4.0f);
            delayR_[writeIdx_] = clampf(buffer.right[i] + (lpR_ * (1.0f - pp) + lpL_ * pp) * fb, -4.0f, 4.0f);
            writeIdx_ = (writeIdx_ + 1) % delayL_.size();
            buffer.left[i] += lpL_ * wet; buffer.right[i] += lpR_ * wet;
        }
    }
private:
    std::vector<float> delayL_, delayR_;
    size_t writeIdx_ = 0; float lpL_ = 0.0f, lpR_ = 0.0f;
};

// 5. PrGt Soft Clipper
class PrGtSoftClipper final : public DspEffect {
public:
    PrGtSoftClipper() {
        params_ = {
            {"thresh", "Threshold", "dB", -18.0f, 0.0f, -3.0f, -3.0f},
            {"post",   "Post Gain", "dB", -12.0f, 6.0f,  0.0f,  0.0f}
        };
    }
    std::string name() const override { return "PrGt Soft Clipper"; }
    std::string category() const override { return "Distortion"; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float th = (std::max)(0.05f, dbToGain(getParam(0))), post = dbToGain(getParam(1));
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            buffer.left[i] = dryL + (th * std::tanh(dryL / th) * post - dryL) * mix;
            buffer.right[i] = dryR + (th * std::tanh(dryR / th) * post - dryR) * mix;
        }
    }
};

// 6. PrGt WaveShaper
class PrGtWaveShaper final : public DspEffect {
public:
    PrGtWaveShaper() {
        params_ = {
            {"drive", "Pre Drive", "x",   1.0f, 12.0f, 2.5f, 2.5f},
            {"bias",  "Asymmetry", "",   -0.5f,  0.5f, 0.0f, 0.0f},
            {"post",  "Output",    "%",   0.1f,  1.5f, 0.8f, 0.8f}
        };
    }
    std::string name() const override { return "PrGt WaveShaper"; }
    std::string category() const override { return "Distortion"; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float drive = getParam(0), bias = getParam(1), post = getParam(2), dc = std::tanh(bias);
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            buffer.left[i] = dryL + ((std::tanh(dryL * drive + bias) - dc) * post - dryL) * mix;
            buffer.right[i] = dryR + ((std::tanh(dryR * drive + bias) - dc) * post - dryR) * mix;
        }
    }
};

// 7. PrGt Chorus
class PrGtChorus final : public DspEffect {
public:
    PrGtChorus() {
        params_ = {
            {"rate",  "LFO Rate", "Hz", 0.1f,  6.0f, 0.8f,  0.8f},
            {"depth", "Depth",    "ms", 0.5f, 12.0f, 4.0f,  4.0f},
            {"wet",   "Wet Mix",  "%",  0.0f,  1.0f, 0.45f, 0.45f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Chorus"; }
    std::string category() const override { return "Modulation"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        const size_t cap = static_cast<size_t>(sr * 0.06) + 64;
        bufL_.assign(cap, 0.0f); bufR_.assign(cap, 0.0f); writeIdx_ = 0; phase_ = 0.0;
    }
    void reset() override {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f); std::fill(bufR_.begin(), bufR_.end(), 0.0f); phase_ = 0.0;
    }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || bufL_.empty()) return;
        const double rate = getParam(0);
        const float depthS = static_cast<float>((getParam(1) * 0.001) * sampleRate_);
        const float baseS = static_cast<float>(0.010 * sampleRate_);
        const float wet = getParam(2) * mix;
        const size_t N = bufL_.size();
        auto rf = [N](const std::vector<float>& b, size_t w, float d) {
            float pos = static_cast<float>(w) - d;
            while (pos < 0.0f) pos += static_cast<float>(N);
            const size_t i0 = static_cast<size_t>(pos) % N, i1 = (i0 + 1) % N;
            const float f = pos - std::floor(pos);
            return b[i0] * (1.0f - f) + b[i1] * f;
        };
        for (size_t i = 0; i < buffer.frames(); ++i) {
            bufL_[writeIdx_] = buffer.left[i]; bufR_[writeIdx_] = buffer.right[i];
            const float l1 = 0.5f + 0.5f * std::sin(static_cast<float>(phase_));
            const float l2 = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ + kPi * 0.5));
            const float l3 = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ + kPi));
            const float l4 = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ + kPi * 1.5));
            const float wL = 0.5f * (rf(bufL_, writeIdx_, baseS + l1 * depthS) + rf(bufL_, writeIdx_, baseS + l3 * depthS));
            const float wR = 0.5f * (rf(bufR_, writeIdx_, baseS + l2 * depthS) + rf(bufR_, writeIdx_, baseS + l4 * depthS));
            buffer.left[i] = buffer.left[i] * (1.0f - wet * 0.5f) + wL * wet;
            buffer.right[i] = buffer.right[i] * (1.0f - wet * 0.5f) + wR * wet;
            writeIdx_ = (writeIdx_ + 1) % N;
            phase_ += kTwoPi * rate / sampleRate_;
            if (phase_ > kTwoPi) phase_ -= kTwoPi;
        }
    }
private:
    std::vector<float> bufL_, bufR_;
    size_t writeIdx_ = 0; double phase_ = 0.0;
};

// 8. PrGt Love Filter
class PrGtLoveFilter final : public DspEffect {
public:
    PrGtLoveFilter() {
        params_ = {
            {"cutoff",  "Cutoff",    "Hz", 60.0f, 16000.0f, 2400.0f, 2400.0f},
            {"res",     "Resonance", "%",   0.0f,     0.92f,   0.30f,   0.30f},
            {"mode",    "LP/BP/HP",  "",    0.0f,     2.0f,    0.0f,    0.0f},
            {"lfo_hz",  "LFO Rate",  "Hz",  0.0f,    12.0f,    0.5f,    0.5f},
            {"lfo_amt", "LFO Depth", "%",   0.0f,     1.0f,    0.20f,   0.20f}
        };
    }
    std::string name() const override { return "PrGt Love Filter"; }
    std::string category() const override { return "Filter / EQ"; }
    void reset() override { ic1L_ = ic2L_ = ic1R_ = ic2R_ = 0.0f; lfoPhase_ = 0.0; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float baseCut = getParam(0), res = getParam(1), mode = getParam(2), lfoAmt = getParam(4);
        const double lfoHz = getParam(3);
        const float k = 2.0f - 1.9f * res;
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float cut = clampf(baseCut * std::pow(2.0f, std::sin(static_cast<float>(lfoPhase_)) * lfoAmt * 2.5f),
                                     40.0f, static_cast<float>(sampleRate_ * 0.42));
            const float g = std::tan(static_cast<float>(kPi * cut / sampleRate_));
            const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            auto step = [&](float v0, float& ic1, float& ic2) {
                const float v3 = v0 - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
                ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
                const float lp = v2, bp = v1, hp = v0 - k * v1 - v2;
                return (mode <= 1.0f) ? (lp * (1.0f - mode) + bp * mode) : (bp * (2.0f - mode) + hp * (mode - 1.0f));
            };
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            buffer.left[i] = dryL + (step(dryL, ic1L_, ic2L_) - dryL) * mix;
            buffer.right[i] = dryR + (step(dryR, ic1R_, ic2R_) - dryR) * mix;
            lfoPhase_ += kTwoPi * lfoHz / sampleRate_;
            if (lfoPhase_ > kTwoPi) lfoPhase_ -= kTwoPi;
        }
    }
private:
    float ic1L_ = 0.0f, ic2L_ = 0.0f, ic1R_ = 0.0f, ic2R_ = 0.0f;
    double lfoPhase_ = 0.0;
};

// 9. PrGt Gross Time
class PrGtGrossTime final : public DspEffect {
public:
    PrGtGrossTime() {
        params_ = {
            {"mode",   "Time Mode",  "",  0.0f, 3.0f, 1.0f,  1.0f},
            {"gate",   "Gate Depth", "%", 0.0f, 1.0f, 0.75f, 0.75f},
            {"smooth", "De-Click",   "%", 0.0f, 1.0f, 0.25f, 0.25f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Gross Time"; }
    std::string category() const override { return "Time / Glitch"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        const size_t cap = static_cast<size_t>(sr * 4.0);
        ringL_.assign(cap, 0.0f); ringR_.assign(cap, 0.0f); writePos_ = 0; beatPhase_ = 0.0;
    }
    void reset() override {
        std::fill(ringL_.begin(), ringL_.end(), 0.0f); std::fill(ringR_.begin(), ringR_.end(), 0.0f); beatPhase_ = 0.0;
    }
    void process(AudioBuffer& buffer, double bpm) override {
        if (bypassed || ringL_.empty()) return;
        const int mode = static_cast<int>(std::round(getParam(0)));
        const float gateDepth = getParam(1);
        const double beatSmp = (60.0 / (std::max)(20.0, bpm)) * sampleRate_;
        const size_t N = ringL_.size();
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            ringL_[writePos_] = dryL; ringR_[writePos_] = dryR;
            float wetL = dryL, wetR = dryR;
            if (mode == 1) {
                const size_t rIdx = (writePos_ + N - static_cast<size_t>(beatPhase_ * 0.5) % N) % N;
                wetL = ringL_[rIdx]; wetR = ringR_[rIdx];
            } else if (mode == 2) {
                const double sub = beatSmp * 0.25;
                const size_t rIdx = (writePos_ + N - static_cast<size_t>(beatPhase_ - std::fmod(beatPhase_, sub)) % N) % N;
                wetL = ringL_[rIdx]; wetR = ringR_[rIdx];
            } else if (mode == 3) {
                const float env = (std::fmod(beatPhase_ / (beatSmp * 0.5), 1.0) < 0.55) ? 1.0f : (1.0f - gateDepth);
                wetL = dryL * env; wetR = dryR * env;
            }
            buffer.left[i] = dryL + (wetL - dryL) * mix;
            buffer.right[i] = dryR + (wetR - dryR) * mix;
            writePos_ = (writePos_ + 1) % N;
            beatPhase_ += 1.0;
            if (beatPhase_ >= beatSmp) beatPhase_ -= beatSmp;
        }
    }
private:
    std::vector<float> ringL_, ringR_;
    size_t writePos_ = 0; double beatPhase_ = 0.0;
};

// 10. PrGt Maximus
class PrGtMaximus final : public DspEffect {
public:
    PrGtMaximus() {
        params_ = {
            {"low_gain",   "Low Band Gain",  "dB",  -12.0f,   12.0f,    1.5f,    1.5f},
            {"mid_gain",   "Mid Band Gain",  "dB",  -12.0f,   12.0f,    0.5f,    0.5f},
            {"high_gain",  "High Band Gain", "dB",  -12.0f,   12.0f,    1.5f,    1.5f},
            {"low_xover",  "Low Crossover",  "Hz",   80.0f,  400.0f,  200.0f,  200.0f},
            {"high_xover", "High Crossover", "Hz", 1500.0f, 7000.0f, 3200.0f, 3200.0f},
            {"ceiling",    "Master Ceiling", "dB",   -6.0f,    0.0f,   -0.2f,   -0.2f}
        };
    }
    std::string name() const override { return "PrGt Maximus"; }
    std::string category() const override { return "Dynamics"; }
    void reset() override { lpLowL_ = lpLowR_ = lpHighL_ = lpHighR_ = envLow_ = envMid_ = envHigh_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float gL = dbToGain(getParam(0)), gM = dbToGain(getParam(1)), gH = dbToGain(getParam(2));
        const float aL = clampf(static_cast<float>(kTwoPi * getParam(3) / sampleRate_), 0.001f, 0.9f);
        const float aH = clampf(static_cast<float>(kTwoPi * getParam(4) / sampleRate_), 0.005f, 0.95f);
        const float ceilLin = (std::max)(0.05f, dbToGain(getParam(5)));
        auto comp = [](float& l, float& r, float& env, float th, float rat) {
            const float pk = (std::max)(std::fabs(l), std::fabs(r));
            env = pk > env ? (0.85f * env + 0.15f * pk) : (0.996f * env + 0.004f * pk);
            if (env > th) { const float g = (th + (env - th) / rat) / (std::max)(env, 1e-6f); l *= g; r *= g; }
        };
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            lpLowL_ += aL * (dryL - lpLowL_); lpLowR_ += aL * (dryR - lpLowR_);
            lpHighL_ += aH * (dryL - lpHighL_); lpHighR_ += aH * (dryR - lpHighR_);
            float lowL = lpLowL_ * gL, lowR = lpLowR_ * gL;
            float midL = (lpHighL_ - lpLowL_) * gM, midR = (lpHighR_ - lpLowR_) * gM;
            float hiL = (dryL - lpHighL_) * gH, hiR = (dryR - lpHighR_) * gH;
            comp(lowL, lowR, envLow_, 0.45f, 3.0f);
            comp(midL, midR, envMid_, 0.40f, 2.5f);
            comp(hiL, hiR, envHigh_, 0.35f, 2.5f);
            buffer.left[i] = dryL + (ceilLin * std::tanh((lowL + midL + hiL) / ceilLin) - dryL) * mix;
            buffer.right[i] = dryR + (ceilLin * std::tanh((lowR + midR + hiR) / ceilLin) - dryR) * mix;
        }
    }
private:
    float lpLowL_ = 0.0f, lpLowR_ = 0.0f, lpHighL_ = 0.0f, lpHighR_ = 0.0f;
    float envLow_ = 0.0f, envMid_ = 0.0f, envHigh_ = 0.0f;
};

// 11. PrGt Soundgoodizer
class PrGtSoundgoodizer final : public DspEffect {
public:
    PrGtSoundgoodizer() {
        params_ = {
            {"amount", "Amount",     "%", 0.0f, 1.0f, 0.45f, 0.45f},
            {"preset", "Preset A-D", "",  0.0f, 3.0f, 0.0f,  0.0f}
        };
    }
    std::string name() const override { return "PrGt Soundgoodizer"; }
    std::string category() const override { return "Dynamics"; }
    void reset() override { lowL_ = lowR_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float amt = getParam(0) * mix;
        const int m = (std::max)(0, (std::min)(3, static_cast<int>(std::round(getParam(1)))));
        static constexpr float kLowB[4]  = {1.35f, 1.15f, 1.50f, 1.25f};
        static constexpr float kHighB[4] = {1.30f, 1.45f, 1.20f, 1.55f};
        static constexpr float kDrv[4]   = {1.80f, 1.50f, 2.20f, 2.00f};
        const float a = clampf(static_cast<float>(kTwoPi * 240.0 / sampleRate_), 0.002f, 0.5f);
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            lowL_ += a * (dryL - lowL_); lowR_ += a * (dryR - lowR_);
            const float eL = std::tanh((lowL_ * kLowB[m] + (dryL - lowL_) * kHighB[m]) * kDrv[m]) / std::tanh(kDrv[m]);
            const float eR = std::tanh((lowR_ * kLowB[m] + (dryR - lowR_) * kHighB[m]) * kDrv[m]) / std::tanh(kDrv[m]);
            buffer.left[i] = dryL + (eL - dryL) * amt;
            buffer.right[i] = dryR + (eR - dryR) * amt;
        }
    }
private:
    float lowL_ = 0.0f, lowR_ = 0.0f;
};

// 12. PrGt Vocodex (16-Band Channel Vocoder with Internal Saw-Chord Carrier)
class PrGtVocodex final : public DspEffect {
public:
    static constexpr int kBands = 16;

    PrGtVocodex() {
        params_ = {
            {"carrier_note", "Carrier Pitch", "st",  36.0f,  72.0f,  50.0f,  50.0f}, // D3
            {"formant",      "Formant Shift", "st", -12.0f,  12.0f,   0.0f,   0.0f},
            {"bandwidth",    "Band Q",        "Q",    2.0f,  14.0f,   5.5f,   5.5f},
            {"release",      "Env Release",   "ms",   5.0f, 180.0f,  35.0f,  35.0f},
            {"wet",          "Vocoder Wet",   "%",    0.0f,   1.0f,   0.85f,  0.85f}
        };
        prepare(48000.0);
    }

    std::string name() const override { return "PrGt Vocodex"; }
    std::string category() const override { return "Spectral / Vocal"; }

    void prepare(double sr) override {
        sampleRate_ = sr;
        reset();
    }

    void reset() override {
        for (int b = 0; b < kBands; ++b) {
            modFilters_[b].reset();
            carFilters_[b].reset();
            envelopes_[b] = 0.0f;
        }
        carPhases_.fill(0.0);
    }

    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float rootNote = getParam(0);
        const float formantMul = std::pow(2.0f, getParam(1) / 12.0f);
        const float q = getParam(2);
        const float relC = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * (getParam(3) * 0.001))));
        const float atkC = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * 0.004)));
        const float wetAmt = getParam(4) * mix;

        // Logarithmically spaced analysis & synthesis bands (120 Hz -> 8200 Hz)
        for (int b = 0; b < kBands; ++b) {
            const float frac = static_cast<float>(b) / static_cast<float>(kBands - 1);
            const float fMod = 120.0f * std::pow(68.0f, frac);
            const float fCar = clampf(fMod * formantMul, 80.0f, static_cast<float>(sampleRate_ * 0.43));
            modFilters_[b].setBandPass(sampleRate_, fMod, q);
            carFilters_[b].setBandPass(sampleRate_, fCar, q);
        }

        // Rich minor-7th chord sawtooth carrier stack
        static constexpr float kChordOffsets[4] = {0.0f, 3.0f, 7.0f, 10.0f};
        float freqs[4];
        for (int v = 0; v < 4; ++v) freqs[v] = midiNoteToFreq(rootNote + kChordOffsets[v]);

        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i];
            const float dryR = buffer.right[i];
            const float modIn = 0.5f * (dryL + dryR);

            float carL = 0.0f, carR = 0.0f;
            for (int v = 0; v < 4; ++v) {
                carPhases_[v] += freqs[v] / sampleRate_;
                if (carPhases_[v] >= 1.0) carPhases_[v] -= 1.0;
                const float saw = static_cast<float>(2.0 * carPhases_[v] - 1.0);
                carL += saw * ((v % 2 == 0) ? 0.30f : 0.20f);
                carR += saw * ((v % 2 == 1) ? 0.30f : 0.20f);
            }

            float vocL = 0.0f, vocR = 0.0f;
            for (int b = 0; b < kBands; ++b) {
                const float mBand = std::fabs(modFilters_[b].processMono(modIn));
                const float c = (mBand > envelopes_[b]) ? atkC : relC;
                envelopes_[b] = mBand + c * (envelopes_[b] - mBand);

                float cL = carL, cR = carR;
                carFilters_[b].processStereo(cL, cR);
                const float gain = envelopes_[b] * 3.8f;
                vocL += cL * gain;
                vocR += cR * gain;
            }

            vocL = std::tanh(vocL);
            vocR = std::tanh(vocR);
            buffer.left[i] = dryL + (vocL - dryL) * wetAmt;
            buffer.right[i] = dryR + (vocR - dryR) * wetAmt;
        }
    }

private:
    std::array<Biquad, kBands> modFilters_;
    std::array<Biquad, kBands> carFilters_;
    std::array<float, kBands> envelopes_{};
    std::array<double, 4> carPhases_{};
};

// 13. PrGt Pitcher (Real-Time Autocorrelation Pitch Tracker + Scale-Quantized Pitch Shifter)
class PrGtPitcher final : public DspEffect {
public:
    PrGtPitcher() {
        params_ = {
            {"key",    "Key Root (C=0)", "",   0.0f, 11.0f, 2.0f,  2.0f}, // D
            {"scale",  "Scale Mode",     "",   0.0f,  3.0f, 2.0f,  2.0f}, // 0=Chrom,1=Maj,2=Min,3=Pent
            {"speed",  "Retune Speed",   "%",  0.0f,  1.0f, 0.78f, 0.78f},
            {"wet",    "Wet Mix",        "%",  0.0f,  1.0f, 1.0f,  1.0f}
        };
        prepare(48000.0);
    }

    std::string name() const override { return "PrGt Pitcher"; }
    std::string category() const override { return "Spectral / Vocal"; }

    void prepare(double sr) override {
        sampleRate_ = sr;
        ringL_.assign(4096, 0.0f);
        ringR_.assign(4096, 0.0f);
        analysisBuf_.assign(1024, 0.0f);
        writePos_ = 0;
        analysisIdx_ = 0;
        shiftPhase_ = 0.0f;
        currentRatio_ = 1.0f;
        targetRatio_ = 1.0f;
    }

    void reset() override {
        std::fill(ringL_.begin(), ringL_.end(), 0.0f);
        std::fill(ringR_.begin(), ringR_.end(), 0.0f);
        std::fill(analysisBuf_.begin(), analysisBuf_.end(), 0.0f);
        currentRatio_ = targetRatio_ = 1.0f;
    }

    void process(AudioBuffer& buffer, double) override {
        if (bypassed || ringL_.empty()) return;
        const int root = static_cast<int>(std::round(getParam(0))) % 12;
        const int scaleMode = (std::max)(0, (std::min)(3, static_cast<int>(std::round(getParam(1)))));
        const float speed = getParam(2);
        const float wetAmt = getParam(3) * mix;

        const size_t N = ringL_.size();
        const float grainLen = static_cast<float>(sampleRate_ * 0.032); // 32ms crossfade grain
        const float smoothAlpha = 0.0005f + speed * 0.015f;

        auto readInterp = [N](const std::vector<float>& b, size_t w, float delay) {
            float pos = static_cast<float>(w) - delay;
            while (pos < 0.0f) pos += static_cast<float>(N);
            const size_t i0 = static_cast<size_t>(pos) % N;
            const size_t i1 = (i0 + 1) % N;
            const float f = pos - std::floor(pos);
            return b[i0] * (1.0f - f) + b[i1] * f;
        };

        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i];
            const float dryR = buffer.right[i];
            ringL_[writePos_] = dryL;
            ringR_[writePos_] = dryR;

            analysisBuf_[analysisIdx_] = 0.5f * (dryL + dryR);
            analysisIdx_++;
            if (analysisIdx_ >= analysisBuf_.size()) {
                analysisIdx_ = 0;
                const float detectedHz = estimatePitchHz();
                if (detectedHz > 65.0f && detectedHz < 1100.0f) {
                    const float midi = freqToMidiNote(detectedHz);
                    const float snappedMidi = snapToScale(midi, root, scaleMode);
                    targetRatio_ = clampf(std::pow(2.0f, (snappedMidi - midi) / 12.0f), 0.70f, 1.42f);
                } else {
                    targetRatio_ = 1.0f;
                }
            }

            currentRatio_ += (targetRatio_ - currentRatio_) * smoothAlpha;

            // Dual-tap Hann-windowed overlap-add delay pitch shifter
            const float rateDelta = 1.0f - currentRatio_;
            shiftPhase_ += rateDelta / grainLen;
            while (shiftPhase_ >= 1.0f) shiftPhase_ -= 1.0f;
            while (shiftPhase_ < 0.0f) shiftPhase_ += 1.0f;

            const float p1 = shiftPhase_;
            const float p2 = (shiftPhase_ + 0.5f >= 1.0f) ? (shiftPhase_ - 0.5f) : (shiftPhase_ + 0.5f);
            const float w1 = 0.5f - 0.5f * std::cos(static_cast<float>(kTwoPi) * p1);
            const float w2 = 0.5f - 0.5f * std::cos(static_cast<float>(kTwoPi) * p2);

            const float d1 = 4.0f + p1 * grainLen;
            const float d2 = 4.0f + p2 * grainLen;

            const float outL = readInterp(ringL_, writePos_, d1) * w1 + readInterp(ringL_, writePos_, d2) * w2;
            const float outR = readInterp(ringR_, writePos_, d1) * w1 + readInterp(ringR_, writePos_, d2) * w2;

            buffer.left[i] = dryL + (outL - dryL) * wetAmt;
            buffer.right[i] = dryR + (outR - dryR) * wetAmt;
            writePos_ = (writePos_ + 1) % N;
        }
    }

private:
    float estimatePitchHz() const {
        const size_t W = analysisBuf_.size() / 2;
        float energy = 0.0f;
        for (size_t i = 0; i < W; ++i) energy += analysisBuf_[i] * analysisBuf_[i];
        if (energy < 0.002f) return 0.0f;

        const size_t minLag = (std::max)(size_t(24), static_cast<size_t>(sampleRate_ / 1000.0));
        const size_t maxLag = (std::min)(W - 1, static_cast<size_t>(sampleRate_ / 75.0));
        size_t bestLag = 0;
        float bestCorr = -1.0f;

        for (size_t lag = minLag; lag <= maxLag; lag += 2) {
            float corr = 0.0f;
            for (size_t i = 0; i < W; i += 2) {
                corr += analysisBuf_[i] * analysisBuf_[i + lag];
            }
            if (corr > bestCorr) {
                bestCorr = corr;
                bestLag = lag;
            }
        }
        if (bestLag == 0 || bestCorr < energy * 0.25f) return 0.0f;
        return static_cast<float>(sampleRate_ / static_cast<double>(bestLag));
    }

    static float snapToScale(float midiNote, int root, int scaleMode) {
        static constexpr bool kScaleMask[4][12] = {
            {1,1,1,1,1,1,1,1,1,1,1,1}, // Chromatic
            {1,0,1,0,1,1,0,1,0,1,0,1}, // Major
            {1,0,1,1,0,1,0,1,1,0,1,0}, // Natural Minor
            {1,0,0,1,0,1,0,1,0,0,1,0}  // Minor Pentatonic
        };
        const int base = static_cast<int>(std::round(midiNote));
        int bestNote = base;
        float bestDist = 999.0f;
        for (int candidate = base - 3; candidate <= base + 3; ++candidate) {
            const int deg = ((candidate - root) % 12 + 12) % 12;
            if (kScaleMask[scaleMode][deg]) {
                const float d = std::fabs(static_cast<float>(candidate) - midiNote);
                if (d < bestDist) {
                    bestDist = d;
                    bestNote = candidate;
                }
            }
        }
        return static_cast<float>(bestNote);
    }

    std::vector<float> ringL_, ringR_, analysisBuf_;
    size_t writePos_ = 0;
    size_t analysisIdx_ = 0;
    float shiftPhase_ = 0.0f;
    float currentRatio_ = 1.0f;
    float targetRatio_ = 1.0f;
};


// 14. PrGt Transient Processor (Dual-Envelope Attack Punch & Sustain Shaper)
class PrGtTransientProcessor final : public DspEffect {
public:
    PrGtTransientProcessor() {
        params_ = {
            {"attack",  "Attack Punch",  "dB", -12.0f, 12.0f, 3.0f, 3.0f},
            {"sustain", "Release Body",  "dB", -12.0f, 12.0f, 0.0f, 0.0f},
            {"drive",   "Output Drive",  "x",    1.0f,  3.0f, 1.0f, 1.0f}
        };
    }
    std::string name() const override { return "PrGt Transient Processor"; }
    std::string category() const override { return "Dynamics"; }
    void reset() override { fastEnv_ = slowEnv_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float atkAmt = getParam(0) / 12.0f;
        const float susAmt = getParam(1) / 12.0f;
        const float drv = getParam(2);
        const float fastA = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * 0.004)));
        const float slowA = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * 0.065)));
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            const float x = (std::max)(std::fabs(dryL), std::fabs(dryR));
            fastEnv_ = x + fastA * (fastEnv_ - x);
            slowEnv_ = x + slowA * (slowEnv_ - x);
            const float diff = fastEnv_ - slowEnv_;
            float gain = 1.0f;
            if (diff > 0.0f) gain *= std::pow(2.0f, clampf(diff * 8.0f * atkAmt, -1.5f, 1.5f));
            else gain *= std::pow(2.0f, clampf((-diff) * 8.0f * susAmt, -1.5f, 1.5f));
            const float wL = std::tanh(dryL * gain * drv);
            const float wR = std::tanh(dryR * gain * drv);
            buffer.left[i] = dryL + (wL - dryL) * mix;
            buffer.right[i] = dryR + (wR - dryR) * mix;
        }
    }
private:
    float fastEnv_ = 0.0f, slowEnv_ = 0.0f;
};

// 15. PrGt Convolver (Real-Time Partitioned Multi-Tap FIR Impulse Response Reverb)
class PrGtConvolver final : public DspEffect {
public:
    PrGtConvolver() {
        params_ = {
            {"space",   "IR Space (0-4)", "",   0.0f, 4.0f, 0.0f,  0.0f}, // Hall/Plate/Booth/Cathedral/Reverse
            {"decay",   "IR Length",      "s",  0.2f, 2.5f, 1.0f,  1.0f},
            {"wet",     "Wet Level",      "%",  0.0f, 1.0f, 0.35f, 0.35f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Convolver"; }
    std::string category() const override { return "Delay / Reverb"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        const size_t cap = static_cast<size_t>(sr * 3.0) + 64;
        histL_.assign(cap, 0.0f); histR_.assign(cap, 0.0f);
        writePos_ = 0;
        rebuildIr();
    }
    void reset() override {
        std::fill(histL_.begin(), histL_.end(), 0.0f);
        std::fill(histR_.begin(), histR_.end(), 0.0f);
    }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || histL_.empty()) return;
        const int sp = static_cast<int>(std::round(getParam(0)));
        const float dec = getParam(1);
        if (sp != lastSpace_ || std::fabs(dec - lastDecay_) > 0.05f) {
            lastSpace_ = sp; lastDecay_ = dec; rebuildIr();
        }
        const float wet = getParam(2) * mix;
        const size_t N = histL_.size();
        for (size_t i = 0; i < buffer.frames(); ++i) {
            histL_[writePos_] = buffer.left[i];
            histR_[writePos_] = buffer.right[i];
            float cL = 0.0f, cR = 0.0f;
            for (const auto& tap : taps_) {
                const size_t rL = (writePos_ + N - tap.delayL) % N;
                const size_t rR = (writePos_ + N - tap.delayR) % N;
                cL += histL_[rL] * tap.gainL;
                cR += histR_[rR] * tap.gainR;
            }
            buffer.left[i] += cL * wet;
            buffer.right[i] += cR * wet;
            writePos_ = (writePos_ + 1) % N;
        }
    }
private:
    struct IrTap { size_t delayL, delayR; float gainL, gainR; };
    void rebuildIr() {
        taps_.clear();
        const int sp = (std::max)(0, (std::min)(4, lastSpace_));
        const float dur = clampf(lastDecay_, 0.2f, 2.5f);
        const int count = (sp == 2) ? 24 : 48;
        uint32_t rng = 0x1948271u + static_cast<uint32_t>(sp * 97);
        auto rand01 = [&]() {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<float>((rng >> 8) & 0xFFFFu) / 65535.0f;
        };
        for (int k = 0; k < count; ++k) {
            const float norm = (static_cast<float>(k) + 0.5f) / static_cast<float>(count);
            const float spread = (sp == 3) ? 1.4f : (sp == 2 ? 0.35f : 1.0f);
            const double secL = 0.012 + std::pow(norm, 1.35f) * dur * spread;
            const double secR = secL + 0.002 + rand01() * 0.008;
            float env = (sp == 4) ? std::pow(norm, 2.2f) : std::exp(-norm * (sp == 1 ? 2.4f : 3.8f));
            const float signL = (rand01() > 0.5f) ? 1.0f : -1.0f;
            const float signR = (rand01() > 0.5f) ? 1.0f : -1.0f;
            const float normScale = 1.6f / std::sqrt(static_cast<float>(count));
            const size_t maxD = histL_.size() - 2;
            taps_.push_back({
                (std::min)(maxD, static_cast<size_t>(secL * sampleRate_)),
                (std::min)(maxD, static_cast<size_t>(secR * sampleRate_)),
                signL * env * normScale,
                signR * env * normScale
            });
        }
    }
    std::vector<float> histL_, histR_;
    std::vector<IrTap> taps_;
    size_t writePos_ = 0;
    int lastSpace_ = -1;
    float lastDecay_ = -1.0f;
};

// 16. PrGt Stereo Shaper (Mid/Side Matrix + Haas Micro-Delay + Phase Invert)
class PrGtStereoShaper final : public DspEffect {
public:
    PrGtStereoShaper() {
        params_ = {
            {"width",  "Stereo Width", "%",  0.0f,  2.0f, 1.25f, 1.25f},
            {"haas",   "Haas Delay",   "ms", 0.0f, 22.0f, 4.0f,  4.0f},
            {"invert", "Invert R Ph",  "",   0.0f,  1.0f, 0.0f,  0.0f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Stereo Shaper"; }
    std::string category() const override { return "Spatial"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        delayR_.assign(static_cast<size_t>(sr * 0.04) + 32, 0.0f);
        writePos_ = 0;
    }
    void reset() override { std::fill(delayR_.begin(), delayR_.end(), 0.0f); }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || delayR_.empty()) return;
        const float w = getParam(0);
        const size_t dSmp = (std::min)(delayR_.size() - 1, static_cast<size_t>((getParam(1) * 0.001) * sampleRate_));
        const float inv = (getParam(2) >= 0.5f) ? -1.0f : 1.0f;
        const size_t N = delayR_.size();
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            delayR_[writePos_] = dryR;
            const float delR = delayR_[(writePos_ + N - dSmp) % N] * inv;
            writePos_ = (writePos_ + 1) % N;
            const float mid = 0.5f * (dryL + delR);
            const float side = 0.5f * (dryL - delR) * w;
            buffer.left[i] = dryL + ((mid + side) - dryL) * mix;
            buffer.right[i] = dryR + ((mid - side) - dryR) * mix;
        }
    }
private:
    std::vector<float> delayR_;
    size_t writePos_ = 0;
};

// 17. PrGt Phaser (6-Stage Stereo All-Pass Cascaded Phaser)
class PrGtPhaser final : public DspEffect {
public:
    PrGtPhaser() {
        params_ = {
            {"rate",  "Sweep Rate", "Hz", 0.05f, 8.0f, 0.55f, 0.55f},
            {"depth", "Depth",      "%",  0.0f,  1.0f, 0.75f, 0.75f},
            {"fb",    "Feedback",   "%",  0.0f,  0.85f, 0.45f, 0.45f}
        };
    }
    std::string name() const override { return "PrGt Phaser"; }
    std::string category() const override { return "Modulation"; }
    void reset() override { apL_.fill(0.0f); apR_.fill(0.0f); fbL_ = fbR_ = 0.0f; phase_ = 0.0; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const double rate = getParam(0);
        const float depth = getParam(1), fb = getParam(2);
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float lfoL = 0.5f + 0.5f * std::sin(static_cast<float>(phase_));
            const float lfoR = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ + kPi * 0.5));
            const float fL = 220.0f + lfoL * depth * 3400.0f;
            const float fR = 220.0f + lfoR * depth * 3400.0f;
            const float aL = clampf((1.0f - static_cast<float>(kPi * fL / sampleRate_)) / (1.0f + static_cast<float>(kPi * fL / sampleRate_)), -0.95f, 0.95f);
            const float aR = clampf((1.0f - static_cast<float>(kPi * fR / sampleRate_)) / (1.0f + static_cast<float>(kPi * fR / sampleRate_)), -0.95f, 0.95f);

            float yL = buffer.left[i] + fbL_ * fb;
            float yR = buffer.right[i] + fbR_ * fb;
            for (int s = 0; s < 6; ++s) {
                const float nextL = -aL * yL + apL_[s]; apL_[s] = yL + aL * nextL; yL = nextL;
                const float nextR = -aR * yR + apR_[s]; apR_[s] = yR + aR * nextR; yR = nextR;
            }
            fbL_ = clampf(yL, -2.0f, 2.0f); fbR_ = clampf(yR, -2.0f, 2.0f);
            buffer.left[i] = buffer.left[i] + ((0.5f * (buffer.left[i] + yL)) - buffer.left[i]) * mix;
            buffer.right[i] = buffer.right[i] + ((0.5f * (buffer.right[i] + yR)) - buffer.right[i]) * mix;

            phase_ += kTwoPi * rate / sampleRate_;
            if (phase_ > kTwoPi) phase_ -= kTwoPi;
        }
    }
private:
    std::array<float, 6> apL_{}, apR_{};
    float fbL_ = 0.0f, fbR_ = 0.0f;
    double phase_ = 0.0;
};

// 18. PrGt Flanger (Through-Zero Sub-10ms Jet Comb Flanger)
class PrGtFlanger final : public DspEffect {
public:
    PrGtFlanger() {
        params_ = {
            {"rate",  "LFO Rate", "Hz",  0.05f, 5.0f, 0.35f, 0.35f},
            {"depth", "Depth",    "ms",  0.2f,  8.0f, 3.5f,  3.5f},
            {"fb",    "Feedback", "%",  -0.85f, 0.85f, 0.55f, 0.55f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Flanger"; }
    std::string category() const override { return "Modulation"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        const size_t cap = static_cast<size_t>(sr * 0.03) + 64;
        bufL_.assign(cap, 0.0f); bufR_.assign(cap, 0.0f);
        writePos_ = 0; phase_ = 0.0;
    }
    void reset() override {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f); std::fill(bufR_.begin(), bufR_.end(), 0.0f); phase_ = 0.0;
    }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || bufL_.empty()) return;
        const double rate = getParam(0);
        const float maxD = static_cast<float>((getParam(1) * 0.001) * sampleRate_);
        const float fb = getParam(2);
        const size_t N = bufL_.size();
        auto rf = [N](const std::vector<float>& b, size_t w, float d) {
            float pos = static_cast<float>(w) - d;
            while (pos < 0.0f) pos += static_cast<float>(N);
            const size_t i0 = static_cast<size_t>(pos) % N, i1 = (i0 + 1) % N;
            const float f = pos - std::floor(pos);
            return b[i0] * (1.0f - f) + b[i1] * f;
        };
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dL = 2.0f + (0.5f + 0.5f * std::sin(static_cast<float>(phase_))) * maxD;
            const float dR = 2.0f + (0.5f + 0.5f * std::sin(static_cast<float>(phase_ + 0.8))) * maxD;
            const float tapL = rf(bufL_, writePos_, dL);
            const float tapR = rf(bufR_, writePos_, dR);
            bufL_[writePos_] = clampf(buffer.left[i] + tapL * fb, -3.0f, 3.0f);
            bufR_[writePos_] = clampf(buffer.right[i] + tapR * fb, -3.0f, 3.0f);
            writePos_ = (writePos_ + 1) % N;
            buffer.left[i] = buffer.left[i] + ((buffer.left[i] + tapL) * 0.65f - buffer.left[i]) * mix;
            buffer.right[i] = buffer.right[i] + ((buffer.right[i] + tapR) * 0.65f - buffer.right[i]) * mix;
            phase_ += kTwoPi * rate / sampleRate_;
            if (phase_ > kTwoPi) phase_ -= kTwoPi;
        }
    }
private:
    std::vector<float> bufL_, bufR_;
    size_t writePos_ = 0; double phase_ = 0.0;
};

// 19. PrGt Bitcrusher (Lo-Fi Sample-Rate Reducer + Bit Quantizer + Vinyl Noise)
class PrGtBitcrusher final : public DspEffect {
public:
    PrGtBitcrusher() {
        params_ = {
            {"bits",    "Bit Depth",     "bit", 2.0f, 16.0f, 8.0f,  8.0f},
            {"ds",      "Downsample",    "x",   1.0f, 24.0f, 4.0f,  4.0f},
            {"crackle", "Vinyl Crackle", "%",   0.0f,  1.0f, 0.12f, 0.12f}
        };
    }
    std::string name() const override { return "PrGt Bitcrusher"; }
    std::string category() const override { return "Distortion"; }
    void reset() override { holdL_ = holdR_ = 0.0f; counter_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const float levels = std::pow(2.0f, clampf(getParam(0), 2.0f, 16.0f)) * 0.5f;
        const float ds = (std::max)(1.0f, getParam(1));
        const float crackle = getParam(2);
        for (size_t i = 0; i < buffer.frames(); ++i) {
            counter_ += 1.0f;
            if (counter_ >= ds) {
                counter_ -= ds;
                holdL_ = std::round(buffer.left[i] * levels) / levels;
                holdR_ = std::round(buffer.right[i] * levels) / levels;
            }
            rng_ = rng_ * 1664525u + 1013904223u;
            const float n = (static_cast<float>((rng_ >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
            const float dust = (std::fabs(n) > 0.996f ? n * 0.35f : n * 0.008f) * crackle;
            buffer.left[i] = buffer.left[i] + ((holdL_ + dust) - buffer.left[i]) * mix;
            buffer.right[i] = buffer.right[i] + ((holdR_ + dust) - buffer.right[i]) * mix;
        }
    }
private:
    float holdL_ = 0.0f, holdR_ = 0.0f, counter_ = 0.0f;
    uint32_t rng_ = 0x9938172u;
};

// 20. PrGt Frequency Shifter (Ring Mod / Single-Sideband Frequency Shifter)
class PrGtFrequencyShifter final : public DspEffect {
public:
    PrGtFrequencyShifter() {
        params_ = {
            {"shift_hz", "Shift Freq", "Hz", -800.0f, 800.0f, 45.0f, 45.0f},
            {"ring",     "Ring Mod",   "%",     0.0f,   1.0f,  0.35f, 0.35f}
        };
    }
    std::string name() const override { return "PrGt Frequency Shifter"; }
    std::string category() const override { return "Spectral / Vocal"; }
    void reset() override { phase_ = 0.0; zL_ = zR_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const double hz = getParam(0);
        const float ring = getParam(1);
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float c = static_cast<float>(std::cos(phase_));
            const float s = static_cast<float>(std::sin(phase_));
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            // 1-pole quadrature Hilbert approximation
            const float qL = -0.6f * dryL + zL_; zL_ = dryL + 0.6f * qL;
            const float qR = -0.6f * dryR + zR_; zR_ = dryR + 0.6f * qR;
            const float ssbL = dryL * c - qL * s;
            const float ssbR = dryR * c - qR * s;
            const float rmL = dryL * c;
            const float rmR = dryR * c;
            const float wL = ssbL * (1.0f - ring) + rmL * ring;
            const float wR = ssbR * (1.0f - ring) + rmR * ring;
            buffer.left[i] = dryL + (wL - dryL) * mix;
            buffer.right[i] = dryR + (wR - dryR) * mix;
            phase_ += kTwoPi * hz / sampleRate_;
            if (phase_ > kTwoPi) phase_ -= kTwoPi;
            if (phase_ < -kTwoPi) phase_ += kTwoPi;
        }
    }
private:
    double phase_ = 0.0;
    float zL_ = 0.0f, zR_ = 0.0f;
};


// 21. PrGt LuxeVerb (4-Channel Hadamard FDN Studio Shimmer & Feed-Forward Reverb)
class PrGtLuxeVerb final : public DspEffect {
public:
    PrGtLuxeVerb() {
        params_ = {
            {"decay",   "Decay Time",   "%",  0.2f, 0.96f, 0.78f, 0.78f},
            {"shimmer", "Octave Shimmer","%", 0.0f, 0.80f, 0.25f, 0.25f},
            {"damp",    "Air Damping",  "%",  0.0f, 0.90f, 0.30f, 0.30f},
            {"feedfwd", "Feed-Forward", "%",  0.0f, 1.0f,  0.40f, 0.40f},
            {"wet",     "Wet Level",    "%",  0.0f, 1.0f,  0.38f, 0.38f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt LuxeVerb"; }
    std::string category() const override { return "Delay / Reverb"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        static constexpr int kLens[4] = {1493, 1907, 2347, 2909};
        const double sc = sr / 48000.0;
        for (int i = 0; i < 4; ++i) {
            lines_[i].assign(static_cast<size_t>(kLens[i] * sc), 0.0f);
            idx_[i] = 0; lp_[i] = 0.0f;
        }
        shimmerRead_ = 0.0f;
    }
    void reset() override {
        for (int i = 0; i < 4; ++i) { std::fill(lines_[i].begin(), lines_[i].end(), 0.0f); lp_[i] = 0.0f; }
    }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || lines_[0].empty()) return;
        const float fb = 0.40f + getParam(0) * 0.54f;
        const float shim = getParam(1);
        const float damp = getParam(2), dampInv = 1.0f - damp;
        const float ff = getParam(3);
        const float wet = getParam(4) * mix;

        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            float d[4];
            for (int k = 0; k < 4; ++k) {
                float y = lines_[k][idx_[k]];
                lp_[k] = y * dampInv + lp_[k] * damp;
                d[k] = lp_[k];
            }
            // Orthogonal 4x4 Hadamard feedback mixing matrix (0.5 * H4)
            const float h0 = 0.5f * (d[0] + d[1] + d[2] + d[3]);
            const float h1 = 0.5f * (d[0] - d[1] + d[2] - d[3]);
            const float h2 = 0.5f * (d[0] + d[1] - d[2] - d[3]);
            const float h3 = 0.5f * (d[0] - d[1] - d[2] + d[3]);

            // 2x octave-up shimmer tap read from line 0
            shimmerRead_ += 2.0f;
            if (shimmerRead_ >= static_cast<float>(lines_[0].size())) shimmerRead_ -= static_cast<float>(lines_[0].size());
            const float shimTap = lines_[0][static_cast<size_t>(shimmerRead_)] * shim * 0.45f;

            const float inL = dryL * 0.45f + shimTap;
            const float inR = dryR * 0.45f - shimTap;
            const float nextIn[4] = {
                clampf(inL + h0 * fb, -3.0f, 3.0f),
                clampf(inR + h1 * fb, -3.0f, 3.0f),
                clampf(inL + h2 * fb, -3.0f, 3.0f),
                clampf(inR + h3 * fb, -3.0f, 3.0f)
            };
            for (int k = 0; k < 4; ++k) {
                lines_[k][idx_[k]] = nextIn[k];
                idx_[k] = (idx_[k] + 1) % lines_[k].size();
            }

            const float outL = (d[0] + d[2]) * 0.5f + dryL * ff * 0.15f;
            const float outR = (d[1] + d[3]) * 0.5f + dryR * ff * 0.15f;
            buffer.left[i] = dryL + outL * wet;
            buffer.right[i] = dryR + outR * wet;
        }
    }
private:
    std::array<std::vector<float>, 4> lines_;
    std::array<size_t, 4> idx_{};
    std::array<float, 4> lp_{};
    float shimmerRead_ = 0.0f;
};

// 22. PrGt Pressure (5-Model Analog/Transparent Stereo Compressor: Clean/Opto/VCA/FET/Glue)
class PrGtPressure final : public DspEffect {
public:
    PrGtPressure() {
        params_ = {
            {"model",  "Circuit (0-4)", "",   0.0f,  4.0f,  2.0f,  2.0f},
            {"thresh", "Threshold",     "dB",-40.0f, 0.0f,-14.0f,-14.0f},
            {"ratio",  "Ratio",         ":1", 1.2f, 20.0f,  4.0f,  4.0f},
            {"attack", "Attack",        "ms", 0.5f, 80.0f, 10.0f, 10.0f},
            {"release","Release",       "ms",15.0f,600.0f,120.0f,120.0f},
            {"makeup", "Makeup Gain",   "dB",-6.0f, 18.0f,  2.0f,  2.0f}
        };
    }
    std::string name() const override { return "PrGt Pressure"; }
    std::string category() const override { return "Dynamics"; }
    void reset() override { env_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        const int model = (std::max)(0, (std::min)(4, static_cast<int>(std::round(getParam(0)))));
        const float thresh = getParam(1), ratio = getParam(2), makeup = dbToGain(getParam(5));
        const float atkMs = getParam(3) * (model == 3 ? 0.3f : (model == 1 ? 2.0f : 1.0f));
        const float relMs = getParam(4) * (model == 1 ? 1.8f : 1.0f);
        const float atkC = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * (atkMs * 0.001))));
        const float relC = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * (relMs * 0.001))));
        const float knee = (model == 1 || model == 4) ? 6.0f : 2.0f;
        const float sat = (model == 3) ? 1.35f : (model == 4 ? 1.15f : 1.0f);

        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            const float det = (model == 1)
                ? std::sqrt(0.5f * (dryL * dryL + dryR * dryR))
                : (std::max)(std::fabs(dryL), std::fabs(dryR));
            env_ = det + ((det > env_) ? atkC : relC) * (env_ - det);
            const float db = gainToDb(env_);
            float grDb = 0.0f;
            if (db > thresh - knee * 0.5f) {
                if (db < thresh + knee * 0.5f) {
                    const float x = db - thresh + knee * 0.5f;
                    grDb = ((1.0f / ratio) - 1.0f) * (x * x) / (2.0f * knee);
                } else {
                    grDb = ((1.0f / ratio) - 1.0f) * (db - thresh);
                }
            }
            const float g = dbToGain(grDb) * makeup;
            float wL = dryL * g, wR = dryR * g;
            if (sat > 1.01f) { wL = std::tanh(wL * sat) / std::tanh(sat); wR = std::tanh(wR * sat) / std::tanh(sat); }
            buffer.left[i] = dryL + (wL - dryL) * mix;
            buffer.right[i] = dryR + (wR - dryR) * mix;
        }
    }
private:
    float env_ = 0.0f;
};

// 23. PrGt Emphasizer (Dynamic Focus-Band Harmonic Punch Enhancer)
class PrGtEmphasizer final : public DspEffect {
public:
    PrGtEmphasizer() {
        params_ = {
            {"freq",  "Focus Freq",  "Hz", 80.0f, 10000.0f, 1800.0f, 1800.0f},
            {"q",     "Focus Width", "Q",   0.7f,     5.0f,    1.6f,    1.6f},
            {"boost", "Emphasis",    "%",   0.0f,     1.0f,    0.55f,   0.55f}
        };
    }
    std::string name() const override { return "PrGt Emphasizer"; }
    std::string category() const override { return "Filter / EQ"; }
    void reset() override { bp_.reset(); env_ = 0.0f; }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed) return;
        bp_.setBandPass(sampleRate_, getParam(0), getParam(1));
        const float boost = getParam(2) * mix;
        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            float fL = dryL, fR = dryR;
            bp_.processStereo(fL, fR);
            const float pk = (std::max)(std::fabs(fL), std::fabs(fR));
            env_ = env_ * 0.96f + pk * 0.04f;
            const float dynDrive = 1.2f + env_ * 3.0f;
            buffer.left[i] = dryL + std::tanh(fL * dynDrive) * boost;
            buffer.right[i] = dryR + std::tanh(fR * dynDrive) * boost;
        }
    }
private:
    Biquad bp_;
    float env_ = 0.0f;
};

// 24. PrGt Effector (12-Mode X/Y Performance Multi-FX Engine)
class PrGtEffector final : public DspEffect {
public:
    PrGtEffector() {
        params_ = {
            {"mode", "FX Mode (0-11)", "", 0.0f, 11.0f, 4.0f, 4.0f}, // 0=Dist,1=LoFi,2=Flang,3=Phas,4=Filt,5=Delay,6=Rev,7=Pan,8=Trans,9=Grain,10=Vox,11=Ring
            {"x",    "X Pad",          "%",0.0f,  1.0f, 0.60f, 0.60f},
            {"y",    "Y Pad",          "%",0.0f,  1.0f, 0.45f, 0.45f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt Effector"; }
    std::string category() const override { return "Multi-FX"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        bufL_.assign(static_cast<size_t>(sr * 1.5), 0.0f);
        bufR_.assign(static_cast<size_t>(sr * 1.5), 0.0f);
        wp_ = 0; ph_ = 0.0; lpL_ = lpR_ = 0.0f; holdL_ = holdR_ = 0.0f; cnt_ = 0;
    }
    void reset() override {
        std::fill(bufL_.begin(), bufL_.end(), 0.0f); std::fill(bufR_.begin(), bufR_.end(), 0.0f);
        lpL_ = lpR_ = 0.0f; ph_ = 0.0;
    }
    void process(AudioBuffer& buffer, double bpm) override {
        if (bypassed || bufL_.empty()) return;
        const int mode = (std::max)(0, (std::min)(11, static_cast<int>(std::round(getParam(0)))));
        const float x = getParam(1), y = getParam(2);
        const size_t N = bufL_.size();
        const double beatSmp = (60.0 / (std::max)(20.0, bpm)) * sampleRate_;

        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            float wL = dryL, wR = dryR;
            bufL_[wp_] = dryL; bufR_[wp_] = dryR;

            switch (mode) {
                case 0: // Distortion
                    wL = std::tanh(dryL * (1.0f + x * 14.0f));
                    wR = std::tanh(dryR * (1.0f + x * 14.0f));
                    break;
                case 1: // Lo-Fi
                    if (++cnt_ >= static_cast<int>(1.0f + x * 20.0f)) {
                        cnt_ = 0;
                        const float q = std::pow(2.0f, 3.0f + (1.0f - y) * 10.0f);
                        holdL_ = std::round(dryL * q) / q;
                        holdR_ = std::round(dryR * q) / q;
                    }
                    wL = holdL_; wR = holdR_;
                    break;
                case 2: // Flanger
                case 3: // Phaser-style comb
                {
                    ph_ += kTwoPi * (0.2 + x * 6.0) / sampleRate_;
                    if (ph_ > kTwoPi) ph_ -= kTwoPi;
                    const size_t d = static_cast<size_t>((0.001 + (0.5 + 0.5 * std::sin(ph_)) * 0.008 * y) * sampleRate_) % N;
                    wL = 0.6f * (dryL + bufL_[(wp_ + N - d) % N]);
                    wR = 0.6f * (dryR + bufR_[(wp_ + N - d) % N]);
                    break;
                }
                case 4: // Resonant LP/HP Filter
                {
                    const float f = 100.0f * std::pow(140.0f, x);
                    const float a = clampf(static_cast<float>(kTwoPi * f / sampleRate_), 0.01f, 0.95f);
                    lpL_ += a * (dryL - lpL_); lpR_ += a * (dryR - lpR_);
                    wL = (y < 0.5f) ? lpL_ : (dryL - lpL_);
                    wR = (y < 0.5f) ? lpR_ : (dryR - lpR_);
                    break;
                }
                case 5: // Tempo Delay
                case 6: // Reverb tap
                {
                    const size_t d = (std::max)(size_t(64), static_cast<size_t>(beatSmp * (0.125 + x * 0.75))) % N;
                    wL = dryL + bufL_[(wp_ + N - d) % N] * (0.3f + y * 0.55f);
                    wR = dryR + bufR_[(wp_ + N - (d * 3 / 4)) % N] * (0.3f + y * 0.55f);
                    break;
                }
                case 7: // Auto-Pan
                    ph_ += kTwoPi * (0.5 + x * 10.0) / sampleRate_;
                    if (ph_ > kTwoPi) ph_ -= kTwoPi;
                    wL = dryL * (1.0f - y * (0.5f + 0.5f * std::sin(static_cast<float>(ph_))));
                    wR = dryR * (1.0f - y * (0.5f - 0.5f * std::sin(static_cast<float>(ph_))));
                    break;
                case 8: // Trance Gate
                    ph_ += (4.0 * (1.0 + x * 3.0)) / beatSmp;
                    if (ph_ >= 1.0) ph_ -= 1.0;
                    {
                        const float g = (ph_ < (0.2 + y * 0.6)) ? 1.0f : 0.08f;
                        wL = dryL * g; wR = dryR * g;
                    }
                    break;
                case 9: // Grain Freeze
                {
                    const size_t gLen = (std::max)(size_t(256), static_cast<size_t>(sampleRate_ * (0.02 + x * 0.14))) % N;
                    const size_t r = (wp_ + N - (wp_ % gLen)) % N;
                    wL = bufL_[r]; wR = bufR_[r];
                    break;
                }
                case 10: // Vox Formant Bandpass
                    bp_.setBandPass(sampleRate_, 350.0f + x * 2400.0f, 2.0f + y * 6.0f);
                    wL = dryL; wR = dryR; bp_.processStereo(wL, wR);
                    wL *= 1.8f; wR *= 1.8f;
                    break;
                case 11: // Ring Mod
                default:
                    ph_ += kTwoPi * (30.0 + x * 1200.0) / sampleRate_;
                    if (ph_ > kTwoPi) ph_ -= kTwoPi;
                    {
                        const float m = static_cast<float>(std::sin(ph_));
                        wL = dryL * (1.0f - y + y * m);
                        wR = dryR * (1.0f - y + y * m);
                    }
                    break;
            }
            wp_ = (wp_ + 1) % N;
            buffer.left[i] = dryL + (wL - dryL) * mix;
            buffer.right[i] = dryR + (wR - dryR) * mix;
        }
    }
private:
    std::vector<float> bufL_, bufR_;
    size_t wp_ = 0; double ph_ = 0.0;
    float lpL_ = 0.0f, lpR_ = 0.0f, holdL_ = 0.0f, holdR_ = 0.0f;
    int cnt_ = 0; Biquad bp_;
};

// 25. PrGt PitchHiker (Real-Time Vocal Harmonizer + Vibrato + Pitch Shift)
class PrGtPitchHiker final : public DspEffect {
public:
    PrGtPitchHiker() {
        params_ = {
            {"semi",    "Harmony Shift", "st", -12.0f, 12.0f, 7.0f,  7.0f}, // +5th harmony default
            {"vib_hz",  "Vibrato Rate",  "Hz",   0.0f, 10.0f, 5.2f,  5.2f},
            {"vib_amt", "Vibrato Depth", "ct",   0.0f, 60.0f, 15.0f, 15.0f},
            {"harm_mix","Harmony Level", "%",    0.0f,  1.0f, 0.55f, 0.55f}
        };
        prepare(48000.0);
    }
    std::string name() const override { return "PrGt PitchHiker"; }
    std::string category() const override { return "Spectral / Vocal"; }
    void prepare(double sr) override {
        sampleRate_ = sr;
        ringL_.assign(4096, 0.0f); ringR_.assign(4096, 0.0f);
        wp_ = 0; phase_ = 0.0f; vibPh_ = 0.0;
    }
    void reset() override {
        std::fill(ringL_.begin(), ringL_.end(), 0.0f); std::fill(ringR_.begin(), ringR_.end(), 0.0f);
        phase_ = 0.0f; vibPh_ = 0.0;
    }
    void process(AudioBuffer& buffer, double) override {
        if (bypassed || ringL_.empty()) return;
        const float semi = getParam(0);
        const double vibHz = getParam(1);
        const float vibCents = getParam(2);
        const float harmMix = getParam(3) * mix;
        const size_t N = ringL_.size();
        const float grainLen = static_cast<float>(sampleRate_ * 0.036);

        auto rd = [N](const std::vector<float>& b, size_t w, float d) {
            float pos = static_cast<float>(w) - d;
            while (pos < 0.0f) pos += static_cast<float>(N);
            const size_t i0 = static_cast<size_t>(pos) % N, i1 = (i0 + 1) % N;
            const float f = pos - std::floor(pos);
            return b[i0] * (1.0f - f) + b[i1] * f;
        };

        for (size_t i = 0; i < buffer.frames(); ++i) {
            const float dryL = buffer.left[i], dryR = buffer.right[i];
            ringL_[wp_] = dryL; ringR_[wp_] = dryR;

            vibPh_ += kTwoPi * vibHz / sampleRate_;
            if (vibPh_ > kTwoPi) vibPh_ -= kTwoPi;
            const float modSemi = semi + (std::sin(static_cast<float>(vibPh_)) * vibCents) / 100.0f;
            const float ratio = std::pow(2.0f, modSemi / 12.0f);

            phase_ += (1.0f - ratio) / grainLen;
            while (phase_ >= 1.0f) phase_ -= 1.0f;
            while (phase_ < 0.0f) phase_ += 1.0f;

            const float p1 = phase_;
            const float p2 = (phase_ + 0.5f >= 1.0f) ? (phase_ - 0.5f) : (phase_ + 0.5f);
            const float w1 = 0.5f - 0.5f * std::cos(static_cast<float>(kTwoPi) * p1);
            const float w2 = 0.5f - 0.5f * std::cos(static_cast<float>(kTwoPi) * p2);

            const float hL = rd(ringL_, wp_, 4.0f + p1 * grainLen) * w1 + rd(ringL_, wp_, 4.0f + p2 * grainLen) * w2;
            const float hR = rd(ringR_, wp_, 4.0f + p1 * grainLen) * w1 + rd(ringR_, wp_, 4.0f + p2 * grainLen) * w2;

            buffer.left[i] = dryL + hL * harmMix;
            buffer.right[i] = dryR + hR * harmMix;
            wp_ = (wp_ + 1) % N;
        }
    }
private:
    std::vector<float> ringL_, ringR_;
    size_t wp_ = 0; float phase_ = 0.0f; double vibPh_ = 0.0;
};

} // namespace

std::vector<std::string> listBuiltInEffects() {
    return {
        "PrGt Parametric EQ 2",
        "PrGt Limiter",
        "PrGt Reverb 2",
        "PrGt Delay 3",
        "PrGt Soft Clipper",
        "PrGt WaveShaper",
        "PrGt Chorus",
        "PrGt Love Filter",
        "PrGt Gross Time",
        "PrGt Maximus",
        "PrGt Soundgoodizer",
        "PrGt Vocodex",
        "PrGt Pitcher",
        "PrGt Transient Processor",
        "PrGt Convolver",
        "PrGt Stereo Shaper",
        "PrGt Phaser",
        "PrGt Flanger",
        "PrGt Bitcrusher",
        "PrGt Frequency Shifter",
        "PrGt LuxeVerb",
        "PrGt Pressure",
        "PrGt Emphasizer",
        "PrGt Effector",
        "PrGt PitchHiker"
    };
}

std::unique_ptr<DspEffect> createBuiltInEffect(const std::string& effectName, double sampleRate) {
    std::unique_ptr<DspEffect> fx;
    if (effectName == "PrGt Parametric EQ 2") fx = std::make_unique<PrGtParametricEQ2>();
    else if (effectName == "PrGt Limiter") fx = std::make_unique<PrGtLimiter>();
    else if (effectName == "PrGt Reverb 2") fx = std::make_unique<PrGtReverb2>();
    else if (effectName == "PrGt Delay 3") fx = std::make_unique<PrGtDelay3>();
    else if (effectName == "PrGt Soft Clipper") fx = std::make_unique<PrGtSoftClipper>();
    else if (effectName == "PrGt WaveShaper") fx = std::make_unique<PrGtWaveShaper>();
    else if (effectName == "PrGt Chorus") fx = std::make_unique<PrGtChorus>();
    else if (effectName == "PrGt Love Filter") fx = std::make_unique<PrGtLoveFilter>();
    else if (effectName == "PrGt Gross Time") fx = std::make_unique<PrGtGrossTime>();
    else if (effectName == "PrGt Maximus") fx = std::make_unique<PrGtMaximus>();
    else if (effectName == "PrGt Soundgoodizer") fx = std::make_unique<PrGtSoundgoodizer>();
    else if (effectName == "PrGt Vocodex") fx = std::make_unique<PrGtVocodex>();
    else if (effectName == "PrGt Pitcher") fx = std::make_unique<PrGtPitcher>();
    else if (effectName == "PrGt Transient Processor") fx = std::make_unique<PrGtTransientProcessor>();
    else if (effectName == "PrGt Convolver") fx = std::make_unique<PrGtConvolver>();
    else if (effectName == "PrGt Stereo Shaper") fx = std::make_unique<PrGtStereoShaper>();
    else if (effectName == "PrGt Phaser") fx = std::make_unique<PrGtPhaser>();
    else if (effectName == "PrGt Flanger") fx = std::make_unique<PrGtFlanger>();
    else if (effectName == "PrGt Bitcrusher") fx = std::make_unique<PrGtBitcrusher>();
    else if (effectName == "PrGt Frequency Shifter") fx = std::make_unique<PrGtFrequencyShifter>();
    else if (effectName == "PrGt LuxeVerb") fx = std::make_unique<PrGtLuxeVerb>();
    else if (effectName == "PrGt Pressure") fx = std::make_unique<PrGtPressure>();
    else if (effectName == "PrGt Emphasizer") fx = std::make_unique<PrGtEmphasizer>();
    else if (effectName == "PrGt Effector") fx = std::make_unique<PrGtEffector>();
    else if (effectName == "PrGt PitchHiker") fx = std::make_unique<PrGtPitchHiker>();
    else fx = std::make_unique<PrGtParametricEQ2>();
    fx->prepare(sampleRate);
    return fx;
}

} // namespace prgt
