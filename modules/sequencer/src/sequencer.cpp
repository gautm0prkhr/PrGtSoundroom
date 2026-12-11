#include "prgt/sequencer/sequencer.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace prgt {

Sequencer::Sequencer() {
    loadDemoProject();
}

void Sequencer::clearProject() {
    pushUndoState();
    state_ = ProjectSnapshot{};
    static constexpr uint32_t kTrackColors[6] = {
        0xFFE86A42, 0xFF00D4E8, 0xFF1CC5B7, 0xFF39C682, 0xFFF5A623, 0xFFE84C3D
    };
    for (int i = 0; i < 12; ++i) {
        PlaylistTrack t;
        t.name = "Track " + std::to_string(i + 1);
        t.accentRgba = kTrackColors[i % 6];
        state_.playlistTracks.push_back(t);
    }
    addPattern("Motif 1");
}

void Sequencer::loadDemoProject() {
    state_ = ProjectSnapshot{};
    state_.projectName = "PrGt Soundroom";
    state_.bpm = 128.0;
    state_.swing = 0.0f;

    static constexpr uint32_t kTrackColors[6] = {
        0xFFE86A42, 0xFF00D4E8, 0xFF1CC5B7, 0xFF39C682, 0xFFF5A623, 0xFFE84C3D
    };
    for (int i = 0; i < 12; ++i) {
        PlaylistTrack t;
        t.name = "Track " + std::to_string(i + 1);
        t.accentRgba = kTrackColors[i % 6];
        state_.playlistTracks.push_back(t);
    }

    addChannel("Kick",          "PrGt Sampler",  "Kick 808",        1, false, 0xFFF5A623);
    addChannel("Snare",         "PrGt Sampler",  "Snare Crisp",     2, true,  0xFF00D4E8);
    addChannel("Hi-Hat",        "PrGt Sampler",  "HiHat Tight",     3, true,  0xFF00D4E8);
    addChannel("Clap",          "PrGt Sampler",  "Clap Wide",       4, false, 0xFFF5A623);
    addChannel("PrGt Bassline", "PrGt Bassline", "Acid Sub",        5, false, 0xFF1ABC9C);
    addChannel("PrGt Harmor",   "PrGt Harmor",   "Obsidian Additive", 6, true, 0xFF00D4E8);
    addChannel("PrGt SliceX",   "PrGt SliceX",   "Breakbeat Chop",  7, false, 0xFFF5A623);

    int p1 = addPattern("Motif Clip");
    auto setStep = [&](int ch, int idx, bool cyan) {
        state_.patterns[p1].steps[ch][idx].active = true;
        state_.patterns[p1].steps[ch][idx].velocity = 0.90f;
        state_.patterns[p1].steps[ch][idx].cyanAccent = cyan;
    };
    for (int s : {0, 2, 3, 6, 7, 10, 11}) setStep(0, s, false);
    setStep(1, 0, false);
    for (int s : {2, 5, 8, 10}) setStep(1, s, true);
    for (int s : {1, 5}) setStep(2, s, true);
    setStep(2, 10, false);
    for (int s : {0, 4, 8, 10, 14}) setStep(3, s, false);

    const double stepTicks = static_cast<double>(kPpq) / 4.0;
    addNote(p1, 4, 0.0 * stepTicks, 4.0 * stepTicks, 38, 0.90f, false);
    addNote(p1, 4, 4.0 * stepTicks, 4.0 * stepTicks, 41, 0.86f, true);
    addNote(p1, 4, 8.0 * stepTicks, 4.0 * stepTicks, 45, 0.88f, false);
    addNote(p1, 4, 12.0 * stepTicks, 4.0 * stepTicks, 43, 0.85f, false);

    int p2 = addPattern("MIDI Clip");
    stampChord(p2, 5, 0.0 * stepTicks, 8.0 * stepTicks, 50, {0, 3, 7, 10}, 0.72f);
    stampChord(p2, 5, 8.0 * stepTicks, 8.0 * stepTicks, 46, {0, 4, 7, 11}, 0.72f);

    int p3 = addPattern("SliceX Groove");
    for (int s = 0; s < 8; ++s) {
        addNote(p3, 6, s * 2.0 * stepTicks, 1.8 * stepTicks, 60 + (s % 6), 0.84f);
    }

    const double bar = static_cast<double>(kPpq) * 4.0;
    addPlaylistClip(ClipType::MotifClip,     0, p1, 5.0 * bar, 1.5 * bar, "Motif Clip");
    addPlaylistClip(ClipType::MotifClip,     0, p1, 8.0 * bar, 2.5 * bar, "Motif Clip");
    addPlaylistClip(ClipType::AudioWaveform, 1, p1, 1.0 * bar, 5.2 * bar, "Audio waveform");
    addPlaylistClip(ClipType::AudioWaveform, 1, p3, 7.2 * bar, 3.3 * bar, "Audio waveform");
    addPlaylistClip(ClipType::MidiClip,      2, p2, 6.0 * bar, 4.5 * bar, "MIDI Clip");
    addPlaylistClip(ClipType::MidiClip,      3, p3, 3.8 * bar, 2.2 * bar, "MIDI Clip");

    addAutomationClip(3, 6, "Cutoff", 0.0, 12.0 * bar, {
        {0.0 * bar, 0.35f, 0.15f},
        {1.6 * bar, 0.82f, 0.0f},
        {7.0 * bar, 0.80f, -0.20f},
        {8.2 * bar, 0.38f, 0.0f},
        {10.5 * bar, 0.42f, 0.25f},
        {12.0 * bar, 0.85f, 0.0f}
    });
    addAutomationClip(4, 7, "Wet Level", 0.0, 12.0 * bar, {
        {0.0 * bar, 0.15f, 0.25f},
        {2.5 * bar, 0.72f, 0.0f},
        {8.0 * bar, 0.75f, 0.0f},
        {12.0 * bar, 0.75f, 0.0f}
    });

    addPlaylistClip(ClipType::MotifClip, 5, p1, 7.6 * bar, 0.5 * bar, "A...");
}

void Sequencer::pushUndoState() {
    undoStack_.push_back(state_);
    if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

bool Sequencer::undo() {
    if (undoStack_.empty()) return false;
    redoStack_.push_back(state_);
    state_ = undoStack_.back();
    undoStack_.pop_back();
    return true;
}

bool Sequencer::redo() {
    if (redoStack_.empty()) return false;
    undoStack_.push_back(state_);
    state_ = redoStack_.back();
    redoStack_.pop_back();
    return true;
}

void Sequencer::ensurePatternChannelSync() {
    const size_t numCh = state_.channels.size();
    for (auto& pat : state_.patterns) {
        pat.steps.resize(numCh);
        pat.pianoRollNotes.resize(numCh);
        for (size_t c = 0; c < numCh; ++c) {
            pat.steps[c].resize(static_cast<size_t>(pat.stepCount));
        }
    }
}

int Sequencer::addChannel(const std::string& name,
                          const std::string& instrumentType,
                          const std::string& presetOrSample,
                          int mixerTrack,
                          bool defaultCyanPads,
                          uint32_t colorRgba) {
    ChannelRackItem ch;
    ch.name = name;
    ch.instrumentType = instrumentType;
    ch.presetOrSample = presetOrSample;
    ch.mixerTrack = (std::max)(1, (std::min)(kMaxMixerTracks - 1, mixerTrack));
    ch.defaultCyanPads = defaultCyanPads;
    ch.colorRgba = colorRgba;
    state_.channels.push_back(ch);
    ensurePatternChannelSync();
    return static_cast<int>(state_.channels.size()) - 1;
}

void Sequencer::removeChannel(int channelIndex) {
    if (channelIndex < 0 || channelIndex >= static_cast<int>(state_.channels.size())) return;
    pushUndoState();
    state_.channels.erase(state_.channels.begin() + channelIndex);
    for (auto& pat : state_.patterns) {
        if (channelIndex < static_cast<int>(pat.steps.size()))
            pat.steps.erase(pat.steps.begin() + channelIndex);
        if (channelIndex < static_cast<int>(pat.pianoRollNotes.size()))
            pat.pianoRollNotes.erase(pat.pianoRollNotes.begin() + channelIndex);
    }
}

int Sequencer::addPattern(const std::string& name) {
    Pattern p;
    p.name = name;
    p.stepCount = 16;
    state_.patterns.push_back(std::move(p));
    ensurePatternChannelSync();
    return static_cast<int>(state_.patterns.size()) - 1;
}

void Sequencer::toggleStep(int patternIndex, int channelIndex, int stepIndex) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.steps.size())) return;
    if (stepIndex < 0 || stepIndex >= static_cast<int>(pat.steps[channelIndex].size())) return;
    pushUndoState();
    auto& cell = pat.steps[channelIndex][stepIndex];
    cell.active = !cell.active;
    if (cell.active && channelIndex < static_cast<int>(state_.channels.size())) {
        cell.cyanAccent = state_.channels[channelIndex].defaultCyanPads;
    }
}

void Sequencer::setStepVelocity(int patternIndex, int channelIndex, int stepIndex, float velocity) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.steps.size())) return;
    if (stepIndex < 0 || stepIndex >= static_cast<int>(pat.steps[channelIndex].size())) return;
    pat.steps[channelIndex][stepIndex].velocity = clampf(velocity, 0.05f, 1.0f);
}

void Sequencer::setPatternStepCount(int patternIndex, int newStepCount) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    newStepCount = (std::max)(4, (std::min)(64, newStepCount));
    pushUndoState();
    auto& pat = state_.patterns[patternIndex];
    pat.stepCount = newStepCount;
    for (auto& row : pat.steps) row.resize(static_cast<size_t>(newStepCount));
}

uint64_t Sequencer::addNote(int patternIndex, int channelIndex, double startTick, double durationTicks,
                            int pitch, float velocity, bool slide) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return 0;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return 0;
    NoteEvent n;
    n.id = nextId_++;
    n.startTick = (std::max)(0.0, startTick);
    n.durationTicks = (std::max)(30.0, durationTicks);
    n.pitch = (std::max)(0, (std::min)(127, pitch));
    n.velocity = clampf(velocity, 0.01f, 1.0f);
    n.slide = slide;
    pat.pianoRollNotes[channelIndex].push_back(n);
    return n.id;
}

bool Sequencer::removeNote(int patternIndex, int channelIndex, uint64_t noteId) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return false;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return false;
    auto& notes = pat.pianoRollNotes[channelIndex];
    auto it = std::remove_if(notes.begin(), notes.end(), [noteId](const NoteEvent& n) { return n.id == noteId; });
    if (it == notes.end()) return false;
    notes.erase(it, notes.end());
    return true;
}

void Sequencer::quantizeNotes(int patternIndex, int channelIndex, double gridTicks) {
    if (gridTicks <= 0.0 || patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    pushUndoState();
    for (auto& n : pat.pianoRollNotes[channelIndex]) {
        n.startTick = std::round(n.startTick / gridTicks) * gridTicks;
        n.durationTicks = (std::max)(gridTicks, std::round(n.durationTicks / gridTicks) * gridTicks);
    }
}

void Sequencer::transposeNotes(int patternIndex, int channelIndex, int semitones) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    pushUndoState();
    for (auto& n : pat.pianoRollNotes[channelIndex]) {
        n.pitch = (std::max)(0, (std::min)(127, n.pitch + semitones));
    }
}

void Sequencer::stampChord(int patternIndex, int channelIndex, double startTick, double durationTicks,
                           int rootPitch, const std::vector<int>& intervals, float velocity) {
    for (int iv : intervals) {
        addNote(patternIndex, channelIndex, startTick, durationTicks, rootPitch + iv, velocity, false);
    }
}


bool Sequencer::isPitchInScale(int pitch, int rootKey, ScaleType scale) {
    static constexpr bool kMasks[7][12] = {
        {1,1,1,1,1,1,1,1,1,1,1,1}, // Chromatic
        {1,0,1,0,1,1,0,1,0,1,0,1}, // Major
        {1,0,1,1,0,1,0,1,1,0,1,0}, // Natural Minor
        {1,0,1,1,0,1,0,1,1,0,0,1}, // Harmonic Minor
        {1,0,1,1,0,1,0,1,0,1,1,0}, // Dorian
        {1,1,0,1,0,1,0,1,1,0,1,0}, // Phrygian
        {1,0,0,1,0,1,0,1,0,0,1,0}  // Minor Pentatonic
    };
    const int sIdx = static_cast<int>(scale);
    if (sIdx < 0 || sIdx >= 7) return true;
    const int deg = ((pitch - (rootKey % 12)) % 12 + 12) % 12;
    return kMasks[sIdx][deg];
}

void Sequencer::snapNotesToScale(int patternIndex, int channelIndex, int rootKey, ScaleType scale) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    pushUndoState();
    for (auto& n : pat.pianoRollNotes[channelIndex]) {
        if (isPitchInScale(n.pitch, rootKey, scale)) continue;
        for (int delta = 1; delta <= 6; ++delta) {
            if (n.pitch + delta <= 127 && isPitchInScale(n.pitch + delta, rootKey, scale)) {
                n.pitch += delta; break;
            }
            if (n.pitch - delta >= 0 && isPitchInScale(n.pitch - delta, rootKey, scale)) {
                n.pitch -= delta; break;
            }
        }
    }
}

void Sequencer::arpeggiateNotes(int patternIndex, int channelIndex, ArpDirection dir,
                                double stepTicks, int octaveSpan, float gate) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    auto orig = pat.pianoRollNotes[channelIndex];
    if (orig.empty()) return;

    pushUndoState();
    stepTicks = (std::max)(30.0, stepTicks);
    octaveSpan = (std::max)(1, (std::min)(3, octaveSpan));
    gate = clampf(gate, 0.2f, 1.0f);

    // Group simultaneous notes (chords starting within 30 ticks)
    std::sort(orig.begin(), orig.end(), [](const NoteEvent& a, const NoteEvent& b) {
        if (std::fabs(a.startTick - b.startTick) > 30.0) return a.startTick < b.startTick;
        return a.pitch < b.pitch;
    });

    std::vector<NoteEvent> result;
    uint32_t rng = 0x4129A31u;
    size_t i = 0;
    while (i < orig.size()) {
        double groupStart = orig[i].startTick;
        double groupDur = orig[i].durationTicks;
        std::vector<int> pitches;
        float avgVel = 0.0f;
        size_t j = i;
        while (j < orig.size() && std::fabs(orig[j].startTick - groupStart) <= 30.0) {
            pitches.push_back(orig[j].pitch);
            groupDur = (std::max)(groupDur, orig[j].durationTicks);
            avgVel += orig[j].velocity;
            ++j;
        }
        avgVel /= static_cast<float>((std::max)(size_t(1), j - i));
        i = j;

        std::vector<int> pool;
        for (int oct = 0; oct < octaveSpan; ++oct) {
            for (int p : pitches) {
                if (p + oct * 12 <= 127) pool.push_back(p + oct * 12);
            }
        }
        if (pool.empty()) continue;

        if (dir == ArpDirection::Down) {
            std::reverse(pool.begin(), pool.end());
        } else if (dir == ArpDirection::UpDown && pool.size() > 2) {
            for (int k = static_cast<int>(pool.size()) - 2; k > 0; --k) pool.push_back(pool[static_cast<size_t>(k)]);
        }

        const int totalSteps = (std::max)(1, static_cast<int>(std::floor(groupDur / stepTicks)));
        for (int s = 0; s < totalSteps; ++s) {
            size_t idx = static_cast<size_t>(s) % pool.size();
            if (dir == ArpDirection::Random) {
                rng = rng * 1664525u + 1013904223u;
                idx = (rng >> 8) % pool.size();
            }
            NoteEvent n;
            n.id = nextId_++;
            n.startTick = groupStart + static_cast<double>(s) * stepTicks;
            n.durationTicks = stepTicks * static_cast<double>(gate);
            n.pitch = pool[idx];
            n.velocity = clampf(avgVel * (s % 4 == 0 ? 1.0f : 0.86f), 0.1f, 1.0f);
            result.push_back(n);
        }
    }
    state_.patterns[patternIndex].pianoRollNotes[channelIndex] = std::move(result);
}

void Sequencer::strumNotes(int patternIndex, int channelIndex, double spreadTicks, float velSlope) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    auto& notes = pat.pianoRollNotes[channelIndex];
    if (notes.size() < 2) return;

    pushUndoState();
    auto& cur = state_.patterns[patternIndex].pianoRollNotes[channelIndex];
    std::sort(cur.begin(), cur.end(), [](const NoteEvent& a, const NoteEvent& b) {
        if (std::fabs(a.startTick - b.startTick) > 20.0) return a.startTick < b.startTick;
        return a.pitch < b.pitch;
    });

    size_t i = 0;
    while (i < cur.size()) {
        const double baseT = cur[i].startTick;
        size_t j = i;
        while (j < cur.size() && std::fabs(cur[j].startTick - baseT) <= 20.0) ++j;
        for (size_t k = i; k < j; ++k) {
            const size_t ord = k - i;
            const double offset = static_cast<double>(ord) * spreadTicks;
            cur[k].startTick += offset;
            cur[k].durationTicks = (std::max)(40.0, cur[k].durationTicks - offset * 0.5);
            cur[k].velocity = clampf(cur[k].velocity + static_cast<float>(ord) * velSlope, 0.15f, 1.0f);
        }
        i = j;
    }
}

void Sequencer::humanizeNotes(int patternIndex, int channelIndex, double timingTicks, float velJitter) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    pushUndoState();
    uint32_t rng = 0x8F712A3u + static_cast<uint32_t>(channelIndex * 31);
    auto randSigned = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float>((rng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    };
    for (auto& n : state_.patterns[patternIndex].pianoRollNotes[channelIndex]) {
        n.startTick = (std::max)(0.0, n.startTick + static_cast<double>(randSigned()) * timingTicks);
        n.velocity = clampf(n.velocity + randSigned() * velJitter, 0.12f, 1.0f);
    }
}

void Sequencer::generateRiff(int patternIndex, int channelIndex, int rootKey, ScaleType scale, uint32_t seed) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;

    pushUndoState();
    auto& notes = state_.patterns[patternIndex].pianoRollNotes[channelIndex];
    notes.clear();

    // Build scale pool between C4 (60) and C6 (84)
    std::vector<int> pool;
    for (int p = 56; p <= 80; ++p) {
        if (isPitchInScale(p, rootKey, scale)) pool.push_back(p);
    }
    if (pool.empty()) pool = {60, 62, 64, 67, 69};

    uint32_t rng = seed * 2654435761u + 0x1337u;
    auto nextU = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };

    const double stepTicks = static_cast<double>(kPpq) / 4.0;
    const int totalSteps = state_.patterns[patternIndex].stepCount;
    int deg = static_cast<int>(pool.size() / 2);
    int s = 0;
    while (s < totalSteps) {
        const int durSteps = (nextU() % 3 == 0) ? 4 : ((nextU() % 2 == 0) ? 2 : 1);
        const bool rest = (s > 0) && (nextU() % 5 == 0);
        if (!rest) {
            const int jump = static_cast<int>(nextU() % 5) - 2;
            deg = (std::max)(0, (std::min)(static_cast<int>(pool.size()) - 1, deg + jump));
            const float vel = (s % 4 == 0) ? 0.90f : (0.68f + static_cast<float>(nextU() % 20) * 0.01f);
            addNote(patternIndex, channelIndex, static_cast<double>(s) * stepTicks,
                    static_cast<double>((std::min)(durSteps, totalSteps - s)) * stepTicks * 0.92,
                    pool[static_cast<size_t>(deg)], vel, (nextU() % 8 == 0));
        }
        s += durSteps;
    }
}

void Sequencer::recordLiveNote(int patternIndex, int channelIndex, double tick, int pitch, float velocity, double quantizeGrid) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    const double patLen = (std::max)(240.0, state_.patterns[patternIndex].lengthTicks());
    double localTick = std::fmod((std::max)(0.0, tick), patLen);
    if (quantizeGrid > 0.0) {
        localTick = std::round(localTick / quantizeGrid) * quantizeGrid;
        if (localTick >= patLen) localTick = 0.0;
    }
    addNote(patternIndex, channelIndex, localTick, (std::max)(120.0, quantizeGrid), pitch, velocity, false);
}


void Sequencer::labelNote(int patternIndex, int channelIndex, uint64_t noteId, const std::string& label) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;
    for (auto& n : pat.pianoRollNotes[channelIndex]) {
        if (n.id == noteId) { n.label = label; return; }
    }
}

void Sequencer::setClipGainDb(uint64_t clipId, float gainDb) {
    if (auto* c = findClip(clipId)) {
        c->clipGainDb = clampf(gainDb, -36.0f, 12.0f);
    }
}

void Sequencer::setClipFades(uint64_t clipId, double fadeInTicks, double fadeOutTicks) {
    if (auto* c = findClip(clipId)) {
        c->fadeInTicks = (std::max)(0.0, (std::min)(c->lengthTicks * 0.5, fadeInTicks));
        c->fadeOutTicks = (std::max)(0.0, (std::min)(c->lengthTicks * 0.5, fadeOutTicks));
    }
}

void Sequencer::generateChordProgression(int patternIndex, int channelIndex, int rootKey, ScaleType scale,
                                         VoiceLeadingMode voicing, uint32_t seed) {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    auto& pat = state_.patterns[patternIndex];
    if (channelIndex < 0 || channelIndex >= static_cast<int>(pat.pianoRollNotes.size())) return;

    pushUndoState();
    auto& notes = state_.patterns[patternIndex].pianoRollNotes[channelIndex];
    notes.clear();

    // Collect scale degrees across two octaves from C3 (48)
    std::vector<int> scalePitches;
    for (int p = 48; p <= 84; ++p) {
        if (isPitchInScale(p, rootKey, scale)) scalePitches.push_back(p);
    }
    if (scalePitches.size() < 8) scalePitches = {48,50,52,53,55,57,59,60,62,64,65,67,69,71,72};

    static constexpr int kProgressions[4][4] = {
        {0, 5, 3, 4}, // i - VI - iv - v (or I - vi - IV - V)
        {0, 3, 5, 4}, // i - iv - VI - v
        {1, 4, 0, 5}, // ii - V - I - vi
        {0, 6, 5, 4}  // i - VII - VI - v (Andalusian)
    };
    const auto& prog = kProgressions[seed % 4];
    static const char* kLabels[4] = {"Bar 1", "Bar 2", "Bar 3", "Bar 4"};
    const double chordLen = (std::max)(static_cast<double>(kPpq), state_.patterns[patternIndex].lengthTicks() / 4.0);

    int prevCenter = 60;
    for (int bar = 0; bar < 4; ++bar) {
        const size_t deg = static_cast<size_t>(prog[bar]) % 7;
        std::vector<int> chord;
        for (size_t off : {size_t(0), size_t(2), size_t(4), size_t(6)}) {
            if (deg + off < scalePitches.size()) chord.push_back(scalePitches[deg + off]);
        }

        // Apply Top-Down or Bottom-Up voice-leading inversions to minimize voice movement
        if (voicing == VoiceLeadingMode::TopDown && !chord.empty()) {
            const int targetTop = prevCenter + 6;
            for (int& p : chord) {
                while (p > targetTop) p -= 12;
                while (p < targetTop - 11) p += 12;
            }
            std::sort(chord.begin(), chord.end());
            prevCenter = chord.back() - 5;
        } else if (voicing == VoiceLeadingMode::BottomUp && !chord.empty()) {
            const int targetBot = prevCenter - 5;
            for (int& p : chord) {
                while (p < targetBot) p += 12;
                while (p > targetBot + 11) p -= 12;
            }
            std::sort(chord.begin(), chord.end());
            prevCenter = chord.front() + 5;
        }

        for (size_t k = 0; k < chord.size(); ++k) {
            const uint64_t nid = addNote(patternIndex, channelIndex,
                                         static_cast<double>(bar) * chordLen,
                                         chordLen * 0.96, chord[k], 0.78f, false);
            if (k == 0) labelNote(patternIndex, channelIndex, nid, kLabels[bar]);
        }
    }
}

void Sequencer::generateGenreLoop(GenrePreset genre) {
    pushUndoState();
    if (state_.channels.size() < 7) loadDemoProject();
    if (state_.patterns.empty()) addPattern("Motif 1");

    // Clear pattern 0 steps & notes for fresh genre starter
    auto& pat = state_.patterns[0];
    pat.stepCount = 16;
    ensurePatternChannelSync();
    for (auto& row : pat.steps) {
        for (auto& cell : row) { cell.active = false; cell.velocity = 0.85f; cell.cyanAccent = false; }
    }
    for (auto& nl : pat.pianoRollNotes) nl.clear();

    auto hit = [&](int ch, int step, float vel, bool cyan) {
        if (ch < static_cast<int>(pat.steps.size()) && step < static_cast<int>(pat.steps[ch].size())) {
            pat.steps[ch][step].active = true;
            pat.steps[ch][step].velocity = vel;
            pat.steps[ch][step].cyanAccent = cyan;
        }
    };

    const double stepTicks = static_cast<double>(kPpq) / 4.0;
    int rootKey = 2; // D
    ScaleType scale = ScaleType::NaturalMinor;

    switch (genre) {
        case GenrePreset::Trap:
            state_.bpm = 140.0; state_.swing = 0.04f; pat.name = "Trap Loop Starter";
            for (int s : {0, 6, 10}) hit(0, s, 0.96f, false);
            for (int s : {8}) hit(1, s, 0.94f, true);
            for (int s = 0; s < 16; ++s) hit(2, s, (s % 2 == 0) ? 0.78f : 0.54f, true);
            hit(3, 8, 0.90f, false);
            addNote(0, 4, 0 * stepTicks, 6 * stepTicks, 38, 0.95f, false);
            addNote(0, 4, 6 * stepTicks, 4 * stepTicks, 41, 0.90f, true);
            addNote(0, 4, 10 * stepTicks, 6 * stepTicks, 36, 0.92f, false);
            rootKey = 2; scale = ScaleType::Phrygian;
            break;
        case GenrePreset::Drill:
            state_.bpm = 144.0; state_.swing = 0.02f; pat.name = "Drill Loop Starter";
            for (int s : {0, 10, 14}) hit(0, s, 0.98f, false);
            for (int s : {6, 12}) hit(1, s, 0.95f, true);
            for (int s : {0, 3, 6, 8, 11, 14}) hit(2, s, 0.80f, true);
            hit(3, 12, 0.85f, false);
            addNote(0, 4, 0 * stepTicks, 5 * stepTicks, 36, 0.96f, false);
            addNote(0, 4, 5 * stepTicks, 3 * stepTicks, 48, 0.88f, true); // iconic octave glide
            addNote(0, 4, 10 * stepTicks, 6 * stepTicks, 39, 0.94f, true);
            rootKey = 0; scale = ScaleType::HarmonicMinor;
            break;
        case GenrePreset::LoFi:
            state_.bpm = 82.0; state_.swing = 0.22f; pat.name = "Lo-Fi Chill Starter";
            for (int s : {0, 7, 10}) hit(0, s, 0.80f, false);
            for (int s : {4, 12}) hit(1, s, 0.75f, true);
            for (int s : {0, 2, 4, 6, 8, 10, 12, 14}) hit(2, s, 0.55f, true);
            addNote(0, 4, 0 * stepTicks, 8 * stepTicks, 41, 0.75f, false);
            addNote(0, 4, 8 * stepTicks, 8 * stepTicks, 38, 0.72f, false);
            rootKey = 5; scale = ScaleType::Dorian;
            break;
        case GenrePreset::House:
            state_.bpm = 124.0; state_.swing = 0.06f; pat.name = "House 4x4 Starter";
            for (int s : {0, 4, 8, 12}) hit(0, s, 0.96f, false);
            for (int s : {4, 12}) hit(3, s, 0.90f, false);
            for (int s : {2, 6, 10, 14}) hit(2, s, 0.86f, true);
            for (int s : {2, 6, 10, 14}) addNote(0, 4, s * stepTicks, 2 * stepTicks, 45, 0.88f, false);
            rootKey = 9; scale = ScaleType::NaturalMinor;
            break;
        case GenrePreset::HipHop:
            state_.bpm = 94.0; state_.swing = 0.18f; pat.name = "Boom-Bap Starter";
            for (int s : {0, 2, 8, 10}) hit(0, s, 0.94f, false);
            for (int s : {4, 12}) hit(1, s, 0.94f, true);
            for (int s = 0; s < 16; s += 2) hit(2, s, 0.72f, true);
            hit(3, 12, 0.82f, false);
            addNote(0, 4, 0 * stepTicks, 4 * stepTicks, 38, 0.88f, false);
            addNote(0, 4, 8 * stepTicks, 4 * stepTicks, 43, 0.86f, false);
            addNote(0, 4, 12 * stepTicks, 4 * stepTicks, 41, 0.86f, false);
            rootKey = 2; scale = ScaleType::MinorPentatonic;
            break;
        case GenrePreset::Synthwave:
            state_.bpm = 112.0; state_.swing = 0.0f; pat.name = "Synthwave 80s Starter";
            for (int s : {0, 8}) hit(0, s, 0.95f, false);
            for (int s : {4, 12}) hit(1, s, 0.96f, true);
            for (int s = 0; s < 16; s += 2) hit(2, s, 0.68f, true);
            for (int s = 0; s < 16; s += 2) addNote(0, 4, s * stepTicks, 1.5 * stepTicks, (s < 8) ? 45 : 41, 0.85f, false);
            rootKey = 9; scale = ScaleType::NaturalMinor;
            break;
        case GenrePreset::DrumAndBass:
            state_.bpm = 174.0; state_.swing = 0.0f; pat.name = "DnB Liquid Starter";
            for (int s : {0, 10}) hit(0, s, 0.98f, false);
            for (int s : {4, 12}) hit(1, s, 0.96f, true);
            for (int s = 0; s < 16; ++s) hit(2, s, (s % 4 == 2) ? 0.82f : 0.48f, true);
            addNote(0, 4, 0 * stepTicks, 10 * stepTicks, 41, 0.92f, false);
            addNote(0, 4, 10 * stepTicks, 6 * stepTicks, 44, 0.90f, true);
            rootKey = 5; scale = ScaleType::NaturalMinor;
            break;
    }

    generateChordProgression(0, 5, rootKey, scale, VoiceLeadingMode::TopDown, static_cast<uint32_t>(genre));
}

PlaylistClip* Sequencer::findClip(uint64_t clipId) {
    for (auto& c : state_.playlistClips) {
        if (c.id == clipId) return &c;
    }
    return nullptr;
}

uint64_t Sequencer::addPlaylistClip(ClipType type, int trackIndex, int patternIndex,
                                    double startTick, double lengthTicks, const std::string& customLabel) {
    PlaylistClip clip;
    clip.id = nextId_++;
    clip.type = type;
    clip.trackIndex = (std::max)(0, (std::min)(static_cast<int>(state_.playlistTracks.size()) - 1, trackIndex));
    clip.patternIndex = (std::max)(0, (std::min)(static_cast<int>(state_.patterns.size()) - 1, patternIndex));
    clip.startTick = (std::max)(0.0, startTick);
    clip.lengthTicks = (std::max)(static_cast<double>(kPpq) / 2.0, lengthTicks);
    if (!customLabel.empty()) clip.label = customLabel;
    else if (!state_.patterns.empty()) clip.label = state_.patterns[clip.patternIndex].name;

    if (type == ClipType::MotifClip) clip.colorRgba = 0xFFE86A42;
    else if (type == ClipType::AudioWaveform) clip.colorRgba = 0xFF00D4E8;
    else if (type == ClipType::MidiClip) clip.colorRgba = 0xFF1CC5B7;
    else clip.colorRgba = 0xFFF5A623;

    clip.waveformPreview.resize(96);
    for (size_t i = 0; i < clip.waveformPreview.size(); ++i) {
        const float x = static_cast<float>(i) / 96.0f;
        const float beatEnv = 0.25f + 0.75f * std::fabs(std::sin(x * 18.0f + static_cast<float>(clip.id)));
        const float detail = 0.55f + 0.45f * std::sin(x * 73.0f);
        clip.waveformPreview[i] = clampf(beatEnv * detail, 0.08f, 1.0f);
    }
    state_.playlistClips.push_back(std::move(clip));
    return state_.playlistClips.back().id;
}

uint64_t Sequencer::addRecordedAudioClip(int trackIndex, double startTick,
                                         const std::vector<float>& left, const std::vector<float>& right,
                                         double sampleRate, const std::string& label, int mixerTrack) {
    if (left.empty() || sampleRate <= 0.0) return 0;
    pushUndoState();
    const double seconds = static_cast<double>(left.size()) / sampleRate;
    const double ticks = seconds * (state_.bpm / 60.0) * static_cast<double>(kPpq);

    PlaylistClip clip;
    clip.id = nextId_++;
    clip.type = ClipType::AudioWaveform;
    clip.trackIndex = (std::max)(0, (std::min)(static_cast<int>(state_.playlistTracks.size()) - 1, trackIndex));
    clip.patternIndex = -1;
    clip.startTick = (std::max)(0.0, startTick);
    clip.lengthTicks = (std::max)(static_cast<double>(kPpq) / 2.0, ticks);
    clip.label = label;
    clip.colorRgba = 0xFF00D4E8;
    clip.audioL = left;
    clip.audioR = right.size() == left.size() ? right : left;
    clip.audioSampleRate = sampleRate;
    clip.audioMixerTrack = (std::max)(1, (std::min)(kMaxMixerTracks - 1, mixerTrack));

    // Real waveform peak bins for visual rendering
    constexpr size_t kBins = 96;
    clip.waveformPreview.assign(kBins, 0.05f);
    const size_t perBin = (std::max)(size_t(1), left.size() / kBins);
    for (size_t b = 0; b < kBins; ++b) {
        float pk = 0.0f;
        const size_t s0 = b * perBin;
        const size_t s1 = (std::min)(left.size(), s0 + perBin);
        for (size_t i = s0; i < s1; ++i) {
            pk = (std::max)(pk, std::fabs(left[i]));
        }
        clip.waveformPreview[b] = clampf(pk, 0.05f, 1.0f);
    }

    state_.playlistClips.push_back(std::move(clip));
    return state_.playlistClips.back().id;
}

uint64_t Sequencer::addAutomationClip(int trackIndex, int targetMixerTrack, const std::string& paramName,
                                      double startTick, double lengthTicks,
                                      const std::vector<AutomationPoint>& customPoints) {
    PlaylistClip clip;
    clip.id = nextId_++;
    clip.type = ClipType::AutomationClip;
    clip.trackIndex = (std::max)(0, (std::min)(static_cast<int>(state_.playlistTracks.size()) - 1, trackIndex));
    clip.startTick = (std::max)(0.0, startTick);
    clip.lengthTicks = (std::max)(static_cast<double>(kPpq), lengthTicks);
    clip.label = "Auto: " + paramName;
    clip.colorRgba = 0xFFF5A623;
    clip.targetMixerTrack = targetMixerTrack;
    clip.targetParam = paramName;
    if (!customPoints.empty()) {
        clip.automationPoints = customPoints;
    } else {
        clip.automationPoints = {
            {0.0, 0.25f, 0.0f},
            {clip.lengthTicks * 0.45, 0.88f, 0.0f},
            {clip.lengthTicks, 0.45f, 0.0f}
        };
    }
    state_.playlistClips.push_back(std::move(clip));
    return state_.playlistClips.back().id;
}

bool Sequencer::removePlaylistClip(uint64_t clipId) {
    auto it = std::remove_if(state_.playlistClips.begin(), state_.playlistClips.end(),
                             [clipId](const PlaylistClip& c) { return c.id == clipId; });
    if (it == state_.playlistClips.end()) return false;
    pushUndoState();
    state_.playlistClips.erase(it, state_.playlistClips.end());
    return true;
}

bool Sequencer::movePlaylistClip(uint64_t clipId, int newTrackIndex, double newStartTick) {
    auto* c = findClip(clipId);
    if (!c) return false;
    c->trackIndex = (std::max)(0, (std::min)(static_cast<int>(state_.playlistTracks.size()) - 1, newTrackIndex));
    c->startTick = (std::max)(0.0, newStartTick);
    return true;
}

bool Sequencer::resizePlaylistClip(uint64_t clipId, double newLengthTicks) {
    auto* c = findClip(clipId);
    if (!c) return false;
    c->lengthTicks = (std::max)(static_cast<double>(kPpq) * 0.25, newLengthTicks);
    if (c->type == ClipType::AutomationClip && !c->automationPoints.empty()) {
        c->automationPoints.back().tickOffset = c->lengthTicks;
    }
    return true;
}

uint64_t Sequencer::slicePlaylistClip(uint64_t clipId, double sliceTick) {
    auto* orig = findClip(clipId);
    if (!orig) return 0;
    const double minPiece = static_cast<double>(kPpq) * 0.25;
    if (sliceTick <= orig->startTick + minPiece || sliceTick >= orig->startTick + orig->lengthTicks - minPiece) {
        return 0;
    }
    pushUndoState();
    orig = findClip(clipId);
    const double leftLen = sliceTick - orig->startTick;
    const double rightLen = orig->lengthTicks - leftLen;

    PlaylistClip rightHalf = *orig;
    rightHalf.id = nextId_++;
    rightHalf.startTick = sliceTick;
    rightHalf.lengthTicks = rightLen;
    rightHalf.sourceOffsetTicks = orig->sourceOffsetTicks + leftLen;

    if (orig->type == ClipType::AutomationClip) {
        const float midVal = evaluateAutomation(*orig, leftLen);
        std::vector<AutomationPoint> leftPts, rightPts;
        for (const auto& pt : orig->automationPoints) {
            if (pt.tickOffset < leftLen) leftPts.push_back(pt);
            else rightPts.push_back({pt.tickOffset - leftLen, pt.value, pt.tension});
        }
        leftPts.push_back({leftLen, midVal, 0.0f});
        rightPts.insert(rightPts.begin(), {0.0, midVal, 0.0f});
        orig->automationPoints = std::move(leftPts);
        rightHalf.automationPoints = std::move(rightPts);
    }

    orig->lengthTicks = leftLen;
    state_.playlistClips.push_back(std::move(rightHalf));
    return state_.playlistClips.back().id;
}

int Sequencer::addAutomationPoint(uint64_t clipId, double tickOffset, float value, float tension) {
    auto* c = findClip(clipId);
    if (!c || c->type != ClipType::AutomationClip) return -1;
    pushUndoState();
    c = findClip(clipId);
    const double clampedT = (std::max)(0.0, (std::min)(c->lengthTicks, tickOffset));
    c->automationPoints.push_back({clampedT, clampf(value, 0.0f, 1.0f), clampf(tension, -1.0f, 1.0f)});
    std::sort(c->automationPoints.begin(), c->automationPoints.end(),
              [](const AutomationPoint& a, const AutomationPoint& b) { return a.tickOffset < b.tickOffset; });
    for (size_t i = 0; i < c->automationPoints.size(); ++i) {
        if (std::fabs(c->automationPoints[i].tickOffset - clampedT) < 1e-4) return static_cast<int>(i);
    }
    return static_cast<int>(c->automationPoints.size()) - 1;
}

bool Sequencer::moveAutomationPoint(uint64_t clipId, size_t pointIdx, double tickOffset, float value) {
    auto* c = findClip(clipId);
    if (!c || c->type != ClipType::AutomationClip || pointIdx >= c->automationPoints.size()) return false;
    double lo = (pointIdx > 0) ? (c->automationPoints[pointIdx - 1].tickOffset + 10.0) : 0.0;
    double hi = (pointIdx + 1 < c->automationPoints.size())
        ? (c->automationPoints[pointIdx + 1].tickOffset - 10.0) : c->lengthTicks;
    if (pointIdx == 0) lo = hi = 0.0;
    if (pointIdx + 1 == c->automationPoints.size()) lo = hi = c->lengthTicks;
    c->automationPoints[pointIdx].tickOffset = (std::max)(lo, (std::min)(hi, tickOffset));
    c->automationPoints[pointIdx].value = clampf(value, 0.0f, 1.0f);
    return true;
}

bool Sequencer::setAutomationTension(uint64_t clipId, size_t pointIdx, float tension) {
    auto* c = findClip(clipId);
    if (!c || c->type != ClipType::AutomationClip || pointIdx >= c->automationPoints.size()) return false;
    c->automationPoints[pointIdx].tension = clampf(tension, -1.0f, 1.0f);
    return true;
}

bool Sequencer::removeAutomationPoint(uint64_t clipId, size_t pointIdx) {
    auto* c = findClip(clipId);
    if (!c || c->type != ClipType::AutomationClip) return false;
    if (pointIdx == 0 || pointIdx + 1 >= c->automationPoints.size() || c->automationPoints.size() <= 2) {
        return false; // preserve start & end anchors
    }
    pushUndoState();
    c = findClip(clipId);
    c->automationPoints.erase(c->automationPoints.begin() + static_cast<std::ptrdiff_t>(pointIdx));
    return true;
}

double Sequencer::songLengthTicks() const {
    double maxEnd = static_cast<double>(kPpq) * 48.0;
    for (const auto& c : state_.playlistClips) {
        maxEnd = (std::max)(maxEnd, c.startTick + c.lengthTicks);
    }
    return maxEnd;
}

float Sequencer::evaluateAutomation(const PlaylistClip& clip, double localTick) const {
    if (clip.automationPoints.empty()) return 0.5f;
    if (localTick <= clip.automationPoints.front().tickOffset) return clip.automationPoints.front().value;
    if (localTick >= clip.automationPoints.back().tickOffset) return clip.automationPoints.back().value;
    for (size_t i = 0; i + 1 < clip.automationPoints.size(); ++i) {
        const auto& a = clip.automationPoints[i];
        const auto& b = clip.automationPoints[i + 1];
        if (localTick >= a.tickOffset && localTick <= b.tickOffset) {
            const double span = (std::max)(1e-6, b.tickOffset - a.tickOffset);
            float t = clampf(static_cast<float>((localTick - a.tickOffset) / span), 0.0f, 1.0f);
            // Smooth exponential spline tension curve
            if (std::fabs(a.tension) > 1e-4f) {
                const float expPow = std::pow(2.0f, -a.tension * 3.0f);
                t = std::pow(t, expPow);
            }
            return a.value + (b.value - a.value) * t;
        }
    }
    return clip.automationPoints.back().value;
}

void Sequencer::collectPatternEvents(int patternIndex,
                                     double windowStart,
                                     double windowEnd,
                                     double blockOriginTick,
                                     double ticksPerFrame,
                                     float swing,
                                     uint32_t blockFrames,
                                     std::vector<MidiEvent>& outMidi) const {
    if (patternIndex < 0 || patternIndex >= static_cast<int>(state_.patterns.size())) return;
    const auto& pat = state_.patterns[patternIndex];
    const double stepLen = static_cast<double>(kPpq) / 4.0;

    bool anySolo = false;
    for (const auto& ch : state_.channels) {
        if (ch.solo) { anySolo = true; break; }
    }

    for (size_t chIdx = 0; chIdx < state_.channels.size(); ++chIdx) {
        const auto& ch = state_.channels[chIdx];
        if (ch.muted || (anySolo && !ch.solo)) continue;

        if (chIdx < pat.steps.size()) {
            const auto& row = pat.steps[chIdx];
            for (int s = 0; s < static_cast<int>(row.size()); ++s) {
                if (!row[s].active) continue;
                double stepTick = static_cast<double>(s) * stepLen + row[s].shift * stepLen * 0.5;
                if (s % 2 == 1) stepTick += swing * stepLen;
                const double offTick = stepTick + stepLen * 0.85;

                if (stepTick >= windowStart && stepTick < windowEnd) {
                    MidiEvent ev;
                    ev.type = MidiType::NoteOn;
                    ev.channelIndex = static_cast<int>(chIdx);
                    ev.note = static_cast<int>(clampf(static_cast<float>(ch.baseNote + row[s].pitchOffset), 0.0f, 127.0f));
                    ev.velocity = row[s].velocity * ch.volume;
                    ev.pan = clampf(ch.pan + row[s].pan, -1.0f, 1.0f);
                    const double rel = (std::max)(0.0, (stepTick - windowStart) + blockOriginTick);
                    ev.sampleOffset = (std::min)(blockFrames > 0 ? blockFrames - 1 : 0u,
                                                 ticksPerFrame > 0.0 ? static_cast<uint32_t>(rel / ticksPerFrame) : 0u);
                    outMidi.push_back(ev);
                }
                if (offTick >= windowStart && offTick < windowEnd) {
                    MidiEvent ev;
                    ev.type = MidiType::NoteOff;
                    ev.channelIndex = static_cast<int>(chIdx);
                    ev.note = static_cast<int>(clampf(static_cast<float>(ch.baseNote + row[s].pitchOffset), 0.0f, 127.0f));
                    const double rel = (std::max)(0.0, (offTick - windowStart) + blockOriginTick);
                    ev.sampleOffset = (std::min)(blockFrames > 0 ? blockFrames - 1 : 0u,
                                                 ticksPerFrame > 0.0 ? static_cast<uint32_t>(rel / ticksPerFrame) : 0u);
                    outMidi.push_back(ev);
                }
            }
        }

        if (chIdx < pat.pianoRollNotes.size()) {
            for (const auto& n : pat.pianoRollNotes[chIdx]) {
                const double onT = n.startTick;
                const double offT = n.startTick + n.durationTicks;
                if (onT >= windowStart && onT < windowEnd) {
                    MidiEvent ev;
                    ev.type = MidiType::NoteOn;
                    ev.channelIndex = static_cast<int>(chIdx);
                    ev.note = n.pitch;
                    ev.velocity = n.velocity * ch.volume;
                    ev.pan = clampf(ch.pan + n.pan, -1.0f, 1.0f);
                    ev.finePitch = n.finePitch;
                    ev.slide = n.slide;
                    const double rel = (std::max)(0.0, (onT - windowStart) + blockOriginTick);
                    ev.sampleOffset = (std::min)(blockFrames > 0 ? blockFrames - 1 : 0u,
                                                 ticksPerFrame > 0.0 ? static_cast<uint32_t>(rel / ticksPerFrame) : 0u);
                    outMidi.push_back(ev);
                }
                if (offT >= windowStart && offT < windowEnd) {
                    MidiEvent ev;
                    ev.type = MidiType::NoteOff;
                    ev.channelIndex = static_cast<int>(chIdx);
                    ev.note = n.pitch;
                    const double rel = (std::max)(0.0, (offT - windowStart) + blockOriginTick);
                    ev.sampleOffset = (std::min)(blockFrames > 0 ? blockFrames - 1 : 0u,
                                                 ticksPerFrame > 0.0 ? static_cast<uint32_t>(rel / ticksPerFrame) : 0u);
                    outMidi.push_back(ev);
                }
            }
        }
    }
}

void Sequencer::collectEvents(const TransportState& transport,
                              double startTick,
                              double endTick,
                              uint32_t blockFrames,
                              std::vector<MidiEvent>& outMidi,
                              std::vector<AutomationUpdate>& outAutomation) const {
    if (!transport.playing || endTick <= startTick || state_.patterns.empty()) return;
    const double ticksPerFrame = (endTick - startTick) / static_cast<double>((std::max)(1u, blockFrames));

    if (transport.mode == PlaybackMode::Pattern) {
        const int patIdx = (std::max)(0, (std::min)(static_cast<int>(state_.patterns.size()) - 1,
                                                    transport.activePatternIndex));
        const double patLen = (std::max)(240.0, state_.patterns[patIdx].lengthTicks());
        const double loopStart = std::fmod(startTick, patLen);
        const double span = endTick - startTick;
        if (loopStart + span <= patLen) {
            collectPatternEvents(patIdx, loopStart, loopStart + span, 0.0, ticksPerFrame,
                                 transport.swing, blockFrames, outMidi);
        } else {
            const double firstPart = patLen - loopStart;
            collectPatternEvents(patIdx, loopStart, patLen, 0.0, ticksPerFrame,
                                 transport.swing, blockFrames, outMidi);
            collectPatternEvents(patIdx, 0.0, span - firstPart, firstPart, ticksPerFrame,
                                 transport.swing, blockFrames, outMidi);
        }
        return;
    }

    const double songLen = songLengthTicks();
    const double songStart = std::fmod(startTick, songLen);
    const double span = endTick - startTick;
    const double songEnd = songStart + span;

    bool anyTrackSolo = false;
    for (const auto& t : state_.playlistTracks) {
        if (t.solo) { anyTrackSolo = true; break; }
    }

    for (const auto& clip : state_.playlistClips) {
        if (clip.trackIndex < 0 || clip.trackIndex >= static_cast<int>(state_.playlistTracks.size())) continue;
        const auto& track = state_.playlistTracks[clip.trackIndex];
        if (track.muted || (anyTrackSolo && !track.solo)) continue;

        const double clipEnd = clip.startTick + clip.lengthTicks;
        if (songEnd <= clip.startTick || songStart >= clipEnd) continue;

        const double overlapStart = (std::max)(songStart, clip.startTick);
        const double overlapEnd = (std::min)(songEnd, clipEnd);
        const double localStart = overlapStart - clip.startTick;
        const double localEnd = overlapEnd - clip.startTick;

        if (clip.type == ClipType::AutomationClip) {
            AutomationUpdate upd;
            upd.mixerTrack = clip.targetMixerTrack;
            upd.paramName = clip.targetParam;
            upd.value = evaluateAutomation(clip, localStart);
            outAutomation.push_back(upd);
        } else if (clip.audioL.empty() &&
                   clip.patternIndex >= 0 && clip.patternIndex < static_cast<int>(state_.patterns.size())) {
            const double patLen = (std::max)(240.0, state_.patterns[clip.patternIndex].lengthTicks());
            const double patStart = std::fmod(localStart + clip.sourceOffsetTicks, patLen);
            const double patSpan = localEnd - localStart;
            const double blockOrigin = overlapStart - songStart;
            if (patStart + patSpan <= patLen) {
                collectPatternEvents(clip.patternIndex, patStart, patStart + patSpan, blockOrigin,
                                     ticksPerFrame, transport.swing, blockFrames, outMidi);
            } else {
                const double firstPart = patLen - patStart;
                collectPatternEvents(clip.patternIndex, patStart, patLen, blockOrigin,
                                     ticksPerFrame, transport.swing, blockFrames, outMidi);
                collectPatternEvents(clip.patternIndex, 0.0, patSpan - firstPart, blockOrigin + firstPart,
                                     ticksPerFrame, transport.swing, blockFrames, outMidi);
            }
        }
    }
}

void Sequencer::renderAudioClips(const TransportState& transport,
                                 double startTick,
                                 double endTick,
                                 uint32_t blockFrames,
                                 std::vector<std::pair<int, AudioBuffer>>& outTrackAudio) const {
    if (!transport.playing || transport.mode != PlaybackMode::Song || endTick <= startTick) return;
    const double songLen = songLengthTicks();
    const double songStart = std::fmod(startTick, songLen);
    const double ticksPerSec = (transport.bpm / 60.0) * static_cast<double>(kPpq);
    const double ticksPerFrame = (endTick - startTick) / static_cast<double>((std::max)(1u, blockFrames));

    bool anyTrackSolo = false;
    for (const auto& t : state_.playlistTracks) {
        if (t.solo) { anyTrackSolo = true; break; }
    }

    for (const auto& clip : state_.playlistClips) {
        if (clip.audioL.empty()) continue;
        if (clip.trackIndex < 0 || clip.trackIndex >= static_cast<int>(state_.playlistTracks.size())) continue;
        const auto& trk = state_.playlistTracks[clip.trackIndex];
        if (trk.muted || (anyTrackSolo && !trk.solo)) continue;

        const double clipEnd = clip.startTick + clip.lengthTicks;
        const double songEnd = songStart + (endTick - startTick);
        if (songEnd <= clip.startTick || songStart >= clipEnd) continue;

        AudioBuffer buf(blockFrames);
        bool wroteAny = false;
        for (uint32_t i = 0; i < blockFrames; ++i) {
            const double t = songStart + static_cast<double>(i) * ticksPerFrame;
            if (t < clip.startTick || t >= clipEnd) continue;
            const double localTicks = (t - clip.startTick) + clip.sourceOffsetTicks;
            const double sec = localTicks / ticksPerSec;
            const double srcPos = sec * clip.audioSampleRate;
            const size_t idx0 = static_cast<size_t>(srcPos);
            if (idx0 + 1 >= clip.audioL.size()) continue;
            const float frac = static_cast<float>(srcPos - static_cast<double>(idx0));
            float gain = dbToGain(clampf(clip.clipGainDb, -36.0f, 12.0f));
            const double fromStart = t - clip.startTick;
            const double toEnd = clipEnd - t;
            if (clip.fadeInTicks > 1.0 && fromStart < clip.fadeInTicks) gain *= clampf(static_cast<float>(fromStart / clip.fadeInTicks), 0.0f, 1.0f);
            if (clip.fadeOutTicks > 1.0 && toEnd < clip.fadeOutTicks) gain *= clampf(static_cast<float>(toEnd / clip.fadeOutTicks), 0.0f, 1.0f);
            buf.left[i] = (clip.audioL[idx0] * (1.0f - frac) + clip.audioL[idx0 + 1] * frac) * gain;
            buf.right[i] = (clip.audioR[idx0] * (1.0f - frac) + clip.audioR[idx0 + 1] * frac) * gain;
            wroteAny = true;
        }
        if (wroteAny) {
            outTrackAudio.emplace_back(clip.audioMixerTrack, std::move(buf));
        }
    }
}

bool Sequencer::saveProject(const std::string& filePath) const {
    std::ofstream f(filePath);
    if (!f) return false;
    f << "PRGT_SOUNDROOM_PROJECT 1.1\n";
    f << "NAME " << state_.projectName << "\n";
    f << "BPM " << state_.bpm << "\n";
    f << "SWING " << state_.swing << "\n";
    for (const auto& c : state_.channels) {
        f << "CH|" << c.name << "|" << c.instrumentType << "|" << c.presetOrSample
          << "|" << c.mixerTrack << "|" << c.volume << "|" << c.pan << "|"
          << (c.muted ? 1 : 0) << "|" << (c.defaultCyanPads ? 1 : 0) << "|" << c.colorRgba << "\n";
    }
    for (const auto& p : state_.patterns) {
        f << "PAT|" << p.name << "|" << p.stepCount << "\n";
        for (size_t ch = 0; ch < p.steps.size(); ++ch) {
            for (size_t s = 0; s < p.steps[ch].size(); ++s) {
                if (p.steps[ch][s].active) {
                    f << "STEP|" << ch << "|" << s << "|" << p.steps[ch][s].velocity
                      << "|" << p.steps[ch][s].pitchOffset << "|" << (p.steps[ch][s].cyanAccent ? 1 : 0) << "\n";
                }
            }
            for (const auto& n : p.pianoRollNotes[ch]) {
                f << "NOTE|" << ch << "|" << n.startTick << "|" << n.durationTicks
                  << "|" << n.pitch << "|" << n.velocity << "|" << (n.slide ? 1 : 0) << "\n";
            }
        }
        f << "ENDPAT\n";
    }
    for (const auto& c : state_.playlistClips) {
        f << "CLIP|" << static_cast<int>(c.type) << "|" << c.trackIndex << "|" << c.patternIndex
          << "|" << c.startTick << "|" << c.lengthTicks << "|" << c.label
          << "|" << c.targetMixerTrack << "|" << c.targetParam << "\n";
        for (const auto& pt : c.automationPoints) {
            f << "APT|" << pt.tickOffset << "|" << pt.value << "|" << pt.tension << "\n";
        }
    }
    return f.good();
}

bool Sequencer::loadProject(const std::string& filePath) {
    std::ifstream f(filePath);
    if (!f) return false;
    std::string header;
    std::getline(f, header);
    if (header.rfind("PRGT_SOUNDROOM_PROJECT", 0) != 0) return false;

    clearProject();
    state_.patterns.clear();
    int curPat = -1;
    uint64_t lastAutoClipId = 0;
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("NAME ", 0) == 0) state_.projectName = line.substr(5);
        else if (line.rfind("BPM ", 0) == 0) state_.bpm = std::stod(line.substr(4));
        else if (line.rfind("SWING ", 0) == 0) state_.swing = std::stof(line.substr(6));
        else if (line.rfind("CH|", 0) == 0) {
            std::stringstream ss(line); std::string tok; std::vector<std::string> parts;
            while (std::getline(ss, tok, '|')) parts.push_back(tok);
            if (parts.size() >= 10) {
                int idx = addChannel(parts[1], parts[2], parts[3], std::stoi(parts[4]),
                                     std::stoi(parts[8]) != 0, static_cast<uint32_t>(std::stoul(parts[9])));
                state_.channels[idx].volume = std::stof(parts[5]);
                state_.channels[idx].pan = std::stof(parts[6]);
                state_.channels[idx].muted = (std::stoi(parts[7]) != 0);
            }
        } else if (line.rfind("PAT|", 0) == 0) {
            std::stringstream ss(line); std::string tok; std::vector<std::string> parts;
            while (std::getline(ss, tok, '|')) parts.push_back(tok);
            if (parts.size() >= 3) {
                curPat = addPattern(parts[1]);
                state_.patterns[curPat].stepCount = std::stoi(parts[2]);
                ensurePatternChannelSync();
            }
        } else if (line.rfind("STEP|", 0) == 0 && curPat >= 0) {
            std::stringstream ss(line); std::string tok; std::vector<std::string> parts;
            while (std::getline(ss, tok, '|')) parts.push_back(tok);
            if (parts.size() >= 6) {
                int ch = std::stoi(parts[1]), s = std::stoi(parts[2]);
                if (ch >= 0 && ch < static_cast<int>(state_.patterns[curPat].steps.size()) &&
                    s >= 0 && s < static_cast<int>(state_.patterns[curPat].steps[ch].size())) {
                    auto& cell = state_.patterns[curPat].steps[ch][s];
                    cell.active = true;
                    cell.velocity = std::stof(parts[3]);
                    cell.pitchOffset = std::stoi(parts[4]);
                    cell.cyanAccent = (std::stoi(parts[5]) != 0);
                }
            }
        } else if (line.rfind("NOTE|", 0) == 0 && curPat >= 0) {
            std::stringstream ss(line); std::string tok; std::vector<std::string> parts;
            while (std::getline(ss, tok, '|')) parts.push_back(tok);
            if (parts.size() >= 7) {
                addNote(curPat, std::stoi(parts[1]), std::stod(parts[2]), std::stod(parts[3]),
                        std::stoi(parts[4]), std::stof(parts[5]), std::stoi(parts[6]) != 0);
            }
        } else if (line.rfind("CLIP|", 0) == 0) {
            std::stringstream ss(line); std::string tok; std::vector<std::string> parts;
            while (std::getline(ss, tok, '|')) parts.push_back(tok);
            if (parts.size() >= 7) {
                auto ct = static_cast<ClipType>(std::stoi(parts[1]));
                if (ct == ClipType::AutomationClip) {
                    int tgtTrk = parts.size() >= 9 ? std::stoi(parts[7]) : 6;
                    std::string tgtParam = parts.size() >= 9 ? parts[8] : "Cutoff";
                    lastAutoClipId = addAutomationClip(std::stoi(parts[2]), tgtTrk, tgtParam,
                                                       std::stod(parts[4]), std::stod(parts[5]));
                    if (auto* c = findClip(lastAutoClipId)) c->automationPoints.clear();
                } else {
                    lastAutoClipId = 0;
                    addPlaylistClip(ct, std::stoi(parts[2]), std::stoi(parts[3]),
                                    std::stod(parts[4]), std::stod(parts[5]), parts[6]);
                }
            }
        } else if (line.rfind("APT|", 0) == 0 && lastAutoClipId != 0) {
            std::stringstream ss(line); std::string tok; std::vector<std::string> parts;
            while (std::getline(ss, tok, '|')) parts.push_back(tok);
            if (parts.size() >= 4) {
                if (auto* c = findClip(lastAutoClipId)) {
                    c->automationPoints.push_back({std::stod(parts[1]), std::stof(parts[2]), std::stof(parts[3])});
                }
            }
        }
    }
    return true;
}

} // namespace prgt
