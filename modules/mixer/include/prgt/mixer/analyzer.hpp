#pragma once

#include "prgt/engine/types.hpp"
#include <array>
#include <mutex>

namespace prgt {

struct AnalyzerSnapshot {
    std::array<float, 64> spectrumDb{};     // -90..0 dB across 20Hz..20kHz
    std::array<float, 128> vectorX{};       // Lissajous X (Mid/L)
    std::array<float, 128> vectorY{};       // Lissajous Y (Side/R)
    float momentaryLufs = -70.0f;
    float shortTermLufs = -70.0f;
    float truePeakDb = -90.0f;
    float phaseCorrelation = 1.0f;          // -1 (out of phase) .. +1 (mono/in-phase)
};

// PrGt Wave Candy — Real-Time 1024-pt FFT Spectrum, LUFS Meter & Stereo Vectorscope
class MasteringAnalyzer {
public:
    MasteringAnalyzer();

    void prepare(double sampleRate);
    void pushBlock(const AudioBuffer& buffer);
    AnalyzerSnapshot getSnapshot() const;

private:
    void computeFftSpectrum();

    double sampleRate_ = 48000.0;
    static constexpr size_t kFftSize = 1024;
    std::array<float, kFftSize> ringMono_{};
    size_t ringWrite_ = 0;
    size_t samplesSinceFft_ = 0;

    // K-weighting / loudness accumulators
    float momentaryPower_ = 1e-7f;
    float shortTermPower_ = 1e-7f;
    float peakHold_ = 1e-6f;
    float corrSmooth_ = 1.0f;

    mutable std::mutex mutex_;
    AnalyzerSnapshot snapshot_{};
};

} // namespace prgt
