// File: modules/mixer/src/console_deck.cpp
// Purpose: Implementation of ConsoleDeck topological routing, strip processing, stereo width, and master limiting
#include "prgt/mixer/console_deck.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <string>

namespace prgt::mixer {

ConsoleDeck::ConsoleDeck() : strips_(kNumStrips) {
    strips_[0].index = 0;
    strips_[0].name  = "Master";
    strips_[0].gain  = 1.0f;

    for (uint32_t i = 1; i < kNumStrips; ++i) {
        strips_[i].index = i;
        strips_[i].name  = "Strip " + std::to_string(i);
        strips_[i].gain  = 0.85f;
        routes_.push_back(RouteEdge{ i, 0, 1.0f, false, false });
    }

    rebuildTopologicalOrder();
}

void ConsoleDeck::prepare(double sampleRate) {
    sampleRate_ = std::max(8000.0, sampleRate);
    for (auto& s : strips_) {
        s.prepare(sampleRate_);
    }
}

void ConsoleDeck::beginBlock(uint32_t numFrames) noexcept {
    for (auto& s : strips_) {
        s.audioBuffer.clear(numFrames);
        s.sidechainBuffer.clear(numFrames);
    }
}

void ConsoleDeck::feedStrip(uint32_t stripIndex, const engine::StereoBuffer& input, uint32_t numFrames) noexcept {
    if (stripIndex >= kNumStrips) return;
    strips_[stripIndex].audioBuffer.mixFrom(input, numFrames, 1.0f, 1.0f);
}

bool ConsoleDeck::wouldCreateCycle(uint32_t fromStrip, uint32_t toStrip) const {
    if (fromStrip == toStrip) return true;
    if (fromStrip == 0) return true;

    std::array<bool, kNumStrips> visited{};
    std::queue<uint32_t> q;
    q.push(toStrip);
    visited[toStrip] = true;

    while (!q.empty()) {
        const uint32_t cur = q.front();
        q.pop();
        if (cur == fromStrip) return true;

        for (const auto& edge : routes_) {
            if (edge.fromStrip == cur && edge.toStrip < kNumStrips && !visited[edge.toStrip]) {
                visited[edge.toStrip] = true;
                q.push(edge.toStrip);
            }
        }
    }
    return false;
}

bool ConsoleDeck::addRoute(const RouteEdge& edge) {
    if (edge.fromStrip >= kNumStrips || edge.toStrip >= kNumStrips) return false;
    if (wouldCreateCycle(edge.fromStrip, edge.toStrip)) return false;

    for (auto& existing : routes_) {
        if (existing.fromStrip == edge.fromStrip &&
            existing.toStrip == edge.toStrip &&
            existing.sidechainOnly == edge.sidechainOnly) {
            existing.sendGain = edge.sendGain;
            existing.preFader = edge.preFader;
            return true;
        }
    }

    routes_.push_back(edge);
    rebuildTopologicalOrder();
    return true;
}

bool ConsoleDeck::removeRoute(uint32_t fromStrip, uint32_t toStrip, bool sidechainOnly) {
    const auto oldSize = routes_.size();
    routes_.erase(
        std::remove_if(routes_.begin(), routes_.end(),
                       [&](const RouteEdge& e) {
                           return e.fromStrip == fromStrip &&
                                  e.toStrip == toStrip &&
                                  e.sidechainOnly == sidechainOnly;
                       }),
        routes_.end());
    if (routes_.size() != oldSize) {
        rebuildTopologicalOrder();
        return true;
    }
    return false;
}

void ConsoleDeck::clearRoutesFrom(uint32_t fromStrip) {
    routes_.erase(
        std::remove_if(routes_.begin(), routes_.end(),
                       [&](const RouteEdge& e) { return e.fromStrip == fromStrip; }),
        routes_.end());
    rebuildTopologicalOrder();
}

void ConsoleDeck::clearAllRoutes() {
    routes_.clear();
    rebuildTopologicalOrder();
}

void ConsoleDeck::rebuildTopologicalOrder() {
    std::array<uint32_t, kNumStrips> inDegree{};
    for (const auto& e : routes_) {
        if (e.toStrip < kNumStrips) {
            inDegree[e.toStrip]++;
        }
    }

    std::queue<uint32_t> ready;
    for (uint32_t i = 1; i < kNumStrips; ++i) {
        if (inDegree[i] == 0) {
            ready.push(i);
        }
    }

    executionOrder_.clear();
    executionOrder_.reserve(kNumStrips);

    while (!ready.empty()) {
        const uint32_t u = ready.front();
        ready.pop();
        if (u != 0) {
            executionOrder_.push_back(u);
        }
        for (const auto& e : routes_) {
            if (e.fromStrip == u && e.toStrip < kNumStrips) {
                if (--inDegree[e.toStrip] == 0 && e.toStrip != 0) {
                    ready.push(e.toStrip);
                }
            }
        }
    }

    executionOrder_.push_back(0);
}

void ConsoleDeck::processGraph(engine::StereoBuffer& masterOut, uint32_t numFrames) noexcept {
    const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);

    bool anySolo = false;
    for (uint32_t i = 1; i < kNumStrips; ++i) {
        if (strips_[i].solo) {
            anySolo = true;
            break;
        }
    }

    for (uint32_t idx : executionOrder_) {
        ConsoleStrip& s = strips_[idx];

        for (auto& fx : s.inserts) {
            if (fx && !fx->bypassed) {
                fx->process(s.audioBuffer, count);
            }
        }

        s.eq.process(s.audioBuffer, count);
        s.comp.process(s.audioBuffer, &s.sidechainBuffer, count);

        if (std::fabs(s.stereoWidth - 1.0f) > 1e-4f) {
            const float width = std::clamp(s.stereoWidth, 0.0f, 2.0f);
            for (uint32_t i = 0; i < count; ++i) {
                const float mid  = 0.5f * (s.audioBuffer.left[i] + s.audioBuffer.right[i]);
                const float side = 0.5f * (s.audioBuffer.left[i] - s.audioBuffer.right[i]) * width;
                s.audioBuffer.left[i]  = mid + side;
                s.audioBuffer.right[i] = mid - side;
            }
        }

        s.preFaderBuffer.copyFrom(s.audioBuffer, count);

        const bool audible = (idx == 0) ? !s.muted : (!s.muted && (!anySolo || s.solo));
        if (!audible) {
            s.audioBuffer.clear(count);
        } else {
            float gL = 1.0f, gR = 1.0f;
            s.computePanGains(gL, gR);
            s.audioBuffer.applyGain(count, gL, gR);
        }

        float pL = 0.0f, pR = 0.0f;
        s.audioBuffer.computePeaks(count, pL, pR);
        s.peakL.store(pL, std::memory_order_relaxed);
        s.peakR.store(pR, std::memory_order_relaxed);

        if (idx != 0) {
            for (const auto& edge : routes_) {
                if (edge.fromStrip != idx || edge.toStrip >= kNumStrips) continue;
                const engine::StereoBuffer& tap = edge.preFader ? s.preFaderBuffer : s.audioBuffer;
                if (edge.sidechainOnly) {
                    const float keyGain = (edge.sendGain > 0.0f) ? edge.sendGain : 1.0f;
                    strips_[edge.toStrip].sidechainBuffer.mixFrom(tap, count, keyGain, keyGain);
                } else if (edge.sendGain > 0.0f) {
                    strips_[edge.toStrip].audioBuffer.mixFrom(tap, count, edge.sendGain, edge.sendGain);
                }
            }
        }
    }

    masterOut.copyFrom(strips_[0].audioBuffer, count);
    if (masterLimiterEnabled_) {
        for (uint32_t i = 0; i < count; ++i) {
            masterOut.left[i]  = std::tanh(masterOut.left[i]);
            masterOut.right[i] = std::tanh(masterOut.right[i]);
        }
    }
}

} // namespace prgt::mixer
