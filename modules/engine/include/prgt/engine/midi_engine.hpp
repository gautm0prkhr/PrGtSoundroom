#pragma once

#include "prgt/engine/types.hpp"
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace prgt {

struct MidiDeviceInfo {
    uint32_t id = 0;
    std::string name;
};

struct MidiLearnBinding {
    int ccNumber = 1;       // 0..127
    int targetMixerTrack = 0;
    std::string targetParam; // "Volume", "Pan", "EQ", or FX parameter name
    float minVal = 0.0f;
    float maxVal = 1.0f;
};

struct SmfNote {
    double startTick = 0.0;
    double durationTicks = 240.0;
    int pitch = 60;
    float velocity = 0.85f;
};

// Windows WinMM Hardware MIDI Input + MIDI Learn CC Matrix + Standard MIDI File (.mid) I/O
class MidiEngine {
public:
    using MidiCallback = std::function<void(const MidiEvent& ev)>;

    MidiEngine();
    ~MidiEngine();

    static std::vector<MidiDeviceInfo> enumerateInputDevices();

    bool openInputDevice(uint32_t deviceId, MidiCallback cb);
    void closeInputDevice();
    bool isDeviceOpen() const { return deviceOpen_; }
    const std::string& activeDeviceName() const { return activeDeviceName_; }

    // Process incoming MIDI (from hardware WinMM or virtual controller)
    void injectRawShortMessage(uint32_t msg, int activeChannelIndex);

    // MIDI Learn CC Mapping
    void armMidiLearn(int mixerTrack, const std::string& paramName);
    void cancelMidiLearn();
    bool isLearnArmed() const { return learnArmed_; }
    const std::vector<MidiLearnBinding>& bindings() const { return bindings_; }
    void clearBindings();

    // Returns list of (mixerTrack, paramName, normalizedValue) triggered by a CC message
    std::vector<std::tuple<int, std::string, float>> processCcForLearnAndBindings(int ccNumber, float normalized01);

    // Standard MIDI File (SMF Type 0/1) Import & Export
    static bool exportMidiFile(const std::string& filePath,
                               const std::vector<SmfNote>& notes,
                               double bpm = 128.0);
    static bool importMidiFile(const std::string& filePath,
                               std::vector<SmfNote>& outNotes,
                               double* outBpm = nullptr);

private:
    bool deviceOpen_ = false;
    std::string activeDeviceName_;
    void* midiInHandle_ = nullptr; // HMIDIIN on Windows
    MidiCallback callback_;

    mutable std::mutex learnMutex_;
    bool learnArmed_ = false;
    int learnTrack_ = 0;
    std::string learnParam_;
    std::vector<MidiLearnBinding> bindings_;
};

} // namespace prgt
