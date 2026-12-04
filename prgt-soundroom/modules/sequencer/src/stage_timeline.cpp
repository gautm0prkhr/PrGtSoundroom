// File: modules/sequencer/src/stage_timeline.cpp
// Purpose: Implementation of StageTimeline clip placement, moving, resizing, and length calculation
#include "prgt/sequencer/stage_timeline.hpp"

#include <algorithm>

namespace prgt::sequencer {

uint64_t StageTimeline::addClip(uint32_t laneIndex, ClipType type, uint32_t resourceId,
                                double startTick, double lengthTicks) {
    StageClip c{};
    c.id          = ++nextClipId_;
    c.laneIndex   = laneIndex;
    c.type        = type;
    c.resourceId  = resourceId;
    c.startTick   = std::max(0.0, startTick);
    c.lengthTicks = std::max(240.0, lengthTicks);
    clips_.push_back(c);
    return c.id;
}

bool StageTimeline::removeClip(uint64_t clipId) {
    const auto oldSize = clips_.size();
    clips_.erase(std::remove_if(clips_.begin(), clips_.end(),
                                [&](const StageClip& c) { return c.id == clipId; }),
                 clips_.end());
    return clips_.size() != oldSize;
}

bool StageTimeline::moveClip(uint64_t clipId, uint32_t newLane, double newStartTick) {
    for (auto& c : clips_) {
        if (c.id == clipId) {
            c.laneIndex = newLane;
            c.startTick = std::max(0.0, newStartTick);
            return true;
        }
    }
    return false;
}

bool StageTimeline::resizeClip(uint64_t clipId, double newLengthTicks) {
    for (auto& c : clips_) {
        if (c.id == clipId) {
            c.lengthTicks = std::max(240.0, newLengthTicks);
            return true;
        }
    }
    return false;
}

double StageTimeline::totalLengthTicks() const noexcept {
    double maxEnd = 3840.0 * 4.0;
    for (const auto& c : clips_) {
        maxEnd = std::max(maxEnd, c.startTick + c.lengthTicks);
    }
    return maxEnd;
}

} // namespace prgt::sequencer
