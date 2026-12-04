// File: modules/sequencer/include/prgt/sequencer/audio_snapshot.hpp
// Purpose: v0.4 Lock-Free 4-slot RCU snapshot store eliminating std::try_to_lock audio drops
#pragma once

#include "prgt/host/native_plugin.hpp"
#include "prgt/sequencer/audio_clip.hpp"
#include "prgt/sequencer/automation.hpp"
#include "prgt/sequencer/motif.hpp"
#include "prgt/sequencer/stage_timeline.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace prgt::sequencer {

enum class PlaybackMode : uint8_t {
    Motif,
    Stage
};

struct InstrumentSnapshot {
    uint32_t id           = 0;
    uint32_t stripIndex   = 1;
    float    gain         = 0.85f;
    float    pan          = 0.0f;
    bool     muted        = false;
    bool     solo         = false;
    std::shared_ptr<host::INativePlugin> plugin;
};

struct AudioSceneSnapshot {
    uint64_t version                  = 0;
    PlaybackMode playbackMode         = PlaybackMode::Motif;
    uint32_t activeMotifIndex         = 0;
    uint32_t selectedInstrumentIndex  = 0;
    double   timelineTotalLengthTicks = 3840.0 * 4.0;

    std::vector<InstrumentSnapshot> instruments;
    std::vector<Motif>              motifs;
    std::vector<ModulationCurve>    curves;
    std::vector<StageClip>          stageClips;
    std::vector<AudioClipAsset>     audioClips;
};

// Single-Producer (UI thread) / Single-Consumer (Real-Time Audio thread) 4-slot RCU Snapshot Store.
// Audio thread never locks, never allocates, and never drops an audio block during UI mutations.
class AudioSnapshotStore {
public:
    static constexpr uint32_t kNumSlots = 4;
    static constexpr uint32_t kNoSlot   = 0xFFFFFFFFu;

    AudioSnapshotStore() {
        publishedSlot_.store(0, std::memory_order_relaxed);
        readerSlot_.store(kNoSlot, std::memory_order_relaxed);
    }

    // Called on UI thread: writes a fresh immutable snapshot into an unused slot and publishes atomically
    void publish(AudioSceneSnapshot&& nextSnapshot) {
        const uint32_t curPub = publishedSlot_.load(std::memory_order_relaxed);
        const uint32_t curRead = readerSlot_.load(std::memory_order_seq_cst);

        uint32_t writeSlot = (curPub + 1) % kNumSlots;
        while (writeSlot == curPub || writeSlot == curRead) {
            writeSlot = (writeSlot + 1) % kNumSlots;
        }

        nextSnapshot.version = ++versionCounter_;
        slots_[writeSlot] = std::move(nextSnapshot);
        publishedSlot_.store(writeSlot, std::memory_order_seq_cst);
    }

    // RAII guard for wait-free reading on the real-time audio thread
    class ReadGuard {
    public:
        explicit ReadGuard(AudioSnapshotStore& store) noexcept : store_(store) {
            uint32_t idx = store_.publishedSlot_.load(std::memory_order_acquire);
            for (int tries = 0; tries < 4; ++tries) {
                store_.readerSlot_.store(idx, std::memory_order_seq_cst);
                const uint32_t check = store_.publishedSlot_.load(std::memory_order_seq_cst);
                if (check == idx) break;
                idx = check;
            }
            slotIndex_ = idx;
        }

        ~ReadGuard() noexcept {
            store_.readerSlot_.store(kNoSlot, std::memory_order_release);
        }

        ReadGuard(const ReadGuard&) = delete;
        ReadGuard& operator=(const ReadGuard&) = delete;

        [[nodiscard]] const AudioSceneSnapshot& get() const noexcept {
            return store_.slots_[slotIndex_];
        }

    private:
        AudioSnapshotStore& store_;
        uint32_t slotIndex_ = 0;
    };

    [[nodiscard]] ReadGuard acquireForAudio() noexcept {
        return ReadGuard(*this);
    }

    [[nodiscard]] uint64_t currentVersion() const noexcept {
        return slots_[publishedSlot_.load(std::memory_order_acquire)].version;
    }

private:
    std::array<AudioSceneSnapshot, kNumSlots> slots_{};
    alignas(64) std::atomic<uint32_t> publishedSlot_{0};
    alignas(64) std::atomic<uint32_t> readerSlot_{kNoSlot};
    uint64_t versionCounter_ = 0;
};

} // namespace prgt::sequencer
