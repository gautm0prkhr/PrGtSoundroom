#include "prgt/mixer/analyzer.hpp"

#include <cmath>
#include <complex>

namespace prgt {

MasteringAnalyzer::MasteringAnalyzer() {
    snapshot_.spectrumDb.fill(-90.0f);
}

void MasteringAnalyzer::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    ringMono_.fill(0.0f);
    ringWrite_ = 0;
    samplesSinceFft_ = 0;
    momentaryPower_ = 1e-7f;
    shortTermPower_ = 1e-7f;
    peakHold_ = 1e-6f;
    corrSmooth_ = 1.0f;
}

void MasteringAnalyzer::pushBlock(const AudioBuffer& buffer) {
    const size_t n = buffer.frames();
    if (n == 0) return;

    float blockSq = 0.0f;
    float blockPeak = 0.0f;
    float dotLR = 0.0f, sumL2 = 0.0f, sumR2 = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float l = buffer.left[i];
        const float r = buffer.right[i];
        const float m = 0.5f * (l + r);
        ringMono_[ringWrite_] = m;
        ringWrite_ = (ringWrite_ + 1) % kFftSize;

        blockSq += 0.5f * (l * l + r * r);
        blockPeak = (std::max)(blockPeak, (std::max)(std::fabs(l), std::fabs(r)));
        dotLR += l * r;
        sumL2 += l * l;
        sumR2 += r * r;
    }

    const float meanSq = blockSq / static_cast<float>(n);
    const float blockSec = static_cast<float>(n) / static_cast<float>(sampleRate_);
    const float momAlpha = 1.0f - std::exp(-blockSec / 0.4f);   // 400ms ITU-R BS.1770 momentary
    const float stAlpha  = 1.0f - std::exp(-blockSec / 3.0f);   // 3.0s short-term LUFS
    momentaryPower_ += momAlpha * (meanSq - momentaryPower_);
    shortTermPower_ += stAlpha * (meanSq - shortTermPower_);
    peakHold_ = (std::max)(blockPeak, peakHold_ * 0.94f);

    const float denom = std::sqrt((std::max)(1e-10f, sumL2 * sumR2));
    const float corr = (sumL2 + sumR2 > 1e-7f) ? clampf(dotLR / denom, -1.0f, 1.0f) : 1.0f;
    corrSmooth_ = corrSmooth_ * 0.85f + corr * 0.15f;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.momentaryLufs = clampf(-0.691f + 10.0f * std::log10((std::max)(1e-7f, momentaryPower_)), -70.0f, 0.0f);
        snapshot_.shortTermLufs = clampf(-0.691f + 10.0f * std::log10((std::max)(1e-7f, shortTermPower_)), -70.0f, 0.0f);
        snapshot_.truePeakDb = clampf(gainToDb(peakHold_), -90.0f, 6.0f);
        snapshot_.phaseCorrelation = corrSmooth_;

        const size_t step = (std::max)(size_t(1), n / snapshot_.vectorX.size());
        for (size_t k = 0; k < snapshot_.vectorX.size(); ++k) {
            const size_t idx = (k * step) % n;
            const float l = buffer.left[idx];
            const float r = buffer.right[idx];
            // 45-degree rotated Mid/Side Lissajous display
            snapshot_.vectorX[k] = clampf((l - r) * 0.7071f, -1.0f, 1.0f);
            snapshot_.vectorY[k] = clampf((l + r) * 0.7071f, -1.0f, 1.0f);
        }
    }

    samplesSinceFft_ += n;
    if (samplesSinceFft_ >= 256) {
        samplesSinceFft_ = 0;
        computeFftSpectrum();
    }
}

void MasteringAnalyzer::computeFftSpectrum() {
    std::array<std::complex<float>, kFftSize> x{};
    for (size_t i = 0; i < kFftSize; ++i) {
        const float w = 0.5f * (1.0f - std::cos(static_cast<float>(kTwoPi * i / (kFftSize - 1))));
        x[i] = std::complex<float>(ringMono_[(ringWrite_ + i) % kFftSize] * w, 0.0f);
    }

    // Bit-reversal permutation
    for (size_t i = 1, j = 0; i < kFftSize; ++i) {
        size_t bit = kFftSize >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }

    // Iterative Cooley-Tukey Radix-2 FFT
    for (size_t len = 2; len <= kFftSize; len <<= 1) {
        const float ang = static_cast<float>(-kTwoPi / static_cast<double>(len));
        const std::complex<float> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < kFftSize; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t j = 0; j < len / 2; ++j) {
                const auto u = x[i + j];
                const auto v = x[i + j + len / 2] * w;
                x[i + j] = u + v;
                x[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }

    std::array<float, 64> bands{};
    const float minF = 24.0f;
    const float maxF = static_cast<float>((std::min)(20000.0, sampleRate_ * 0.48));
    const float binHz = static_cast<float>(sampleRate_) / static_cast<float>(kFftSize);

    for (size_t b = 0; b < bands.size(); ++b) {
        const float t0 = static_cast<float>(b) / static_cast<float>(bands.size());
        const float t1 = static_cast<float>(b + 1) / static_cast<float>(bands.size());
        const float f0 = minF * std::pow(maxF / minF, t0);
        const float f1 = minF * std::pow(maxF / minF, t1);
        const size_t k0 = (std::max)(size_t(1), static_cast<size_t>(f0 / binHz));
        const size_t k1 = (std::min)(kFftSize / 2 - 1, (std::max)(k0 + 1, static_cast<size_t>(f1 / binHz)));
        float peakMag = 1e-6f;
        for (size_t k = k0; k <= k1; ++k) {
            const float mag = std::abs(x[k]) / (static_cast<float>(kFftSize) * 0.25f);
            peakMag = (std::max)(peakMag, mag);
        }
        bands[b] = clampf(gainToDb(peakMag), -90.0f, 0.0f);
    }

    std::lock_guard<std::mutex> lock(mutex_);
    for (size_t b = 0; b < bands.size(); ++b) {
        snapshot_.spectrumDb[b] = (bands[b] > snapshot_.spectrumDb[b])
            ? bands[b] : (snapshot_.spectrumDb[b] * 0.80f + bands[b] * 0.20f);
    }
}

AnalyzerSnapshot MasteringAnalyzer::getSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

} // namespace prgt
