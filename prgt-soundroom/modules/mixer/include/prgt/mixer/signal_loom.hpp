// File: modules/mixer/include/prgt/mixer/signal_loom.hpp
// Purpose: v0.5 Signal Loom — cycle-checked modular DAG node router supporting parallel/serial FX chains
#pragma once

#include "prgt/mixer/mixer_strip.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <queue>
#include <string>
#include <vector>

namespace prgt::mixer {

enum class LoomNodeKind : uint8_t {
    Input,
    Output,
    GainPan,
    WarmDrive,
    EchoTap,
    ToneShelf
};

struct LoomEdge {
    uint32_t fromNode = 0;
    uint32_t toNode   = 1;
    float    gain     = 1.0f;
};

struct LoomNode {
    uint32_t     id   = 0;
    LoomNodeKind kind = LoomNodeKind::GainPan;
    std::string  label;
    float        posX = 40.0f;
    float        posY = 40.0f;
    float        paramA = 0.5f; // Meaning depends on kind (gain/drive/delayMs/freq)
    float        paramB = 0.5f; // Meaning depends on kind (pan/mix/feedback/gainDb)
    bool         bypassed = false;

    std::shared_ptr<IInsertEffect> effect;
    StereoBiquad toneFilter{};
    engine::StereoBuffer buffer{};
};

class SignalLoomEffect final : public IInsertEffect {
public:
    static constexpr uint32_t kInputNodeId  = 0;
    static constexpr uint32_t kOutputNodeId = 1;

    SignalLoomEffect() {
        resetToParallelStarterPatch();
    }

    [[nodiscard]] const char* name() const noexcept override { return "PrGt Signal Loom"; }

    void resetToParallelStarterPatch() {
        nodes_.clear();
        edges_.clear();

        LoomNode inNode{};
        inNode.id = kInputNodeId; inNode.kind = LoomNodeKind::Input; inNode.label = "Audio In";
        inNode.posX = 20.0f; inNode.posY = 85.0f;
        nodes_.push_back(std::move(inNode));

        LoomNode outNode{};
        outNode.id = kOutputNodeId; outNode.kind = LoomNodeKind::Output; outNode.label = "Audio Out";
        outNode.posX = 460.0f; outNode.posY = 85.0f;
        nodes_.push_back(std::move(outNode));

        // Default parallel patch: Dry path + Driven Echo parallel path
        const uint32_t driveId = addNode(LoomNodeKind::WarmDrive, "Parallel Drive", 170.0f, 35.0f);
        const uint32_t echoId  = addNode(LoomNodeKind::EchoTap,   "Parallel Echo",  315.0f, 35.0f);
        connect(kInputNodeId, kOutputNodeId, 0.85f); // Dry
        connect(kInputNodeId, driveId, 1.0f);
        connect(driveId, echoId, 1.0f);
        connect(echoId, kOutputNodeId, 0.45f);       // Wet parallel return
    }

    uint32_t addNode(LoomNodeKind kind, const std::string& label, float x, float y) {
        LoomNode n{};
        n.id    = static_cast<uint32_t>(nodes_.size());
        n.kind  = kind;
        n.label = label;
        n.posX  = x;
        n.posY  = y;

        switch (kind) {
            case LoomNodeKind::WarmDrive:
                n.paramA = 0.45f; // Drive
                n.paramB = 0.70f; // Mix
                n.effect = std::make_shared<WarmDriveEffect>(2.8f, 0.7f);
                break;
            case LoomNodeKind::EchoTap:
                n.paramA = 0.25f; // Delay
                n.paramB = 0.35f; // Feedback
                n.effect = std::make_shared<StereoDelayEffect>(260.0f, 0.35f, 0.85f);
                break;
            case LoomNodeKind::ToneShelf:
                n.paramA = 0.55f; // Freq
                n.paramB = 0.65f; // Gain
                n.toneFilter.configure(FilterType::HighShelf, sampleRate_, 3500.0, 0.707, 3.0);
                break;
            case LoomNodeKind::GainPan:
                n.paramA = 0.85f; // Gain
                n.paramB = 0.50f; // Pan center
                break;
            default:
                break;
        }
        if (n.effect) n.effect->prepare(sampleRate_);
        nodes_.push_back(std::move(n));
        rebuildOrder();
        return nodes_.back().id;
    }

    [[nodiscard]] bool wouldCreateCycle(uint32_t fromNode, uint32_t toNode) const {
        if (fromNode == toNode) return true;
        if (fromNode == kOutputNodeId || toNode == kInputNodeId) return true;
        if (fromNode >= nodes_.size() || toNode >= nodes_.size()) return true;

        std::vector<bool> visited(nodes_.size(), false);
        std::queue<uint32_t> q;
        q.push(toNode);
        visited[toNode] = true;
        while (!q.empty()) {
            const uint32_t cur = q.front();
            q.pop();
            if (cur == fromNode) return true;
            for (const auto& e : edges_) {
                if (e.fromNode == cur && e.toNode < nodes_.size() && !visited[e.toNode]) {
                    visited[e.toNode] = true;
                    q.push(e.toNode);
                }
            }
        }
        return false;
    }

    bool connect(uint32_t fromNode, uint32_t toNode, float gain = 1.0f) {
        if (wouldCreateCycle(fromNode, toNode)) return false;
        for (auto& e : edges_) {
            if (e.fromNode == fromNode && e.toNode == toNode) {
                e.gain = gain;
                return true;
            }
        }
        edges_.push_back({ fromNode, toNode, gain });
        rebuildOrder();
        return true;
    }

    bool disconnect(uint32_t fromNode, uint32_t toNode) {
        const auto prev = edges_.size();
        edges_.erase(std::remove_if(edges_.begin(), edges_.end(),
                                    [&](const LoomEdge& e) {
                                        return e.fromNode == fromNode && e.toNode == toNode;
                                    }),
                     edges_.end());
        if (edges_.size() != prev) {
            rebuildOrder();
            return true;
        }
        return false;
    }

    void prepare(double sampleRate) noexcept override {
        sampleRate_ = std::max(8000.0, sampleRate);
        for (auto& n : nodes_) {
            if (n.effect) n.effect->prepare(sampleRate_);
            if (n.kind == LoomNodeKind::ToneShelf) {
                const double freq = 400.0 + n.paramA * 7600.0;
                const double gainDb = (n.paramB - 0.5) * 18.0;
                n.toneFilter.configure(FilterType::HighShelf, sampleRate_, freq, 0.707, gainDb);
            }
        }
    }

    void reset() noexcept override {
        for (auto& n : nodes_) {
            if (n.effect) n.effect->reset();
            n.toneFilter.reset();
        }
    }

    void process(engine::StereoBuffer& buf, uint32_t numFrames) noexcept override {
        if (bypassed || nodes_.size() < 2) return;
        const uint32_t count = std::min(numFrames, engine::kMaxBlockSize);

        for (auto& n : nodes_) {
            n.buffer.clear(count);
        }
        nodes_[kInputNodeId].buffer.copyFrom(buf, count);

        for (uint32_t idx : order_) {
            auto& n = nodes_[idx];

            // Run node DSP in place
            if (!n.bypassed) {
                switch (n.kind) {
                    case LoomNodeKind::GainPan: {
                        constexpr float kHalfPi = 1.5707963267948966f;
                        const float g = n.paramA * 1.5f;
                        const float angle = std::clamp(n.paramB, 0.0f, 1.0f) * kHalfPi;
                        n.buffer.applyGain(count, std::cos(angle) * g, std::sin(angle) * g);
                        break;
                    }
                    case LoomNodeKind::WarmDrive:
                        if (auto* d = dynamic_cast<WarmDriveEffect*>(n.effect.get())) {
                            d->setParameters(1.0f + n.paramA * 9.0f, n.paramB);
                            d->process(n.buffer, count);
                        }
                        break;
                    case LoomNodeKind::EchoTap:
                        if (auto* e = dynamic_cast<StereoDelayEffect*>(n.effect.get())) {
                            e->setParameters(40.0f + n.paramA * 960.0f, n.paramB * 0.85f, 0.85f);
                            e->process(n.buffer, count);
                        }
                        break;
                    case LoomNodeKind::ToneShelf: {
                        const double freq = 400.0 + n.paramA * 7600.0;
                        const double gainDb = (n.paramB - 0.5) * 18.0;
                        n.toneFilter.configure(FilterType::HighShelf, sampleRate_, freq, 0.707, gainDb);
                        n.toneFilter.process(n.buffer, count);
                        break;
                    }
                    case LoomNodeKind::Input:
                    case LoomNodeKind::Output:
                        break;
                }
            }

            // Route node output along outgoing patch cables
            for (const auto& edge : edges_) {
                if (edge.fromNode == idx && edge.toNode < nodes_.size()) {
                    nodes_[edge.toNode].buffer.mixFrom(n.buffer, count, edge.gain, edge.gain);
                }
            }
        }

        buf.copyFrom(nodes_[kOutputNodeId].buffer, count);
    }

    std::vector<LoomNode>& nodes() noexcept { return nodes_; }
    const std::vector<LoomNode>& nodes() const noexcept { return nodes_; }
    std::vector<LoomEdge>& edges() noexcept { return edges_; }
    const std::vector<LoomEdge>& edges() const noexcept { return edges_; }

private:
    void rebuildOrder() {
        std::vector<uint32_t> inDeg(nodes_.size(), 0);
        for (const auto& e : edges_) {
            if (e.toNode < nodes_.size()) inDeg[e.toNode]++;
        }
        std::queue<uint32_t> q;
        for (uint32_t i = 0; i < nodes_.size(); ++i) {
            if (inDeg[i] == 0) q.push(i);
        }
        order_.clear();
        while (!q.empty()) {
            const uint32_t u = q.front();
            q.pop();
            order_.push_back(u);
            for (const auto& e : edges_) {
                if (e.fromNode == u && e.toNode < nodes_.size()) {
                    if (--inDeg[e.toNode] == 0) q.push(e.toNode);
                }
            }
        }
    }

    double sampleRate_ = 48000.0;
    std::vector<LoomNode> nodes_;
    std::vector<LoomEdge> edges_;
    std::vector<uint32_t> order_;
};

} // namespace prgt::mixer
