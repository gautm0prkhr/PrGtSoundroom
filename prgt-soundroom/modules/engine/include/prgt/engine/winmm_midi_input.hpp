// File: modules/engine/include/prgt/engine/winmm_midi_input.hpp
// Purpose: Windows WinMM hardware MIDI controller input pushed to a lock-free FIFO
#pragma once

#include "prgt/engine/lock_free_queue.hpp"
#include "prgt/engine/midi_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace prgt::engine {

class WinMmMidiInput {
public:
    WinMmMidiInput() = default;
    ~WinMmMidiInput();

    WinMmMidiInput(const WinMmMidiInput&) = delete;
    WinMmMidiInput& operator=(const WinMmMidiInput&) = delete;

    static std::vector<std::string> enumerateDevices();

    bool openDevice(uint32_t deviceIndex);
    void close();

    void drainToBlock(MidiBlock& outBlock) noexcept;

    bool injectEvent(const MidiEvent& ev) noexcept { return queue_.push(ev); }

private:
    void* midiHandle_ = nullptr;
    SpscRingBuffer<MidiEvent, 1024> queue_{};
};

} // namespace prgt::engine
