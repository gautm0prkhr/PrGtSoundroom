// File: modules/engine/include/prgt/engine/transport.hpp
// Purpose: Sample-accurate musical clock, PPQ conversion, and loop boundary transport engine
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace prgt::engine {

class Transport {
public:
    static constexpr double kPpq = 960.0; // Ticks per quarter note

    struct BlockSlice {
        int64_t  startSample  = 0;
        int64_t  endSample    = 0;
        double   startTick    = 0.0;
        double   endTick      = 0.0;
        uint32_t bufferOffset = 0;
        uint32_t numFrames    = 0;
    };

    void setSampleRate(double sr) noexcept {
        sampleRate_.store(std::max(8000.0, sr), std::memory_order_release);
    }

    void setBpm(double bpm) noexcept {
        bpm_.store(std::clamp(bpm, 20.0, 400.0), std::memory_order_release);
    }

    void setPlaying(bool play) noexcept {
        playing_.store(play, std::memory_order_release);
    }

    void setLoopEnabled(bool enabled) noexcept {
        loopEnabled_.store(enabled, std::memory_order_release);
    }

    void setLoopTicks(double startTick, double endTick) noexcept {
        if (endTick > startTick) {
            loopStartTick_.store(startTick, std::memory_order_release);
            loopEndTick_.store(endTick, std::memory_order_release);
        }
    }

    void seekTick(double tick) noexcept {
        const double clamped = std::max(0.0, tick);
        playheadSample_.store(tickToSample(clamped), std::memory_order_release);
    }

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_.load(std::memory_order_acquire); }
    [[nodiscard]] double bpm() const noexcept        { return bpm_.load(std::memory_order_acquire); }
    [[nodiscard]] bool isPlaying() const noexcept    { return playing_.load(std::memory_order_acquire); }
    [[nodiscard]] bool isLoopEnabled() const noexcept{ return loopEnabled_.load(std::memory_order_acquire); }
    [[nodiscard]] int64_t currentSample() const noexcept { return playheadSample_.load(std::memory_order_acquire); }
    [[nodiscard]] double currentTick() const noexcept    { return sampleToTick(currentSample()); }

    [[nodiscard]] double samplesPerTick() const noexcept {
        const double sr  = sampleRate();
        const double bpmVal = bpm();
        return (sr * 60.0) / (bpmVal * kPpq);
    }

    [[nodiscard]] int64_t tickToSample(double tick) const noexcept {
        return static_cast<int64_t>(std::llround(tick * samplesPerTick()));
    }

    [[nodiscard]] double sampleToTick(int64_t sample) const noexcept {
        return static_cast<double>(sample) / samplesPerTick();
    }

    uint32_t advanceBlock(uint32_t numFrames, BlockSlice outSlices[2]) noexcept {
        if (!isPlaying() || numFrames == 0) {
            return 0;
        }

        const double spt = samplesPerTick();
        int64_t pos = playheadSample_.load(std::memory_order_relaxed);
        const bool loop = isLoopEnabled();
        const int64_t loopStart = static_cast<int64_t>(std::llround(loopStartTick_.load(std::memory_order_acquire) * spt));
        const int64_t loopEnd   = static_cast<int64_t>(std::llround(loopEndTick_.load(std::memory_order_acquire) * spt));

        uint32_t sliceCount = 0;
        uint32_t remaining  = numFrames;
        uint32_t offset     = 0;

        while (remaining > 0 && sliceCount < 2) {
            if (loop && loopEnd > loopStart && pos >= loopEnd) {
                pos = loopStart;
            }

            uint32_t framesThisSlice = remaining;
            if (loop && loopEnd > loopStart && (pos + static_cast<int64_t>(framesThisSlice)) > loopEnd) {
                framesThisSlice = static_cast<uint32_t>(loopEnd - pos);
            }

            BlockSlice& s = outSlices[sliceCount++];
            s.startSample  = pos;
            s.endSample    = pos + static_cast<int64_t>(framesThisSlice);
            s.startTick    = static_cast<double>(s.startSample) / spt;
            s.endTick      = static_cast<double>(s.endSample) / spt;
            s.bufferOffset = offset;
            s.numFrames    = framesThisSlice;

            pos       += static_cast<int64_t>(framesThisSlice);
            offset    += framesThisSlice;
            remaining -= framesThisSlice;

            if (loop && loopEnd > loopStart && pos >= loopEnd) {
                pos = loopStart;
            }
        }

        playheadSample_.store(pos, std::memory_order_release);
        return sliceCount;
    }

private:
    std::atomic<double>  sampleRate_{48000.0};
    std::atomic<double>  bpm_{128.0};
    std::atomic<bool>    playing_{false};
    std::atomic<bool>    loopEnabled_{true};
    std::atomic<double>  loopStartTick_{0.0};
    std::atomic<double>  loopEndTick_{kPpq * 4.0};
    std::atomic<int64_t> playheadSample_{0};
};

} // namespace prgt::engine
