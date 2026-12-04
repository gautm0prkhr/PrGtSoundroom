// File: modules/mixer/include/prgt/mixer/console_deck.hpp
// Purpose: 65-strip Console Deck (Master + 64 Strips) with cycle-safe DAG sends, sidechains, and master limiter
#pragma once

#include "prgt/mixer/mixer_strip.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace prgt::mixer {

struct RouteEdge {
    uint32_t fromStrip     = 1;
    uint32_t toStrip       = 0;
    float    sendGain      = 1.0f;
    bool     preFader      = false;
    bool     sidechainOnly = false;
};

class ConsoleDeck {
public:
    static constexpr uint32_t kNumStrips = 65;

    ConsoleDeck();

    void prepare(double sampleRate);
    void beginBlock(uint32_t numFrames) noexcept;
    void feedStrip(uint32_t stripIndex, const engine::StereoBuffer& input, uint32_t numFrames) noexcept;
    void processGraph(engine::StereoBuffer& masterOut, uint32_t numFrames) noexcept;

    bool addRoute(const RouteEdge& edge);
    bool removeRoute(uint32_t fromStrip, uint32_t toStrip, bool sidechainOnly);
    void clearRoutesFrom(uint32_t fromStrip);
    void clearAllRoutes();
    [[nodiscard]] bool wouldCreateCycle(uint32_t fromStrip, uint32_t toStrip) const;
    [[nodiscard]] const std::vector<RouteEdge>& routes() const noexcept { return routes_; }

    ConsoleStrip& strip(uint32_t index) noexcept {
        return strips_[index < kNumStrips ? index : 0];
    }
    const ConsoleStrip& strip(uint32_t index) const noexcept {
        return strips_[index < kNumStrips ? index : 0];
    }

    void setMasterLimiterEnabled(bool enabled) noexcept { masterLimiterEnabled_ = enabled; }
    [[nodiscard]] bool masterLimiterEnabled() const noexcept { return masterLimiterEnabled_; }

private:
    void rebuildTopologicalOrder();

    std::array<ConsoleStrip, kNumStrips> strips_{};
    std::vector<RouteEdge> routes_;
    std::vector<uint32_t> executionOrder_;
    double sampleRate_ = 48000.0;
    bool masterLimiterEnabled_ = true;
};

} // namespace prgt::mixer
