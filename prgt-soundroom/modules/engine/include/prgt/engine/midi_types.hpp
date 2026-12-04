// File: modules/engine/include/prgt/engine/midi_types.hpp
// Purpose: Sample-offset MIDI event structures and fixed-capacity per-block event list
#pragma once

#include <array>
#include <cstdint>

namespace prgt::engine {

enum class MidiType : uint8_t {
    NoteOff        = 0x80,
    NoteOn         = 0x90,
    ControlChange  = 0xB0,
    PitchBend      = 0xE0
};

struct MidiEvent {
    uint32_t sampleOffset = 0;
    uint8_t  status       = 0;
    uint8_t  data1        = 0;
    uint8_t  data2        = 0;
    uint8_t  reserved     = 0;

    [[nodiscard]] MidiType type() const noexcept {
        return static_cast<MidiType>(status & 0xF0u);
    }
    [[nodiscard]] uint8_t channel() const noexcept {
        return static_cast<uint8_t>(status & 0x0Fu);
    }

    static MidiEvent makeNoteOn(uint32_t offset, uint8_t ch, uint8_t note, uint8_t vel) noexcept {
        return { offset, static_cast<uint8_t>(0x90u | (ch & 0x0Fu)), note, vel, 0 };
    }
    static MidiEvent makeNoteOff(uint32_t offset, uint8_t ch, uint8_t note) noexcept {
        return { offset, static_cast<uint8_t>(0x80u | (ch & 0x0Fu)), note, 0, 0 };
    }
};

struct MidiBlock {
    static constexpr uint32_t kMaxEvents = 256;
    std::array<MidiEvent, kMaxEvents> events{};
    uint32_t count = 0;

    void clear() noexcept { count = 0; }

    bool push(const MidiEvent& ev) noexcept {
        if (count >= kMaxEvents) return false;
        events[count++] = ev;
        return true;
    }
};

} // namespace prgt::engine
