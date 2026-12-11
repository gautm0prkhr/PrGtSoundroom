#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace prgt {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 6.28318530717958647692;
inline constexpr int kPpq = 960;
inline constexpr int kMaxMixerTracks = 125; // 0 = Master, 1..124 = Inserts
inline constexpr int kMaxFxSlots = 10;

struct AudioBuffer {
    std::vector<float> left;
    std::vector<float> right;

    AudioBuffer() = default;
    explicit AudioBuffer(size_t numFrames) : left(numFrames, 0.0f), right(numFrames, 0.0f) {}

    void resize(size_t numFrames) {
        left.assign(numFrames, 0.0f);
        right.assign(numFrames, 0.0f);
    }

    void clear() {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
    }

    size_t frames() const { return left.size(); }

    void addFrom(const AudioBuffer& src, float gainL = 1.0f, float gainR = 1.0f) {
        const size_t n = (std::min)(left.size(), src.left.size());
        for (size_t i = 0; i < n; ++i) {
            left[i] += src.left[i] * gainL;
            right[i] += src.right[i] * gainR;
        }
    }
};

enum class AudioBackendMode : uint8_t {
    WasapiExclusive = 0,
    WasapiShared = 1,
    Asio = 2,
    SoftwareFallback = 3
};

enum class MidiType : uint8_t {
    NoteOn = 0,
    NoteOff = 1,
    ControlChange = 2,
    PitchBend = 3
};

struct MidiEvent {
    MidiType type = MidiType::NoteOn;
    int channelIndex = 0;
    int note = 60;          // 0..127 (C4 = 60) or CC number when type == ControlChange
    float velocity = 0.85f; // 0..1 (or normalized CC value)
    float pan = 0.0f;       // -1..+1
    float finePitch = 0.0f; // semitones
    bool slide = false;
    uint32_t sampleOffset = 0;
};

enum class PlaybackMode : uint8_t {
    Pattern = 0,
    Song = 1
};

struct TransportState {
    bool playing = false;
    bool recording = false;
    bool looping = true;
    bool metronomeEnabled = false;
    float metronomeVolume = 0.45f;
    PlaybackMode mode = PlaybackMode::Pattern;
    double bpm = 128.0;
    double sampleRate = 48000.0;
    double currentTick = 0.0;
    int activePatternIndex = 0;
    float swing = 0.0f;
    float masterVolume = 0.85f;
};

struct ParamSpec {
    std::string id;
    std::string name;
    std::string unit;
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.5f;
    float value = 0.5f;
};

inline float midiNoteToFreq(float midiNote) {
    return 440.0f * std::pow(2.0f, (midiNote - 69.0f) / 12.0f);
}

inline float freqToMidiNote(float freq) {
    return 69.0f + 12.0f * std::log2((std::max)(freq, 1.0f) / 440.0f);
}

inline float dbToGain(float db) {
    return std::pow(10.0f, db / 20.0f);
}

inline float gainToDb(float gain) {
    return 20.0f * std::log10((std::max)(gain, 1e-6f));
}

inline float clampf(float v, float lo, float hi) {
    return (std::max)(lo, (std::min)(hi, v));
}

template <typename T, size_t Capacity>
class SpscRingBuffer {
public:
    bool push(const T& item) {
        const size_t head = head_.load(std::memory_order_relaxed);
        const size_t next = (head + 1) % Capacity;
        if (next == tail_.load(std::memory_order_acquire)) {
            return false;
        }
        buffer_[head] = item;
        head_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(T& out) {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) {
            return false;
        }
        out = buffer_[tail];
        tail_.store((tail + 1) % Capacity, std::memory_order_release);
        return true;
    }

    void clear() {
        tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
    }

private:
    std::array<T, Capacity> buffer_{};
    std::atomic<size_t> head_{0};
    std::atomic<size_t> tail_{0};
};

} // namespace prgt
