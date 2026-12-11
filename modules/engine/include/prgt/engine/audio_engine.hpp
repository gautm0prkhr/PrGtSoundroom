#pragma once

#include "prgt/engine/asio_backend.hpp"
#include "prgt/engine/audio_logger.hpp"
#include "prgt/engine/edison_recorder.hpp"
#include "prgt/engine/midi_engine.hpp"
#include "prgt/engine/types.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace prgt {

using AudioProcessCallback = std::function<void(AudioBuffer& output,
                                                const TransportState& transport,
                                                double startTick,
                                                double endTick,
                                                std::vector<MidiEvent>& liveEvents)>;

struct EngineMetrics {
    float cpuLoadPercent = 0.0f;
    float masterPeakL = 0.0f;
    float masterPeakR = 0.0f;
    double sampleRate = 48000.0;
    uint32_t bufferFrames = 256;
    AudioBackendMode activeMode = AudioBackendMode::WasapiExclusive;
    std::string backendName = "WASAPI Exclusive 48kHz";
    bool deviceRunning = false;
    bool micCaptureActive = false;
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool start(AudioProcessCallback callback,
               uint32_t preferredBufferFrames = 256,
               AudioBackendMode mode = AudioBackendMode::WasapiExclusive,
               const std::string& asioDriverClsid = "");
    void stop();
    bool switchBackend(AudioBackendMode mode, const std::string& asioDriverClsid = "");

    void startMicCapture();
    void stopMicCapture();

    EdisonRecorder& edison() { return edison_; }
    const EdisonRecorder& edison() const { return edison_; }
    AsioBackend& asio() { return asio_; }
    MidiEngine& midi() { return midi_; }
    AudioLogger& audioLogger() { return audioLogger_; }
    const AudioLogger& audioLogger() const { return audioLogger_; }

    void setPlaying(bool playing);
    void stopAndRewind();
    void setRecording(bool recording);
    void setLooping(bool looping);
    void setMetronome(bool enabled, float volume = 0.45f);
    void setMode(PlaybackMode mode);
    void setBpm(double bpm);
    void setActivePattern(int patternIndex);
    void setCurrentTick(double tick);
    void setSwing(float swing);
    void setMasterVolume(float volume);

    void pushLiveMidi(const MidiEvent& ev);

    TransportState getTransportSnapshot() const;
    EngineMetrics getMetrics() const;

    void processBlock(AudioBuffer& outBuffer, AudioProcessCallback& callback);

    // Offline WAV export (16-bit or 24-bit PCM stereo)
    bool exportWav(const std::string& filePath,
                   double durationSeconds,
                   AudioProcessCallback callback,
                   double sampleRate = 48000.0,
                   uint32_t blockSize = 512,
                   uint16_t bitsPerSample = 24);

    void copyScopeSamples(std::array<float, 256>& dst) const;

private:
    void audioThreadMain();
    void captureThreadMain();
    void runBlockInternal(AudioBuffer& buffer);
    void mixMetronome(AudioBuffer& out, const TransportState& snap, double startTick, double endTick);

    mutable std::mutex transportMutex_;
    TransportState transport_{};

    AudioProcessCallback callback_;
    SpscRingBuffer<MidiEvent, 512> liveMidiQueue_;
    EdisonRecorder edison_;
    AsioBackend asio_;
    MidiEngine midi_;
    AudioLogger audioLogger_{60.0};

    // Metronome click synth state
    double metroPhase_ = 0.0;
    float metroEnv_ = 0.0f;
    float metroFreq_ = 1200.0f;

    std::atomic<bool> running_{false};
    std::atomic<bool> captureRunning_{false};
    std::atomic<bool> micHardwareActive_{false};
    std::thread audioThread_;
    std::thread captureThread_;

    AudioBackendMode requestedMode_ = AudioBackendMode::WasapiExclusive;
    AudioBackendMode activeMode_ = AudioBackendMode::WasapiExclusive;
    std::string requestedAsioClsid_;

    std::atomic<float> cpuLoad_{0.0f};
    std::atomic<float> peakL_{0.0f};
    std::atomic<float> peakR_{0.0f};
    std::atomic<double> activeSampleRate_{48000.0};
    std::atomic<uint32_t> activeBufferFrames_{256};
    mutable std::mutex backendMutex_;
    std::string backendName_ = "WASAPI Exclusive 48kHz";

    mutable std::mutex scopeMutex_;
    std::array<float, 256> scopeRing_{};
    size_t scopeWriteIdx_ = 0;
};

} // namespace prgt
