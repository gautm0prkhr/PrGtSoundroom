// File: modules/sequencer/include/prgt/sequencer/motif.hpp
// Purpose: Motif container uniting Pulse Grid (step sequencer) and Note Canvas (piano roll) events
#pragma once

#include "prgt/engine/midi_types.hpp"
#include "prgt/engine/transport.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace prgt::sequencer {

struct NoteEvent {
    uint64_t id              = 0;
    uint32_t instrumentIndex = 0;
    uint8_t  pitch           = 60;
    uint8_t  velocity        = 100;
    double   startTick       = 0.0;
    double   durationTicks   = 240.0;
};

struct PulseRow {
    uint32_t instrumentIndex = 0;
    uint8_t  defaultPitch    = 60;
    uint32_t stepCount       = 16;
    double   stepTicks       = engine::Transport::kPpq / 4.0;
    float    swing           = 0.0f;
    std::vector<uint8_t> stepVelocities = std::vector<uint8_t>(16, 0);

    void resizeSteps(uint32_t newCount) {
        stepCount = std::clamp(newCount, 4u, 64u);
        stepVelocities.resize(stepCount, 0);
    }

    [[nodiscard]] double stepStartTick(uint32_t stepIndex) const noexcept {
        double tick = static_cast<double>(stepIndex) * stepTicks;
        if ((stepIndex & 1u) != 0u) {
            tick += stepTicks * static_cast<double>(std::clamp(swing, 0.0f, 0.45f));
        }
        return tick;
    }
};

class Motif {
public:
    uint32_t    id          = 0;
    std::string name        = "Motif 1";
    double      lengthTicks = engine::Transport::kPpq * 4.0;

    std::vector<PulseRow>  pulseRows;
    std::vector<NoteEvent> notes;

    PulseRow& ensurePulseRow(uint32_t instrumentIndex, uint8_t defaultPitch = 60) {
        for (auto& r : pulseRows) {
            if (r.instrumentIndex == instrumentIndex) return r;
        }
        PulseRow row{};
        row.instrumentIndex = instrumentIndex;
        row.defaultPitch    = defaultPitch;
        pulseRows.push_back(std::move(row));
        return pulseRows.back();
    }

    uint64_t addNote(uint32_t instrumentIndex, uint8_t pitch, double startTick,
                     double durationTicks, uint8_t velocity = 100) {
        NoteEvent n{};
        n.id              = ++nextNoteId_;
        n.instrumentIndex = instrumentIndex;
        n.pitch           = std::clamp<uint8_t>(pitch, 0, 127);
        n.velocity        = std::clamp<uint8_t>(velocity, 1, 127);
        n.startTick       = std::max(0.0, startTick);
        n.durationTicks   = std::max(30.0, durationTicks);
        notes.push_back(n);
        return n.id;
    }

    bool removeNote(uint64_t noteId) {
        const auto oldSize = notes.size();
        notes.erase(std::remove_if(notes.begin(), notes.end(),
                                   [&](const NoteEvent& n) { return n.id == noteId; }),
                    notes.end());
        return notes.size() != oldSize;
    }

    void collectMidiForInstrument(uint32_t instrumentIndex,
                                  double localStartTick,
                                  double localEndTick,
                                  double samplesPerTick,
                                  uint32_t blockBufferOffset,
                                  uint32_t sliceNumFrames,
                                  engine::MidiBlock& outMidi) const noexcept {
        if (localEndTick <= localStartTick) return;

        auto emitIfInWindow = [&](double eventTick, bool isNoteOn, uint8_t pitch, uint8_t vel) {
            if (eventTick >= localStartTick && eventTick < localEndTick) {
                const uint32_t relSample = static_cast<uint32_t>(
                    std::clamp(std::llround((eventTick - localStartTick) * samplesPerTick),
                               0LL, static_cast<long long>(sliceNumFrames > 0 ? sliceNumFrames - 1 : 0)));
                const uint32_t offset = blockBufferOffset + relSample;
                outMidi.push(isNoteOn
                    ? engine::MidiEvent::makeNoteOn(offset, 0, pitch, vel)
                    : engine::MidiEvent::makeNoteOff(offset, 0, pitch));
            }
        };

        for (const auto& row : pulseRows) {
            if (row.instrumentIndex != instrumentIndex) continue;
            for (uint32_t step = 0; step < row.stepCount && step < row.stepVelocities.size(); ++step) {
                const uint8_t vel = row.stepVelocities[step];
                if (vel == 0) continue;
                const double onTick  = row.stepStartTick(step);
                const double offTick = onTick + row.stepTicks * 0.85;
                emitIfInWindow(onTick,  true,  row.defaultPitch, vel);
                emitIfInWindow(offTick, false, row.defaultPitch, 0);
            }
        }

        for (const auto& n : notes) {
            if (n.instrumentIndex != instrumentIndex) continue;
            emitIfInWindow(n.startTick, true, n.pitch, n.velocity);
            emitIfInWindow(n.startTick + n.durationTicks, false, n.pitch, 0);
        }
    }

private:
    uint64_t nextNoteId_ = 0;
};

} // namespace prgt::sequencer
