// File: modules/sequencer/include/prgt/sequencer/stage_timeline.hpp
// Purpose: Stage Timeline (multi-lane arrangement view) hosting Motif, Curve, and Audio Clips
#pragma once

#include <cstdint>
#include <vector>

namespace prgt::sequencer {

enum class ClipType : uint8_t {
    MotifClip,
    CurveClip,
    AudioClip
};

struct StageClip {
    uint64_t id              = 0;
    uint32_t laneIndex       = 0;
    ClipType type            = ClipType::MotifClip;
    uint32_t resourceId      = 0;
    double   startTick       = 0.0;
    double   lengthTicks     = 3840.0;
    double   trimOffsetTicks = 0.0;
};

class StageTimeline {
public:
    static constexpr uint32_t kDefaultLanes = 16;

    uint64_t addClip(uint32_t laneIndex, ClipType type, uint32_t resourceId,
                     double startTick, double lengthTicks);
    bool removeClip(uint64_t clipId);
    bool moveClip(uint64_t clipId, uint32_t newLane, double newStartTick);
    bool resizeClip(uint64_t clipId, double newLengthTicks);
    void clear() noexcept { clips_.clear(); nextClipId_ = 0; }

    [[nodiscard]] double totalLengthTicks() const noexcept;
    [[nodiscard]] const std::vector<StageClip>& clips() const noexcept { return clips_; }
    std::vector<StageClip>& clips() noexcept { return clips_; }

private:
    std::vector<StageClip> clips_;
    uint64_t nextClipId_ = 0;
};

} // namespace prgt::sequencer
