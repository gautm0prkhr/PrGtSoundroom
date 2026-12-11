#include "prgt/mixer/mixer.hpp"
#include <cmath>

namespace prgt {

Mixer::Mixer() {
    tracks_[0].name = "Master";
    tracks_[0].routeToMaster = false;
    tracks_[0].volume = 0.90f;

    static const char* kDefaultNames[7] = {"Kick", "Snare", "Hi-Hat", "Clap", "Bass", "Harmor", "SliceX"};
    for (int i = 1; i < kMaxMixerTracks; ++i) {
        tracks_[i].name = (i <= 7) ? kDefaultNames[i - 1] : ("Insert " + std::to_string(i));
        tracks_[i].routeToMaster = true;
    }

    setEffect(0, 0, "PrGt Parametric EQ 2");
    setEffect(0, 1, "PrGt Soft Clipper");
    setEffect(0, 2, "PrGt Limiter");
    setEffect(1, 0, "PrGt Transient Processor");
    setEffect(6, 0, "PrGt Love Filter");
    setEffect(6, 1, "PrGt Reverb 2");
    setEffect(7, 0, "PrGt Delay 3");
    setEffect(7, 1, "PrGt Chorus");

    // Subtle Kick -> Bass sidechain ducking out of the box
    setSidechain(5, 1, 0.45f);
}

void Mixer::prepare(double sampleRate, size_t maxBlockFrames) {
    sampleRate_ = sampleRate;
    signalLoom_.prepare(sampleRate, maxBlockFrames);
    analyzer_.prepare(sampleRate);
    for (auto& t : tracks_) {
        t.buffer.resize(maxBlockFrames);
        for (auto& fx : t.fxSlots) if (fx) fx->prepare(sampleRate);
    }
}

void Mixer::clearTrackBuffers(size_t frames) {
    for (auto& t : tracks_) {
        if (t.buffer.frames() != frames) t.buffer.resize(frames);
        else t.buffer.clear();
    }
}

MixerTrack& Mixer::track(int index) {
    return tracks_[(std::max)(0, (std::min)(kMaxMixerTracks - 1, index))];
}

const MixerTrack& Mixer::track(int index) const {
    return tracks_[(std::max)(0, (std::min)(kMaxMixerTracks - 1, index))];
}

void Mixer::setEffect(int trackIndex, int slotIndex, const std::string& effectName) {
    if (trackIndex < 0 || trackIndex >= kMaxMixerTracks) return;
    if (slotIndex < 0 || slotIndex >= kMaxFxSlots) return;
    tracks_[trackIndex].fxSlots[slotIndex] = createBuiltInEffect(effectName, sampleRate_);
}

void Mixer::setEffectInstance(int trackIndex, int slotIndex, std::unique_ptr<DspEffect> customFx) {
    if (trackIndex < 0 || trackIndex >= kMaxMixerTracks) return;
    if (slotIndex < 0 || slotIndex >= kMaxFxSlots) return;
    if (customFx) customFx->prepare(sampleRate_);
    tracks_[trackIndex].fxSlots[slotIndex] = std::move(customFx);
}

void Mixer::clearEffect(int trackIndex, int slotIndex) {
    if (trackIndex < 0 || trackIndex >= kMaxMixerTracks) return;
    if (slotIndex < 0 || slotIndex >= kMaxFxSlots) return;
    tracks_[trackIndex].fxSlots[slotIndex].reset();
}

void Mixer::setSend(int fromTrack, int toTrack, float amount) {
    if (fromTrack <= 0 || fromTrack >= kMaxMixerTracks) return;
    if (toTrack < 0 || toTrack >= kMaxMixerTracks || toTrack == fromTrack) return;
    auto& sends = tracks_[fromTrack].sends;
    for (auto& s : sends) {
        if (s.targetTrack == toTrack) { s.amount = clampf(amount, 0.0f, 1.0f); return; }
    }
    sends.push_back({toTrack, clampf(amount, 0.0f, 1.0f)});
}

void Mixer::setSidechain(int targetTrack, int sourceTrack, float depth) {
    if (targetTrack <= 0 || targetTrack >= kMaxMixerTracks) return;
    if (sourceTrack < 0 || sourceTrack >= kMaxMixerTracks || sourceTrack == targetTrack) sourceTrack = 0;
    tracks_[targetTrack].sidechainSourceTrack = sourceTrack;
    tracks_[targetTrack].sidechainDepth = clampf(depth, 0.0f, 0.95f);
}

void Mixer::applyAutomation(int trackIndex, const std::string& paramName, float normalizedValue) {
    if (trackIndex < 0 || trackIndex >= kMaxMixerTracks) return;
    auto& tr = tracks_[trackIndex];
    if (paramName == "Volume") { tr.volume = clampf(normalizedValue * 1.25f, 0.0f, 1.25f); return; }
    if (paramName == "Pan") { tr.pan = clampf(normalizedValue * 2.0f - 1.0f, -1.0f, 1.0f); return; }
    if (paramName == "EQ") { tr.eqTilt = clampf(normalizedValue * 2.0f - 1.0f, -1.0f, 1.0f); return; }
    for (auto& fx : tr.fxSlots) {
        if (fx && fx->setParamByName(paramName, normalizedValue)) return;
    }
}

void Mixer::processAndSumToMaster(AudioBuffer& masterOut, double bpm) {
    const size_t n = masterOut.frames();
    bool anyInsertSolo = false;
    for (int i = 1; i < kMaxMixerTracks; ++i) {
        if (tracks_[i].solo) { anyInsertSolo = true; break; }
    }

    const float tiltAlpha = clampf(static_cast<float>(kTwoPi * 900.0 / sampleRate_), 0.005f, 0.6f);
    const float scAtk = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * 0.004)));
    const float scRel = std::exp(-1.0f / static_cast<float>((std::max)(1.0, sampleRate_ * 0.140)));

    auto processStrip = [this, n, bpm, tiltAlpha, scAtk, scRel](MixerTrack& tr, int trackIdx) {
        if (signalLoom_.enabled && trackIdx == signalLoomTrack) {
            signalLoom_.process(tr.buffer, bpm);
        }
        for (auto& fx : tr.fxSlots) {
            if (fx && !fx->bypassed) fx->process(tr.buffer, bpm);
        }

        // Apply real-time sidechain ducking if linked to another track
        const bool doSidechain = (trackIdx > 0 && tr.sidechainSourceTrack > 0 &&
                                  tr.sidechainSourceTrack < kMaxMixerTracks && tr.sidechainDepth > 0.005f);
        const auto* scSrc = doSidechain ? &tracks_[tr.sidechainSourceTrack].buffer : nullptr;

        const float angle = (tr.pan + 1.0f) * 0.25f * static_cast<float>(kPi);
        const float panL = std::cos(angle) * 1.41421356f;
        const float panR = std::sin(angle) * 1.41421356f;
        const float width = 1.0f + tr.stereoSeparation;
        const float lowGain = 1.0f - tr.eqTilt * 0.45f;
        const float highGain = 1.0f + tr.eqTilt * 0.45f;

        float pkL = 0.0f, pkR = 0.0f;
        for (size_t s = 0; s < n; ++s) {
            float inL = tr.buffer.left[s], inR = tr.buffer.right[s];
            if (std::fabs(tr.eqTilt) > 0.01f) {
                tr.tiltLpL += tiltAlpha * (inL - tr.tiltLpL);
                tr.tiltLpR += tiltAlpha * (inR - tr.tiltLpR);
                inL = tr.tiltLpL * lowGain + (inL - tr.tiltLpL) * highGain;
                inR = tr.tiltLpR * lowGain + (inR - tr.tiltLpR) * highGain;
            }
            float duckGain = 1.0f;
            if (scSrc && s < scSrc->frames()) {
                const float trig = (std::max)(std::fabs(scSrc->left[s]), std::fabs(scSrc->right[s]));
                const float c = (trig > tr.sidechainEnv) ? scAtk : scRel;
                tr.sidechainEnv = trig + c * (tr.sidechainEnv - trig);
                duckGain = clampf(1.0f - tr.sidechainEnv * tr.sidechainDepth * 1.8f, 0.05f, 1.0f);
            }

            const float mid = 0.5f * (inL + inR);
            const float side = 0.5f * (inL - inR) * width;
            const float l = (mid + side) * panL * tr.volume * duckGain;
            const float r = (mid - side) * panR * tr.volume * duckGain;
            tr.buffer.left[s] = l;
            tr.buffer.right[s] = r;
            pkL = (std::max)(pkL, std::fabs(l));
            pkR = (std::max)(pkR, std::fabs(r));
        }
        tr.peakL = (std::max)(pkL, tr.peakL * 0.88f);
        tr.peakR = (std::max)(pkR, tr.peakR * 0.88f);
    };

    for (int i = 1; i < kMaxMixerTracks; ++i) {
        auto& tr = tracks_[i];
        bool active = !tr.muted && (!anyInsertSolo || tr.solo);
        if (!active) { tr.peakL *= 0.85f; tr.peakR *= 0.85f; continue; }

        bool hasSignal = false;
        for (size_t s = 0; s < n; ++s) {
            if (std::fabs(tr.buffer.left[s]) > 1e-7f || std::fabs(tr.buffer.right[s]) > 1e-7f) {
                hasSignal = true; break;
            }
        }
        bool hasTailFx = (signalLoom_.enabled && i == signalLoomTrack);
        for (const auto& fx : tr.fxSlots) { if (fx && !fx->bypassed) { hasTailFx = true; break; } }
        if (!hasSignal && !hasTailFx) { tr.peakL *= 0.85f; tr.peakR *= 0.85f; continue; }

        processStrip(tr, i);
        for (const auto& send : tr.sends) {
            if (send.amount > 1e-4f && send.targetTrack > i && send.targetTrack < kMaxMixerTracks) {
                tracks_[send.targetTrack].buffer.addFrom(tr.buffer, send.amount, send.amount);
            }
        }
        if (tr.routeToMaster) tracks_[0].buffer.addFrom(tr.buffer, 1.0f, 1.0f);
    }

    auto& master = tracks_[0];
    if (!master.muted) {
        processStrip(master, 0);
        masterOut.addFrom(master.buffer, 1.0f, 1.0f);
        analyzer_.pushBlock(masterOut);
    } else {
        master.peakL *= 0.85f;
        master.peakR *= 0.85f;
    }
}

} // namespace prgt
