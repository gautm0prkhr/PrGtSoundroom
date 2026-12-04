// File: modules/engine/src/winmm_midi_input.cpp
// Purpose: WinMM MIDI input enumeration and real-time MIM_DATA callback implementation
#include "prgt/engine/winmm_midi_input.hpp"

#include <windows.h>
#include <mmsystem.h>

namespace prgt::engine {

namespace {

void CALLBACK midiInProc(HMIDIIN /*hMidiIn*/, UINT wMsg, DWORD_PTR dwInstance,
                         DWORD_PTR dwParam1, DWORD_PTR /*dwParam2*/) {
    if (wMsg != MIM_DATA || dwInstance == 0) {
        return;
    }
    auto* self = reinterpret_cast<WinMmMidiInput*>(dwInstance);
    const uint32_t raw = static_cast<uint32_t>(dwParam1);
    MidiEvent ev{};
    ev.sampleOffset = 0;
    ev.status       = static_cast<uint8_t>(raw & 0xFFu);
    ev.data1        = static_cast<uint8_t>((raw >> 8) & 0xFFu);
    ev.data2        = static_cast<uint8_t>((raw >> 16) & 0xFFu);
    self->injectEvent(ev);
}

} // namespace

WinMmMidiInput::~WinMmMidiInput() {
    close();
}

std::vector<std::string> WinMmMidiInput::enumerateDevices() {
    std::vector<std::string> names;
    const UINT count = midiInGetNumDevs();
    names.reserve(count);

    for (UINT i = 0; i < count; ++i) {
        MIDIINCAPSA caps{};
        if (midiInGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            names.emplace_back(caps.szPname);
        }
    }
    return names;
}

bool WinMmMidiInput::openDevice(uint32_t deviceIndex) {
    close();
    if (deviceIndex >= midiInGetNumDevs()) {
        return false;
    }

    HMIDIIN handle = nullptr;
    const MMRESULT openRes = midiInOpen(&handle, deviceIndex,
                                        reinterpret_cast<DWORD_PTR>(&midiInProc),
                                        reinterpret_cast<DWORD_PTR>(this),
                                        CALLBACK_FUNCTION);
    if (openRes != MMSYSERR_NOERROR) {
        return false;
    }
    if (midiInStart(handle) != MMSYSERR_NOERROR) {
        midiInClose(handle);
        return false;
    }
    midiHandle_ = handle;
    return true;
}

void WinMmMidiInput::close() {
    if (midiHandle_) {
        auto handle = reinterpret_cast<HMIDIIN>(midiHandle_);
        midiInStop(handle);
        midiInReset(handle);
        midiInClose(handle);
        midiHandle_ = nullptr;
    }
}

void WinMmMidiInput::drainToBlock(MidiBlock& outBlock) noexcept {
    MidiEvent ev{};
    while (queue_.pop(ev)) {
        if (!outBlock.push(ev)) {
            break;
        }
    }
}

} // namespace prgt::engine
