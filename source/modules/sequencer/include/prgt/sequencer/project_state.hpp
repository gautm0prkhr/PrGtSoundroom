// File: modules/sequencer/include/prgt/sequencer/project_state.hpp
// Purpose: Unified DAW project model with v0.4 wait-free AudioSnapshotStore, v0.5 AudioClips,
//          Signal Loom starter FX, Undo/Redo, and zero-drop real-time rendering
#pragma once

#include "prgt/engine/audio_buffer.hpp"
#include "prgt/engine/midi_types.hpp"
#include "prgt/engine/transport.hpp"
#include "prgt/engine/winmm_midi_input.hpp"
#include "prgt/host/builtin_synths.hpp"
#include "prgt/host/native_plugin.hpp"
#include "prgt/host/sampler_plugin.hpp"
#include "prgt/mixer/console_deck.hpp"
#include "prgt/mixer/signal_loom.hpp"
#include "prgt/sequencer/audio_clip.hpp"
#include "prgt/sequencer/audio_snapshot.hpp"
#include "prgt/sequencer/automation.hpp"
#include "prgt/sequencer/command_history.hpp"
#include "prgt/sequencer/motif.hpp"
#include "prgt/sequencer/stage_timeline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace prgt::sequencer {

struct InstrumentSlot {
    uint32_t    id           = 0;
    std::string name         = "Instrument";
    std::string sourcePath;  // Optional .wav or .vst3 path for .prgt persistence
    uint32_t    stripIndex   = 1;
    float       gain         = 0.85f;
    float       pan          = 0.0f;
    bool        muted        = false;
    bool        solo         = false;
    uint8_t     defaultPitch = 60;
    std::shared_ptr<host::INativePlugin> plugin;
};

class ProjectState {
public:
    ProjectState() {
        initializeDefaultTemplate();
    }

    void prepareAudio(double sampleRate) {
        std::lock_guard<std::mutex> lock(uiMutex_);
        sampleRate_ = std::max(8000.0, sampleRate);
        transport_.setSampleRate(sampleRate_);
        console_.prepare(sampleRate_);
        for (auto& inst : instruments_) {
            if (inst.plugin) {
                inst.plugin->prepare(sampleRate_, engine::kMaxBlockSize);
            }
        }
        publishAudioSnapshotLocked();
    }

    void initializeDefaultTemplate() {
        std::lock_guard<std::mutex> lock(uiMutex_);
        instruments_.clear();
        motifs_.clear();
        curves_.clear();
        audioClips_.clear();
        timeline_.clear();
        history_.clear();

        auto addInst = [&](const std::string& name, uint32_t stripIdx, uint8_t pitch,
                           std::shared_ptr<host::INativePlugin> plugin) {
            InstrumentSlot slot{};
            slot.id           = static_cast<uint32_t>(instruments_.size());
            slot.name         = name;
            slot.stripIndex   = stripIdx;
            slot.defaultPitch = pitch;
            slot.plugin       = std::move(plugin);
            if (slot.plugin) slot.plugin->prepare(sampleRate_, engine::kMaxBlockSize);
            instruments_.push_back(std::move(slot));
        };

        addInst("Kick",     1, 36, std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Kick));
        addInst("Clap",     2, 39, std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Clap));
        addInst("HiHat",    3, 42, std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::ClosedHat));
        addInst("Snare",    4, 38, std::make_shared<host::PulseDrumPlugin>(host::PulseDrumPlugin::DrumVoiceType::Snare));
        addInst("SubSynth", 5, 60, std::make_shared<host::SubSynthPlugin>());

        console_.strip(1).name = "Kick";
        console_.strip(2).name = "Clap";
        console_.strip(3).name = "HiHat";
        console_.strip(4).name = "Snare";
        console_.strip(5).name = "SubSynth";
        console_.strip(6).name = "Audio Rec";

        // Default Signal Loom parallel FX rack on Strip 5 (SubSynth)
        auto loom = std::make_shared<mixer::SignalLoomEffect>();
        loom->prepare(sampleRate_);
        console_.strip(5).inserts[0] = loom;

        // Default sidechain Key Feed from Kick (Strip 1) -> SubSynth (Strip 5)
        console_.addRoute(mixer::RouteEdge{ 1, 5, 1.0f, false, true });
        mixer::SidechainCompParams sc{};
        sc.enabled        = true;
        sc.useExternalKey = true;
        sc.thresholdDb    = -22.0f;
        sc.ratio          = 5.0f;
        sc.attackMs       = 3.0f;
        sc.releaseMs      = 130.0f;
        console_.strip(5).comp.setParams(sc);

        Motif m1{};
        m1.id   = 1;
        m1.name = "Motif 1 - Groove";
        m1.lengthTicks = engine::Transport::kPpq * 4.0;
        for (uint32_t i = 0; i < instruments_.size(); ++i) {
            m1.ensurePulseRow(i, instruments_[i].defaultPitch);
        }
        for (uint32_t s : {0u, 4u, 8u, 12u}) m1.pulseRows[0].stepVelocities[s] = 120;
        for (uint32_t s : {4u, 12u}) m1.pulseRows[1].stepVelocities[s] = 105;
        for (uint32_t s : {2u, 6u, 10u, 14u}) m1.pulseRows[2].stepVelocities[s] = 92;
        m1.addNote(4, 48, 0.0,    720.0, 100);
        m1.addNote(4, 55, 960.0,  720.0, 96);
        m1.addNote(4, 58, 1920.0, 720.0, 102);
        m1.addNote(4, 55, 2880.0, 720.0, 94);
        motifs_.push_back(std::move(m1));

        ModulationCurve c1{};
        c1.id          = 1;
        c1.name        = "SubSynth Cutoff Sweep";
        c1.targetType  = ModulationTargetType::InstrumentParam;
        c1.targetIndex = 4;
        c1.paramIndex  = host::SubSynthPlugin::kCutoff;
        c1.lengthTicks = engine::Transport::kPpq * 8.0;
        c1.points      = { {0.0, 0.25f, 0.25f}, {3840.0, 0.85f, -0.25f}, {7680.0, 0.35f, 0.0f} };
        curves_.push_back(std::move(c1));

        timeline_.addClip(0, ClipType::MotifClip, 1, 0.0,    3840.0);
        timeline_.addClip(0, ClipType::MotifClip, 1, 3840.0, 3840.0);
        timeline_.addClip(1, ClipType::CurveClip, 1, 0.0,    7680.0);

        transport_.setBpm(126.0);
        transport_.setLoopTicks(0.0, 3840.0);
        selectedInstrumentIndex_ = 4;
        publishAudioSnapshotLocked();
    }

    // Publishes an immutable scene snapshot to the 4-slot wait-free AudioSnapshotStore
    void publishAudioSnapshot() {
        std::lock_guard<std::mutex> lock(uiMutex_);
        publishAudioSnapshotLocked();
    }

    // v0.4: 100% LOCK-FREE real-time audio rendering (zero mutexes, zero try_to_lock, zero dropped blocks!)
    void renderAudioBlock(engine::StereoBuffer& outBuffer, uint32_t numFrames, double sampleRate) noexcept {
        const auto guard = snapshotStore_.acquireForAudio();
        const AudioSceneSnapshot& snap = guard.get();

        if (std::fabs(sampleRate - transport_.sampleRate()) > 1.0) {
            transport_.setSampleRate(sampleRate);
        }

        if (snap.playbackMode == PlaybackMode::Motif && snap.activeMotifIndex < snap.motifs.size()) {
            transport_.setLoopTicks(0.0, snap.motifs[snap.activeMotifIndex].lengthTicks);
        } else {
            transport_.setLoopTicks(0.0, snap.timelineTotalLengthTicks);
        }

        engine::Transport::BlockSlice slices[2]{};
        const uint32_t sliceCount = transport_.advanceBlock(numFrames, slices);
        const double spt = transport_.samplesPerTick();

        engine::MidiBlock liveMidi{};
        midiInput_.drainToBlock(liveMidi);

        if (snap.playbackMode == PlaybackMode::Stage && sliceCount > 0) {
            applyStageAutomation(snap, slices[0].startTick);
        }

        console_.beginBlock(numFrames);

        bool anySolo = false;
        for (const auto& inst : snap.instruments) {
            if (inst.solo) { anySolo = true; break; }
        }

        for (uint32_t i = 0; i < snap.instruments.size(); ++i) {
            const auto& inst = snap.instruments[i];
            if (!inst.plugin) continue;

            engine::MidiBlock instMidi{};
            if (i == snap.selectedInstrumentIndex) {
                for (uint32_t m = 0; m < liveMidi.count; ++m) {
                    instMidi.push(liveMidi.events[m]);
                }
            }

            for (uint32_t sIdx = 0; sIdx < sliceCount; ++sIdx) {
                const auto& sl = slices[sIdx];
                if (snap.playbackMode == PlaybackMode::Motif) {
                    if (snap.activeMotifIndex < snap.motifs.size()) {
                        snap.motifs[snap.activeMotifIndex].collectMidiForInstrument(
                            i, sl.startTick, sl.endTick, spt, sl.bufferOffset, sl.numFrames, instMidi);
                    }
                } else {
                    collectStageMidiForInstrument(snap, i, sl, spt, instMidi);
                }
            }

            if (instMidi.count > 1) {
                std::sort(instMidi.events.begin(), instMidi.events.begin() + instMidi.count,
                          [](const engine::MidiEvent& a, const engine::MidiEvent& b) {
                              return a.sampleOffset < b.sampleOffset;
                          });
            }

            audioWorkBuf_.clear(numFrames);
            inst.plugin->process(audioWorkBuf_, instMidi, numFrames);

            const bool audible = !inst.muted && (!anySolo || inst.solo);
            if (audible) {
                constexpr float kHalfPi = 1.5707963267948966f;
                const float angle = (std::clamp(inst.pan, -1.0f, 1.0f) + 1.0f) * 0.5f * kHalfPi;
                audioWorkBuf_.applyGain(numFrames, std::cos(angle) * inst.gain, std::sin(angle) * inst.gain);
                console_.feedStrip(inst.stripIndex, audioWorkBuf_, numFrames);
            }
        }

        // v0.5: Render Stage Timeline AudioClips (recorded takes or imported WAVs)
        if (snap.playbackMode == PlaybackMode::Stage && sliceCount > 0 && !snap.audioClips.empty()) {
            renderStageAudioClips(snap, slices, sliceCount, spt, sampleRate);
        }

        console_.processGraph(outBuffer, numFrames);
    }

    // Adds an AudioClipAsset (from WAV import or live WASAPI recording) and optionally places it on the Stage Timeline
    uint32_t addAudioClipAsset(const std::string& name,
                               const std::string& sourcePath,
                               std::shared_ptr<const engine::WavAudioData> data,
                               bool placeOnTimeline = true,
                               uint32_t laneIndex = 2,
                               double startTick = 0.0) {
        std::lock_guard<std::mutex> lock(uiMutex_);
        AudioClipAsset asset{};
        asset.id         = static_cast<uint32_t>(audioClips_.size()) + 1;
        asset.name       = name;
        asset.sourcePath = sourcePath;
        asset.stripIndex = 6;
        asset.audio      = std::move(data);
        const uint32_t newId = asset.id;

        if (placeOnTimeline && asset.audio && !asset.audio->empty()) {
            const double durSec = static_cast<double>(asset.audio->frameCount()) / std::max(8000.0, asset.audio->sampleRate);
            const double durTicks = std::max(240.0, durSec * (transport_.bpm() / 60.0) * engine::Transport::kPpq);
            timeline_.addClip(laneIndex, ClipType::AudioClip, newId, startTick, durTicks);
        }

        audioClips_.push_back(std::move(asset));
        publishAudioSnapshotLocked();
        return newId;
    }

    // --- Undoable Editing Operations (auto-publishing wait-free audio snapshots) ---

    void togglePulseStepUndoable(uint32_t motifIdx, uint32_t instIdx, uint32_t stepIdx, uint8_t onVelocity = 110) {
        class ToggleStepCmd final : public ICommand {
        public:
            ToggleStepCmd(ProjectState& proj, uint32_t m, uint32_t inst, uint32_t step, uint8_t newVel)
                : proj_(proj), m_(m), inst_(inst), step_(step), newVel_(newVel) {}

            void execute() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (m_ >= proj_.motifs_.size()) return;
                auto& row = proj_.motifs_[m_].ensurePulseRow(inst_);
                if (step_ >= row.stepVelocities.size()) return;
                oldVel_ = row.stepVelocities[step_];
                row.stepVelocities[step_] = (oldVel_ == 0) ? newVel_ : 0;
                proj_.publishAudioSnapshotLocked();
            }
            void undo() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (m_ >= proj_.motifs_.size()) return;
                auto& row = proj_.motifs_[m_].ensurePulseRow(inst_);
                if (step_ < row.stepVelocities.size()) {
                    row.stepVelocities[step_] = oldVel_;
                    proj_.publishAudioSnapshotLocked();
                }
            }
            [[nodiscard]] std::string description() const override { return "Toggle Pulse Step"; }
        private:
            ProjectState& proj_;
            uint32_t m_, inst_, step_;
            uint8_t newVel_, oldVel_ = 0;
        };
        history_.executeAndPush(std::make_unique<ToggleStepCmd>(*this, motifIdx, instIdx, stepIdx, onVelocity));
    }

    void addNoteUndoable(uint32_t motifIdx, uint32_t instIdx, uint8_t pitch,
                         double startTick, double durationTicks, uint8_t velocity = 100) {
        class AddNoteCmd final : public ICommand {
        public:
            AddNoteCmd(ProjectState& proj, uint32_t m, uint32_t inst, uint8_t p, double st, double dur, uint8_t vel)
                : proj_(proj), m_(m), inst_(inst), pitch_(p), vel_(vel), start_(st), dur_(dur) {}

            void execute() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (m_ < proj_.motifs_.size()) {
                    createdId_ = proj_.motifs_[m_].addNote(inst_, pitch_, start_, dur_, vel_);
                    proj_.publishAudioSnapshotLocked();
                }
            }
            void undo() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (m_ < proj_.motifs_.size() && createdId_ != 0) {
                    proj_.motifs_[m_].removeNote(createdId_);
                    proj_.publishAudioSnapshotLocked();
                }
            }
            [[nodiscard]] std::string description() const override { return "Add Note"; }
        private:
            ProjectState& proj_;
            uint32_t m_, inst_;
            uint8_t pitch_, vel_;
            double start_, dur_;
            uint64_t createdId_ = 0;
        };
        history_.executeAndPush(std::make_unique<AddNoteCmd>(*this, motifIdx, instIdx, pitch, startTick, durationTicks, velocity));
    }

    void removeNoteUndoable(uint32_t motifIdx, uint64_t noteId) {
        class RemoveNoteCmd final : public ICommand {
        public:
            RemoveNoteCmd(ProjectState& proj, uint32_t m, uint64_t id)
                : proj_(proj), m_(m), noteId_(id) {}

            void execute() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (m_ >= proj_.motifs_.size()) return;
                for (const auto& n : proj_.motifs_[m_].notes) {
                    if (n.id == noteId_) {
                        saved_ = n;
                        hasSaved_ = true;
                        break;
                    }
                }
                if (hasSaved_) {
                    proj_.motifs_[m_].removeNote(noteId_);
                    proj_.publishAudioSnapshotLocked();
                }
            }
            void undo() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (m_ < proj_.motifs_.size() && hasSaved_) {
                    proj_.motifs_[m_].notes.push_back(saved_);
                    proj_.publishAudioSnapshotLocked();
                }
            }
            [[nodiscard]] std::string description() const override { return "Delete Note"; }
        private:
            ProjectState& proj_;
            uint32_t m_;
            uint64_t noteId_;
            NoteEvent saved_{};
            bool hasSaved_ = false;
        };
        history_.executeAndPush(std::make_unique<RemoveNoteCmd>(*this, motifIdx, noteId));
    }

    void addStageClipUndoable(uint32_t lane, ClipType type, uint32_t resourceId, double startTick, double lengthTicks) {
        class AddClipCmd final : public ICommand {
        public:
            AddClipCmd(ProjectState& proj, uint32_t lane, ClipType type, uint32_t resId, double st, double len)
                : proj_(proj), lane_(lane), resId_(resId), type_(type), start_(st), len_(len) {}

            void execute() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                createdId_ = proj_.timeline_.addClip(lane_, type_, resId_, start_, len_);
                proj_.publishAudioSnapshotLocked();
            }
            void undo() override {
                std::lock_guard<std::mutex> lock(proj_.uiMutex_);
                if (createdId_ != 0) {
                    proj_.timeline_.removeClip(createdId_);
                    proj_.publishAudioSnapshotLocked();
                }
            }
            [[nodiscard]] std::string description() const override { return "Place Stage Clip"; }
        private:
            ProjectState& proj_;
            uint32_t lane_, resId_;
            ClipType type_;
            double start_, len_;
            uint64_t createdId_ = 0;
        };
        history_.executeAndPush(std::make_unique<AddClipCmd>(*this, lane, type, resourceId, startTick, lengthTicks));
    }

    // Accessors
    std::mutex& mutex() noexcept { return uiMutex_; }
    engine::Transport& transport() noexcept { return transport_; }
    engine::WinMmMidiInput& midiInput() noexcept { return midiInput_; }
    mixer::ConsoleDeck& console() noexcept { return console_; }
    StageTimeline& timeline() noexcept { return timeline_; }
    CommandHistory& history() noexcept { return history_; }
    AudioSnapshotStore& snapshotStore() noexcept { return snapshotStore_; }

    std::vector<InstrumentSlot>& instruments() noexcept { return instruments_; }
    std::vector<Motif>& motifs() noexcept { return motifs_; }
    std::vector<ModulationCurve>& curves() noexcept { return curves_; }
    std::vector<AudioClipAsset>& audioClips() noexcept { return audioClips_; }

    void setPlaybackMode(PlaybackMode mode) {
        std::lock_guard<std::mutex> lock(uiMutex_);
        playbackMode_ = mode;
        publishAudioSnapshotLocked();
    }
    [[nodiscard]] PlaybackMode playbackMode() const noexcept { return playbackMode_; }

    void setActiveMotifIndex(uint32_t idx) {
        std::lock_guard<std::mutex> lock(uiMutex_);
        activeMotifIndex_ = idx;
        publishAudioSnapshotLocked();
    }
    [[nodiscard]] uint32_t activeMotifIndex() const noexcept { return activeMotifIndex_; }

    void setSelectedInstrumentIndex(uint32_t idx) {
        std::lock_guard<std::mutex> lock(uiMutex_);
        selectedInstrumentIndex_ = idx;
        publishAudioSnapshotLocked();
    }
    [[nodiscard]] uint32_t selectedInstrumentIndex() const noexcept { return selectedInstrumentIndex_; }

private:
    void publishAudioSnapshotLocked() {
        AudioSceneSnapshot snap{};
        snap.playbackMode             = playbackMode_;
        snap.activeMotifIndex         = activeMotifIndex_;
        snap.selectedInstrumentIndex  = selectedInstrumentIndex_;
        snap.timelineTotalLengthTicks = timeline_.totalLengthTicks();
        snap.motifs                   = motifs_;
        snap.curves                   = curves_;
        snap.stageClips               = timeline_.clips();
        snap.audioClips               = audioClips_;

        snap.instruments.reserve(instruments_.size());
        for (const auto& inst : instruments_) {
            InstrumentSnapshot is{};
            is.id         = inst.id;
            is.stripIndex = inst.stripIndex;
            is.gain       = inst.gain;
            is.pan        = inst.pan;
            is.muted      = inst.muted;
            is.solo       = inst.solo;
            is.plugin     = inst.plugin;
            snap.instruments.push_back(std::move(is));
        }

        snapshotStore_.publish(std::move(snap));
    }

    static const Motif* findMotif(const AudioSceneSnapshot& snap, uint32_t id) noexcept {
        for (const auto& m : snap.motifs) {
            if (m.id == id) return &m;
        }
        return nullptr;
    }

    static const ModulationCurve* findCurve(const AudioSceneSnapshot& snap, uint32_t id) noexcept {
        for (const auto& c : snap.curves) {
            if (c.id == id) return &c;
        }
        return nullptr;
    }

    static const AudioClipAsset* findAudioClip(const AudioSceneSnapshot& snap, uint32_t id) noexcept {
        for (const auto& a : snap.audioClips) {
            if (a.id == id) return &a;
        }
        return nullptr;
    }

    static void collectStageMidiForInstrument(const AudioSceneSnapshot& snap,
                                              uint32_t instIdx,
                                              const engine::Transport::BlockSlice& sl,
                                              double spt,
                                              engine::MidiBlock& outMidi) noexcept {
        for (const auto& clip : snap.stageClips) {
            if (clip.type != ClipType::MotifClip) continue;
            const double clipEnd      = clip.startTick + clip.lengthTicks;
            const double overlapStart = std::max(sl.startTick, clip.startTick);
            const double overlapEnd   = std::min(sl.endTick, clipEnd);
            if (overlapEnd <= overlapStart) continue;

            const Motif* motif = findMotif(snap, clip.resourceId);
            if (!motif || motif->lengthTicks <= 0.0) continue;

            const double localStart = (overlapStart - clip.startTick) + clip.trimOffsetTicks;
            const double localEnd   = (overlapEnd - clip.startTick) + clip.trimOffsetTicks;
            const uint32_t subOffset = sl.bufferOffset +
                static_cast<uint32_t>(std::max(0LL, std::llround((overlapStart - sl.startTick) * spt)));

            motif->collectMidiForInstrument(instIdx, localStart, localEnd, spt, subOffset, sl.numFrames, outMidi);
        }
    }

    void renderStageAudioClips(const AudioSceneSnapshot& snap,
                               const engine::Transport::BlockSlice slices[2],
                               uint32_t sliceCount,
                               double spt,
                               double hostSampleRate) noexcept {
        for (const auto& clip : snap.stageClips) {
            if (clip.type != ClipType::AudioClip) continue;
            const AudioClipAsset* asset = findAudioClip(snap, clip.resourceId);
            if (!asset || !asset->audio || asset->audio->empty()) continue;

            const auto& wav = *asset->audio;
            const double srRatio = wav.sampleRate / std::max(8000.0, hostSampleRate);
            const std::size_t wavFrames = wav.frameCount();

            bool wroteAny = false;
            uint32_t totalBlockFrames = 0;
            for (uint32_t s = 0; s < sliceCount; ++s) {
                totalBlockFrames = std::max(totalBlockFrames, slices[s].bufferOffset + slices[s].numFrames);
            }
            audioClipBuf_.clear(totalBlockFrames);

            for (uint32_t s = 0; s < sliceCount; ++s) {
                const auto& sl = slices[s];
                const double clipEnd      = clip.startTick + clip.lengthTicks;
                const double overlapStart = std::max(sl.startTick, clip.startTick);
                const double overlapEnd   = std::min(sl.endTick, clipEnd);
                if (overlapEnd <= overlapStart) continue;

                const uint32_t startOut = sl.bufferOffset +
                    static_cast<uint32_t>(std::max(0LL, std::llround((overlapStart - sl.startTick) * spt)));
                const uint32_t endOut = std::min(totalBlockFrames, sl.bufferOffset + sl.numFrames);
                const double startLocalSample = ((overlapStart - clip.startTick) + clip.trimOffsetTicks) * spt * srRatio;

                for (uint32_t i = startOut; i < endOut; ++i) {
                    const double srcPos = startLocalSample + static_cast<double>(i - startOut) * srRatio;
                    if (srcPos < 0.0 || srcPos >= static_cast<double>(wavFrames - 1)) continue;
                    const std::size_t idx0 = static_cast<std::size_t>(srcPos);
                    const float frac = static_cast<float>(srcPos - static_cast<double>(idx0));
                    audioClipBuf_.left[i]  += (wav.left[idx0]  + (wav.left[idx0 + 1]  - wav.left[idx0])  * frac) * asset->gain;
                    audioClipBuf_.right[i] += (wav.right[idx0] + (wav.right[idx0 + 1] - wav.right[idx0]) * frac) * asset->gain;
                    wroteAny = true;
                }
            }

            if (wroteAny) {
                console_.feedStrip(asset->stripIndex, audioClipBuf_, totalBlockFrames);
            }
        }
    }

    void applyStageAutomation(const AudioSceneSnapshot& snap, double songTick) noexcept {
        for (const auto& clip : snap.stageClips) {
            if (clip.type != ClipType::CurveClip) continue;
            if (songTick < clip.startTick || songTick > (clip.startTick + clip.lengthTicks)) continue;

            const ModulationCurve* curve = findCurve(snap, clip.resourceId);
            if (!curve) continue;

            const double localTick = (songTick - clip.startTick) + clip.trimOffsetTicks;
            const float normVal = curve->evaluate(localTick);

            switch (curve->targetType) {
                case ModulationTargetType::StripGain:
                    console_.strip(curve->targetIndex).gain = normVal * 1.25f;
                    break;
                case ModulationTargetType::StripPan:
                    console_.strip(curve->targetIndex).pan = normVal * 2.0f - 1.0f;
                    break;
                case ModulationTargetType::StripEqLowGain: {
                    auto p = console_.strip(curve->targetIndex).eq.params();
                    p.lowGainDb = (normVal - 0.5f) * 24.0f;
                    console_.strip(curve->targetIndex).eq.setParams(p);
                    break;
                }
                case ModulationTargetType::StripEqMidGain: {
                    auto p = console_.strip(curve->targetIndex).eq.params();
                    p.midGainDb = (normVal - 0.5f) * 24.0f;
                    console_.strip(curve->targetIndex).eq.setParams(p);
                    break;
                }
                case ModulationTargetType::StripEqHighGain: {
                    auto p = console_.strip(curve->targetIndex).eq.params();
                    p.highGainDb = (normVal - 0.5f) * 24.0f;
                    console_.strip(curve->targetIndex).eq.setParams(p);
                    break;
                }
                case ModulationTargetType::InstrumentParam:
                    if (curve->targetIndex < snap.instruments.size() && snap.instruments[curve->targetIndex].plugin) {
                        snap.instruments[curve->targetIndex].plugin->setParameter(curve->paramIndex, normVal);
                    }
                    break;
            }
        }
    }

    std::mutex uiMutex_;
    double sampleRate_ = 48000.0;
    engine::Transport transport_{};
    engine::WinMmMidiInput midiInput_{};
    mixer::ConsoleDeck console_{};
    StageTimeline timeline_{};
    CommandHistory history_{};
    AudioSnapshotStore snapshotStore_{};

    // Audio-thread-exclusive pre-allocated scratch buffers
    engine::StereoBuffer audioWorkBuf_{};
    engine::StereoBuffer audioClipBuf_{};

    std::vector<InstrumentSlot>  instruments_;
    std::vector<Motif>           motifs_;
    std::vector<ModulationCurve> curves_;
    std::vector<AudioClipAsset>  audioClips_;

    PlaybackMode playbackMode_ = PlaybackMode::Motif;
    uint32_t activeMotifIndex_ = 0;
    uint32_t selectedInstrumentIndex_ = 4;
};

} // namespace prgt::sequencer
